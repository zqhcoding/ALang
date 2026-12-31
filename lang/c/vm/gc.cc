/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "vm/vm.h"
#include "vm/gc.h"
#include "vm/gc_children.h"
#include "vm/crash_dump.h"
#include "common/logger.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include <unordered_set>

// ========== GC heap live-bytes trace (mem_suite ASan verification) ==========
//
// RSS is not a leak signal under ASan: the allocator quarantines freed chunks
// and adds redzones, so RSS climbs even when every allocation is released.
// This env-gated trace exposes the signal that actually matters - the GC
// heap's byte footprint (reserved slab pages + live malloc-fallback buffers,
// SlabAllocator::ReservedBytes) - as periodic "ALLOC_TRACE <ms> <bytes>" lines
// on stderr. mem_monitor.al parses them and verifies the slope.
// __sanitizer_get_current_allocated_bytes is deliberately NOT used: the MSVC
// ASan runtime's counter collapses toward 0 after any large (secondary
// allocator) free, and Linux mmap'd slab pages are invisible to it anyway.
// Enabled only when built with ASan and AL_GC_ALLOC_TRACE_MS is set to a
// millisecond interval.

#if defined(__SANITIZE_ADDRESS__)
#define LANG_ASAN_ACTIVE 1
#elif defined(__clang__) && defined(__has_feature)
#if __has_feature(address_sanitizer)
#define LANG_ASAN_ACTIVE 1
#endif
#endif

#if !defined(_MSC_VER)
#include <execinfo.h>  // backtrace(): glibc / macOS; MSVC has no equivalent header
#endif
#if defined(LANG_ASAN_ACTIVE)
#include <sanitizer/asan_interface.h>
#endif

namespace {

long long SteadyNowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
    .count();
}

struct AllocTrace {
  bool on = false;
  long long intervalMs = 0;
  long long lastMs = 0;
  uint64_t stride = 0;

  AllocTrace() {
    const char *env = std::getenv("AL_GC_ALLOC_TRACE_MS");
    if (env == nullptr || !lang::vm::memdbg::MemDebugOn()) {
      return;
    }
#ifdef LANG_ASAN_ACTIVE
    long long ms = std::atoll(env);
    if (ms > 0) {
      intervalMs = ms;
      on = true;
      lastMs = SteadyNowMs();
    }
#endif
  }

  void MaybeEmit() {
    // Throttle the clock query: check time only every 1024 allocations.
    if ((++stride & 0x3FF) != 0) {
      return;
    }
    long long now = SteadyNowMs();
    if (now - lastMs < intervalMs) {
      return;
    }
    lastMs = now;
#ifdef LANG_ASAN_ACTIVE
    // The third field is the live GC object count (all-objects list walk).
    // ReservedBytes is a ratchet for churn workloads (pages never return to
    // the OS and the carve plateau tracks the transient per-round demand),
    // so the leak verdict must key on live growth, not reserved growth.
    std::fprintf(stderr, "ALLOC_TRACE %lld %zu %zu\n", now, lang::vm::GcCollector::instance().slab().ReservedBytes(),
                 lang::vm::GcCollector::instance().LiveObjectCount());
#endif
  }
};

AllocTrace g_allocTrace;

}  // namespace

namespace lang {
namespace vm {

// GcCollector thread-local guard state (see gc.h DisableGC comment).
// Temp roots are a shared registry (gc.h AddTempRoot comment), not
// thread-local: a safepoint-barrier collection may run on any executor.
thread_local int GcCollector::t_gcDisableCount = 0;
// Instruction-scoped temp-root drain list (see gc.h DeferTempRootRelease).
thread_local std::vector<GcHeader *> GcCollector::t_deferredTempRoots;
thread_local bool GcCollector::t_gcDeferred = false;
// Explicit-collect arrival marker (see gc_collector.h).
thread_local bool GcCollector::t_explicitCollectArrive = false;

// ========== GcCollector method implementations ==========

// The "1" token of the AL_GC_STATS token domain (parsed once in
// memdbg::GcStatsConfig): the per-round stderr sampling - [GCSTATS] live
// object counts per GcType, the slab-page footprint ([GCPAGES]), the round
// trace ([GCROUND]) and the handout-delta lines ([SLABLIVE]). Discriminates
// an accumulating object type from a non-GC (malloc) leak and from
// allocator fragmentation.
bool GcCollector::GcStatsOn() { return memdbg::GcStatsConfig().stats; }

bool GcCollector::HasQueuedCandidates() { return candidatePending_.load(std::memory_order_relaxed) > 0; }

bool GcCollector::BacklogOverPressure() {
  return candidatePending_.load(std::memory_order_relaxed) > kCycleBacklogPressure;
}

// A container that provably owns no back-edge-capable GC child cannot be a
// cycle member: a cycle through the object would have to leave via one of
// its children and come back, and a leaf child has no outgoing GC edge.
// Skipping their candidacy keeps the purple buffer - and every round's
// snapshot copy plus subgraph walk - free of the acyclic-churn volume
// (int-element lists and their bare wrappers churn millions of purple
// decrements that trial deletion could never reclaim anything from: RC is
// the reclamation main path and these objects die eagerly at the candidate
// floor). The predicate reads the object's CURRENT shape at each purple
// decrement - a skip is never sticky (the candidate flag stays clear, so a
// later purple decrement re-attempts), and the decision that matters for
// island detection is the one at each object's final external drop, which
// re-evaluates then. Lifetime note: the capture runs BEFORE the caller's
// decrement (the caller still holds the reference it is releasing), so a
// concurrent last-reference release can never free or slab-reuse the object
// under these reads - the only remaining concurrent-shape hazard is a
// content mutation of the SAME object from another thread, which is
// cross-coroutine aliasing that the sequential contract already puts on the user, and the
// worst case is a delayed (one-decision) candidacy, never a missed
// final-drop evaluation on a quiesced shape.
static bool CanBeCycleMember(const GcHeader *h) {
  switch (h->type) {
    case GcType_List: {
      // intMode lists store raw int64 elements - no GC children at all.
      // The elements.empty() term keeps the verdict conservative if the
      // int-mode invariant (intMode implies empty Slot elements) is ever
      // transiently violated mid-flush.
      const auto *l = reinterpret_cast<const List *>(h);
      return !l->intMode || !l->elements.empty();
    }
    case GcType_Object: {
      // A wrapper is cycle-capable only through attrs/flatAttrs values, its
      // data children, a generator frame, or a coScope payload. The
      // monotonic attrsEverHeldGc bit (set at every attr-write site via
      // NoteAttrValue) covers the value-bearing case: instances whose
      // attributes never held a back-edge-capable value (int/float/bool/
      // string/bytes only) are leaves. listData participates through the
      // data child's own leaf test (an int-mode list is a leaf too).
      const auto *o = reinterpret_cast<const Object *>(h);
      return o->attrsEverHeldGc || o->generatorHf != nullptr || o->dictData != nullptr || o->setData != nullptr ||
             o->scopeData != nullptr || (o->listData != nullptr && !o->listData->intMode);
    }
    default:
      return true;
  }
}

void GcCollector::BufferCandidate(GcHeader *h) {
  if (!CanBeCycleMember(h)) {
    return;
  }
  if ((h->sweepGrace.fetch_or(kCandidateFlag, std::memory_order_acq_rel) & kCandidateFlag) != 0) {
    return;
  }
  // Collector pin (see the registry comment in gc.h): the entry must keep
  // the object alive until its round - the round's flag checks and rc
  // snapshots dereference the header, and without the pin the object could
  // die between buffering and the round (the deref-after-free family). The
  // round subtracts this unit from its rc snapshots and releases it at the
  // end (the flag claim decides the owner).
  //
  // The pin is a raw fetch_add arbitrated against the candidate-pin floor's
  // claim CAS on the refcount word itself: a pre value of 0 means the claim
  // won and the destroy is in flight - do not enqueue (a plain GcRef here
  // both revived dying objects and handed the round entries whose pins were
  // not real units, the premature-free family). The capture runs while the
  // caller still holds the reference it is releasing, so the add observes a
  // nonzero count by construction (the 0 check stays as defense in depth),
  // and birth-pinned newborns never reach this path, so no first-reference
  // trade can hide in this add.
  if (h->refcount.fetch_add(1, std::memory_order_acq_rel) == 0) {
    return;
  }
  // Direct push under the mutex (no TLS batching): a round must see every
  // candidate, including the last one buffered before the barrier - a TLS
  // batch that only flushes at volume made true-cycle collection depend on
  // batch pressure, and an eagerly un-pinned entry's generation check needs
  // the entry visible to the very next round.
  {
    std::lock_guard<std::mutex> lock(candidateMutex_);
    candidateDeque_.push_back(CandidateEntry{h, newbornEpoch_.load(std::memory_order_relaxed), CandidateGenOf(h)});
    candidatePending_.store(candidateDeque_.size(), std::memory_order_relaxed);
  }
  if (candidatePending_.load(std::memory_order_relaxed) > kCandidateRoundThreshold && vm_ != nullptr) {
    vm_->HandleGcThreshold(false);
  }
}

void GcCollector::DeferTempRootRelease(GcHeader *h) {
  if (h == nullptr) {
    return;
  }
  AddTempRoot(h);
  t_deferredTempRoots.push_back(h);
}

void GcCollector::DrainDeferredTempRoots() {
  if (t_deferredTempRoots.empty()) {
    return;
  }
  for (GcHeader *h : t_deferredTempRoots) {
    RemoveTempRoot(h);
  }
  t_deferredTempRoots.clear();
}

namespace {

int64_t SteadyNowMs2() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
    .count();
}

}  // namespace

void GcCollector::Collect() {
  const int64_t roundStart = SteadyNowMs2();
  roundAcc_ = memdbg::GcRoundAccounting{};
  roundAcc_.kind = 0;
  roundAcc_.rootsMs = pendingRootsMs_.exchange(0, std::memory_order_relaxed);
  // Retired container buffers (deferred frees) return to the slab here:
  // every ALang thread is parked at the quorum, so no concurrent attrs Find
  // can be mid-walk on memory that is about to return to the freelist.
  const int64_t drainStart = SteadyNowMs2();
  slab_.DrainDeferredFrees();
  DrainPendingDataReleases();
  roundAcc_.drainMs = SteadyNowMs2() - drainStart;
  const int64_t sweepStart = SteadyNowMs2();
  if constexpr (kGcCollectorsBuilt) {
    SweepPhase();
  }
  roundAcc_.sweepMs = SteadyNowMs2() - sweepStart;
  const int64_t adjustStart = SteadyNowMs2();
  AdjustThreshold();
  roundAcc_.adjustMs = SteadyNowMs2() - adjustStart;
  // Dead upvalues are reaped BEFORE the mark (the full round body reaps, then
  // marks): under the closure root rule a dead upvalue's captured value is
  // not a root and may be swept this round, so the release must happen while
  // every captured object is still alive. No new dead upvalues can appear
  // mid-round (every ALang thread is parked at the barrier).
  // AL_SLAB_VERIFY=2: validate the shared freelists right after the sweep,
  // when they hold the largest population. Env-gated inside; see gc.h. The
  // page-ledger audit rides the same gate (trap mode only): every slot must
  // sit in exactly one of live / freelist / quarantine - the free-site
  // accounting-gap detector the premature-free audit hunts.
  const int64_t verifyStart = SteadyNowMs2();
  const uint64_t sharedNodes = slab_.VerifySharedFreelists();
  slab_.VerifyPageLedgers();
  roundAcc_.verifyMs = SteadyNowMs2() - verifyStart;
  // GC round ring: the crash dump replays the last 32 rounds so the
  // allocator's recent history (freed volume, shared-freelist residency,
  // page growth, phase split) is visible at the fault site, not only in
  // pre-crash logs.
  roundAcc_.totalMs = SteadyNowMs2() - roundStart;
  memdbg::RecordGcRound(roundAcc_, sharedNodes, slab_.PageCount());
  // AL_SLAB_TRAP=1: return the previous round's trapped (protected) pages to
  // circulation, bounding the trapped memory to one round's free volume.
  slab_.ReleaseTrappedPages();
  // Stats sampling lives at the END of Collect, not in OnAlloc: the walk
  // below takes registerMutex_, but SweepPhase unlinks objects with raw
  // pointer ops OUTSIDE that mutex - a concurrent OnAlloc-triggered walk
  // could traverse a just-unlinked (freed) node. After SweepPhase returns,
  // only mutex-guarded RegisterObject/FreeObject mutations remain, so a
  // mutex-held walk here is safe.
  if (GcStatsOn()) {
    EmitStatsTrace();
  }
  EmitClassWatch();
  EmitGrowthAlarm();
#ifdef ALANG_GC_DEBUG
  DumpDiagnostics();
#endif
}

void GcCollector::DrainOnlyRound() {
  const int64_t roundStart = SteadyNowMs2();
  roundAcc_ = memdbg::GcRoundAccounting{};
  roundAcc_.kind = 1;
  pendingRootsMs_.store(0, std::memory_order_relaxed);
  // rc and cycle modes: the prune rides every drain-only round - lingering
  // birth pins (abandoned temporaries) must not wait for a collect-level
  // trigger. Full mode has no newborn net (objects are born at rc==0).
  if (Mode() != GcMode::kFull) {
    const int64_t pruneStart = SteadyNowMs2();
    PruneNewborns();
    roundAcc_.reapMs = SteadyNowMs2() - pruneStart;
  }
  // Dead-upvalue reap: a closure's death releases its upvalues to refcount
  // zero, but only this reap frees them - and the freed upvalue's heapValue
  // Slot destructor is what finally releases the captured graph. rc mode
  // runs ONLY drain-only rounds, so without the reap here every escaping
  // closure's captures leak until teardown (the rc-mode sweep is not coming
  // to reap them the way the collector rounds do). Safe at the barrier: no
  // mark-sweep runs in this round, so the full-mode ordering concern does
  // not apply, and the Slot release cascades through the ordinary
  // refcounting path like the prune's releases above.
  if (vm_ != nullptr) {
    const int64_t reapStart = SteadyNowMs2();
    vm_->ReapDeadUpvalues();
    roundAcc_.reapMs += SteadyNowMs2() - reapStart;
  }
  const int64_t drainStart = SteadyNowMs2();
  slab_.DrainDeferredFrees();
  // Pipeline convergence: the prune's releases and the data-child releases
  // cascade one link per pass (a released child's own destroy defers into
  // this same sweeping window), so a single drain-only round otherwise left
  // each garbage generation's deeper links to future rounds - the backlog
  // between rounds scaled with the cascade depth under native-churn shapes
  // (fs.walk entry builders). The loop converges the whole chain here; the
  // round carries no mark-sweep verdict bookkeeping, so the multi-pass
  // drain runs against plain deferred entries.
  DrainPipelinesToFixpoint();
  roundAcc_.drainMs = SteadyNowMs2() - drainStart;
  slab_.ReleaseTrappedPages();
  roundAcc_.totalMs = SteadyNowMs2() - roundStart;
  memdbg::RecordGcRound(roundAcc_, 0, slab_.PageCount());
  if (GcStatsOn()) {
    EmitStatsTrace();
  }
  EmitClassWatch();
  EmitGrowthAlarm();
}

// ========== AL_GC_GROWTH_ALARM steady-state growth detector =================

void GcCollector::EmitGrowthAlarm() {
  // Gate parse: the alarm is a diagnostic default-off feature (production
  // stays silent); accepted spellings on|1|true, anything else stays off.
  if (!growthAlarmParsed_) {
    growthAlarmParsed_ = true;
    const char *env = std::getenv("AL_GC_GROWTH_ALARM");
    growthAlarmOn_ =
      env != nullptr && (std::strcmp(env, "on") == 0 || std::strcmp(env, "1") == 0 || std::strcmp(env, "true") == 0);
  }
  if (!growthAlarmOn_) {
    return;
  }
  // Snapshot the non-zero per-class counters for this round boundary.
  std::unordered_map<uint32_t, uint64_t> cur;
  for (size_t c = 0; c < kClassCounterMaxChunks; ++c) {
    auto *chunk = classCounterChunks_[c].load(std::memory_order_acquire);
    if (chunk == nullptr) {
      continue;
    }
    for (size_t i = 0; i < kClassCounterChunkSize; ++i) {
      const uint64_t n = chunk->v[i].load(std::memory_order_relaxed);
      if (n != 0) {
        cur.emplace(static_cast<uint32_t>(c * kClassCounterChunkSize + i + 1), n);
      }
    }
  }
  if (growthRing_.empty()) {
    growthRing_.resize(kGrowthWindowRounds);
  }
  const size_t idx = growthRoundsSeen_ % kGrowthWindowRounds;
  if (growthRoundsSeen_ >= kGrowthWindowRounds) {
    const auto &oldest = growthRing_[idx];
    for (const auto &entry : cur) {
      const uint32_t id = entry.first;
      const uint64_t curCnt = entry.second;
      const auto oldIt = oldest.find(id);
      const uint64_t oldCnt = oldIt == oldest.end() ? 0 : oldIt->second;
      if (curCnt < oldCnt + kGrowthAlarmMinDelta) {
        continue;
      }
      bool fired = false;
      for (const uint32_t f : growthFired_) {
        if (f == id) {
          fired = true;
          break;
        }
      }
      if (fired) {
        continue;
      }
      // Monotonic non-decreasing across the window for this class (a
      // one-round spike then flat is not steady-state growth).
      bool monotonic = true;
      uint64_t prev = oldCnt;
      for (size_t r = 1; r < kGrowthWindowRounds && monotonic; ++r) {
        const auto &round = growthRing_[(idx + r) % kGrowthWindowRounds];
        const auto it = round.find(id);
        const uint64_t v = it == round.end() ? 0 : it->second;
        if (v < prev) {
          monotonic = false;
        } else {
          prev = v;
        }
      }
      if (monotonic && curCnt >= prev) {
        growthFired_.push_back(id);
        std::string name;
        const auto nit = classCounterNames_.find(id);
        if (nit != classCounterNames_.end()) {
          name = nit->second;
        } else {
          name = "<id-" + std::to_string(id) + ">";
        }
        std::fprintf(stderr, "[GCGROWTH] class=%s delta=+%llu/%zurounds live=%llu\n", name.c_str(),
                     static_cast<unsigned long long>(curCnt - oldCnt), kGrowthWindowRounds,
                     static_cast<unsigned long long>(curCnt));
      }
    }
  }
  growthRing_[idx] = std::move(cur);
  ++growthRoundsSeen_;
}

// ========== AL_GC_WATCH per-round class deltas ==============================

void GcCollector::WarnClassCounterCap() {
  std::lock_guard<std::mutex> lock(classCounterChunkMutex_);
  if (!classCounterCapWarned_) {
    classCounterCapWarned_ = true;
    LOG_E << "class counter id cap reached (" << kClassCounterMaxChunks * kClassCounterChunkSize
          << " classes); further classes stay unclassified";
  }
}

void GcCollector::EmitClassWatch() {
  // Parse the comma-separated class list once; empty/unset env = no-op.
  if (!classWatchParsed_) {
    classWatchParsed_ = true;
    const char *env = std::getenv("AL_GC_WATCH");
    if (env != nullptr && env[0] != '\0') {
      const std::string list(env);
      size_t pos = 0;
      while (pos <= list.size()) {
        const size_t comma = list.find(',', pos);
        const size_t end = comma == std::string::npos ? list.size() : comma;
        std::string name = list.substr(pos, end - pos);
        // Trim whitespace so `AL_GC_WATCH=A, B` and `A ,B` both work.
        const size_t first = name.find_first_not_of(" \t");
        if (first == std::string::npos) {
          name.clear();
        } else {
          name = name.substr(first, name.find_last_not_of(" \t") - first + 1);
        }
        if (!name.empty()) {
          classWatch_.push_back(GcClassWatchEntry{name, 0, 0, false});
        }
        if (comma == std::string::npos) {
          break;
        }
        pos = comma + 1;
      }
    }
  }
  if (classWatch_.empty()) {
    return;
  }
  for (auto &w : classWatch_) {
    if (w.id == 0) {
      // One-time resolution against codes_ (classes are defined before the
      // first GC round in practice). Unresolvable names warn once and drop.
      uint32_t id = 0;
      if (vm_ != nullptr && vm_->ResolveClassCounterId(w.name, id)) {
        w.id = id;
      } else {
        if (!w.warned) {
          w.warned = true;
          LOG_W << "AL_GC_WATCH: class not defined at first GC round, dropping: " << w.name;
        }
        continue;
      }
    }
    const uint64_t cur = ClassLiveCount(w.id);
    const int64_t delta = static_cast<int64_t>(cur) - static_cast<int64_t>(w.last);
    w.last = cur;
    if (delta != 0) {
      std::fprintf(stderr, "[GCWATCH] class=%s delta=%+lld live=%llu\n", w.name.c_str(), static_cast<long long>(delta),
                   static_cast<unsigned long long>(cur));
    }
  }
}

void GcCollector::ReleaseAll() {
  // Shutdown drain: a sliced round leaves queued candidates behind, and the
  // wholesale free below would make them unrecoverable - drain the buffer to
  // empty first. The heap is quiesced here (~VM stopped every mutator and
  // cleared the roots), so the rounds run back-to-back without pacing while
  // each still consumes a bounded slice; the drain terminates because every
  // round strictly consumes the deque (entries either complete or are
  // retired as stale - with the slice below the visited budget nothing is
  // requeued). The root-clear cascade purples cycle members (decrement
  // without zero), so this drain is also where the process's true reference
  // cycles get reclaimed instead of leaking past exit; the census sees the
  // cleared root set, which is the conservative direction (liveness falls
  // back to the rc arithmetic the island verdict already trusts).
  // Collector-less builds never capture candidates (the capture hook is
  // collector machinery), so the loop is discarded there.
  if constexpr (kGcCollectorsBuilt) {
    while (HasQueuedCandidates()) {
      BeginSweep();
      CycleRound();
      EndSweep();
    }
  }
  // Retired container buffers (deferred slab frees) must land before the
  // leak gates read the allocator state at exit. Deferred data-child pin
  // releases drain here too: every object is pinned below, so the releases
  // cannot cascade into the wholesale free and the batch free proceeds
  // uniformly. The drain runs to a fixed point: releasing one pin can destroy
  // its container, whose own data-child pins join the pipeline during the
  // same pass, and a single pass left those children alive with a dangling
  // pin for the census to report (the walk tuple children under a low GC
  // threshold). The loop has no pass bound: the heap is quiesced, every
  // pass consumes the whole pending list, and new entries come only from
  // containers whose destroy this pass caused, so it ends after at most one
  // pass per nesting level of the deepest garbage chain.
  slab_.DrainDeferredFrees();
  for (;;) {
    DrainPendingDataReleases();
    DrainDeferredDestroys();
    if (!HasPendingDataReleases() && !HasDeferredDestroys()) {
      break;
    }
  }
  // Exit leak canary (AL_GC_LEAKCANARY=1): the residual registered heap at
  // this point is the precise leak set on the normal-completion path - the
  // candidate/deferred drains above are done and the registry invalidation
  // below discards the bookkeeping. Gated on the armed flag (set only by
  // VM::Run's normal completion).
  RunLeakCanaryCensus();
  // Invalidate the newborn/candidate registries: every object is about to be
  // freed, so pending entries (and any thread-local batches spliced later)
  // must be discarded by the epoch bump rather than dereferenced.
  {
    std::lock_guard<std::mutex> lock(newbornMutex_);
    newbornPendingList_.clear();
    newbornPending_.store(0, std::memory_order_relaxed);
    newbornEpoch_.fetch_add(1, std::memory_order_relaxed);
  }
  {
    std::lock_guard<std::mutex> lock(candidateMutex_);
    candidateDeque_.clear();
    candidatePending_.store(0, std::memory_order_relaxed);
  }
  // Free every object on the heap unconditionally. Called by ~VM() after all
  // roots are cleared. Mirrors SweepPhase's multi-phase approach but releases
  // ALL objects (not just unmarked ones). Slab pages are left for OS
  // reclamation at process exit.
  std::vector<GcHeader *> toFree;
  GcHeader *cur = sentinel_.next;
  while (cur != &sentinel_) {
    GcHeader *next = cur->next;
    cur->prev->next = cur->next;
    cur->next->prev = cur->prev;
    cur->prev = cur;
    cur->next = cur;
    toFree.push_back(cur);
    cur = next;
  }
  if (vm_ != nullptr) {
    // Pin all objects' refcounts BEFORE calling finalizers. A finalizer may
    // modify attributes, dropping the last RC reference to another object
    // already in toFree, causing recursive FreeObject during the finalizer
    // pass. Pinning prevents GcUnref from triggering recursive FreeObject.
    for (auto *obj : toFree) {
      obj->refcount.store(0x7FFFFFFF, std::memory_order_relaxed);
    }
    for (auto *obj : toFree) {
      CallFinalizer(obj);
    }
  } else {
    // No vm_: pin anyway so FreeObject destructors are safe.
    for (auto *obj : toFree) {
      obj->refcount.store(0x7FFFFFFF, std::memory_order_relaxed);
    }
  }
  // Clear all child slots BEFORE freeing any object. FreeObject runs the
  // destructors, whose member ~Slot calls GcUnref on whatever GC pointer the
  // slot still holds; toFree is newest-first, so an attribute slot may point
  // at an object freed earlier in the same loop (e.g. a string stored on an
  // older object is freed before the object itself). The pinned refcounts
  // above only stop an unref from re-freeing a live object - they do not
  // make already-freed memory safe to touch. After this pass every slot is
  // kTagMisc and the destructors touch no GC headers. SweepPhase enforces
  // the identical ordering for the same reason.
  for (auto *obj : toFree) {
    ClearChildSlots(obj);
  }
  // Free all objects. Destructors run with pinned refcounts and cleared
  // slots, so:
  //  - NativeFuncExt/CallableExt are released via Slot::~Slot
  //  - GC children's GcUnref is a no-op (refcount stays > 0)
  //  - FlatHashMap/vector/string internal buffers are freed by their dtors
  for (auto *obj : toFree) {
    FreeObject(obj);
  }
}

void GcCollector::EnableGC() {
  --t_gcDisableCount;
  // Do NOT run deferred Collect here. The caller may still hold GC objects
  // in C++ locals (e.g. a return value not yet stored on the VM stack).
  // The deferred state (t_gcDeferred) persists; the next OnAlloc() outside
  // the guard will fire Collect when the result is safely rooted.
}

void GcCollector::OnAlloc() {
  if (g_allocTrace.on) {
    g_allocTrace.MaybeEmit();
  }
  if (allocCount_.fetch_add(1, std::memory_order_relaxed) + 1 >= threshold()) {
    if (t_gcDisableCount > 0) {
      t_gcDeferred = true;
      // Alloc-heavy guarded regions (fused string-append, container
      // intrinsics) can outlive the object threshold many times over, so
      // waiting for the first unguarded allocation to fire the deferred
      // collect starves collections - and the deferred slab-free list only
      // drains at a collection quorum, so RSS ratchets with the allocation
      // rate in the meantime. Request the safepoint round right away: the
      // request itself is guard-safe (nothing runs on this thread), and the
      // guarded thread's own next cadence arrival - past the guard - runs
      // the round. The pre-filter keeps the request's mutex and clock off
      // the hot path: the request itself is throttled to the floor interval
      // (or immediate under retired-volume pressure) via a collector-side
      // timestamp, so threshold trips inside the floor stay a pair of
      // relaxed loads.
      if (vm_ != nullptr) {
        const int64_t nowMs =
          std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count();
        const int64_t last = lastDeferredRequestMs_.load(std::memory_order_relaxed);
        const bool pressure = slab_.DeferredBytes() > kDeferredBytesPressureCap;
        if (pressure || nowMs - last >= kGcRequestIntervalFloorMs) {
          lastDeferredRequestMs_.store(nowMs, std::memory_order_relaxed);
          // Pressure alone justifies a drain-only round; the threshold trip
          // itself still owes a full collection (requested here when no
          // pressure shortcut fired, and by the next unguarded allocation
          // otherwise).
          vm_->HandleGcThreshold(pressure);
        }
      }
    } else {
      if (vm_ != nullptr) {
        // VM-owned decision: legacy inline collection on the single worker;
        // parallel runtime requests a safepoint barrier instead.
        vm_->HandleGcThreshold();
      } else {
        Collect();
      }
      allocCount_.store(0, std::memory_order_relaxed);
    }
  }
}

void GcCollector::AdjustThreshold() {
  if (fixedMode_) {
    return;
  }
  // Live object count is maintained incrementally (RegisterObject/FreeObject),
  // so the adaptive update is O(1) - the old full all-objects walk made every
  // round pay a third heap pass.
  const int liveCount = liveCount_.load(std::memory_order_relaxed);
  // Adaptive heuristic: next threshold scales with live object count.
  // liveCount * growthFactor naturally handles both patterns:
  //   - RC-heavy: few live objects → low threshold → frequent but cheap GC
  //   - GC-heavy: many live objects → high threshold → infrequent but thorough GC
  // Using liveCount as the base (not current threshold) prevents exponential
  // growth that would allow huge memory peaks between GC cycles.
  // Clamp the want BEFORE the int cast: the clamp bounds the per-round
  // garbage budget (see gcMaxThreshold_) and a huge AL_GC_GROWTH with a
  // large live set would otherwise overflow the int cast.
  double want = static_cast<double>(liveCount) * growthFactor_;
  if (want > static_cast<double>(gcMaxThreshold_)) {
    want = static_cast<double>(gcMaxThreshold_);
  }
  gcThreshold_ = static_cast<int>(want);
  // Ensure threshold never drops below a minimum to prevent runaway GC
  if (gcThreshold_ < 100) {
    gcThreshold_ = 100;
  }
}

// ==================== Creation-site cycle check (ins-check) ====================

// DFS budget for the AL_GC_STATS "ins-check" token: beyond this the store is
// silently accepted. Under-reporting is the safe direction - a missed cycle
// surfaces through the report/strict island diagnostics instead, while a
// false alarm would reject a legitimate program.
inline constexpr size_t kInsertionCheckBudget = 10000;

void VM::CycleInsertionCheck(GcHeader *host, const Slot &value) {
  static const bool on = memdbg::GcStatsConfig().insCheck;
  if (!on || host == nullptr || value.Type() != SlotObject) {
    return;
  }
  GcHeader *start = reinterpret_cast<GcHeader *>(value.GetPtr());
  bool found = start == host;
  size_t budget = kInsertionCheckBudget;
  std::vector<GcHeader *> stack;
  std::unordered_set<GcHeader *> seen;
  if (!found) {
    stack.push_back(start);
    seen.insert(start);
  }
  // Lock discipline: every container mutation takes the VM-global
  // containerMutex_ (a recursive mutex) through ContainerGuard, so walking
  // via ForEachGcChild - which takes the same guard per object - is safe
  // from inside a mutation site (recursive re-lock on the same thread) and
  // from a bare site alike; in single-worker mode both are no-ops. The walk
  // therefore sees a quiesced container graph in every mode.
  while (!found && !stack.empty() && budget > 0) {
    GcHeader *cur = stack.back();
    stack.pop_back();
    --budget;
    ForEachGcChild(
      this, cur,
      [&](const Slot &s) {
        if (found || s.Type() != SlotObject) {
          return;
        }
        GcHeader *c = reinterpret_cast<GcHeader *>(s.GetPtr());
        if (c == host) {
          found = true;
          return;
        }
        if (seen.insert(c).second) {
          stack.push_back(c);
        }
      },
      [&](GcHeader *c, bool) {
        if (found || c == nullptr) {
          return;
        }
        if (c == host) {
          found = true;
          return;
        }
        if (seen.insert(c).second) {
          stack.push_back(c);
        }
      });
  }
  if (found) {
    throw RuntimeError(
      "cycle rejected by AL_GC_STATS=ins-check: storing a value that already reaches its "
      "destination forms a reference cycle (the RC-only default retains it until exit); "
      "restructure the ownership or wait for the weak-reference support",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

}  // namespace vm
}  // namespace lang
