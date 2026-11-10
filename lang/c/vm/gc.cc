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

namespace {
// Data-release pipeline census (AL_GC_STATS token "sweep"): the standing
// observation window for the deferred-pin drain (the DRAIN-DEAD family) -
// queued vs dropped entries and the drain's ticket outcomes.
bool DrDebugOn() {
  static const bool on = memdbg::GcStatsConfig().sweep;
  return on;
}
std::atomic<uint64_t> dbgDrQueued{0};
std::atomic<uint64_t> dbgDrSkipPinned{0};
std::atomic<uint64_t> dbgDrSkipPending{0};
std::atomic<uint64_t> dbgDrGhost{0};
std::atomic<uint64_t> dbgDrStale{0};
}  // namespace

void GcCollector::DeferDataChildRelease(GcHeader *h) {
  // Island/sweep-pinned children (rc == 0x7FFFFFFF, see the reclamation
  // passes) are freed with their pins abandoned: a pending entry naming one
  // would outlive the object - and once the slot is reused, the drain's
  // flag ticket can no longer tell the dead entry from the NEW occupant's
  // flag, so it would release a unit belonging to a live object (the ABA
  // that surfaces as teardown freelist corruption). The pin unit dies with
  // the island - skip the entry.
  if (h->refcount.load(std::memory_order_relaxed) == 0x7FFFFFFF) {
    if (DrDebugOn()) {
      dbgDrSkipPinned.fetch_add(1, std::memory_order_relaxed);
    }
    return;
  }
  // Liveness marker + dedup (see kPendingPinFlag): FreeObject clears the
  // flag, so a drain entry whose object the same round's sweep/verdict
  // collected is skipped instead of unrefing freed memory. The dedup matters
  // for SOUNDNESS: a second entry for the same pin would dereference the
  // child at drain time AFTER the first entry's unref freed it (the drain's
  // fetch_and on freed memory). One flag, one entry, one release.
  if ((h->sweepGrace.fetch_or(kPendingPinFlag, std::memory_order_acq_rel) & kPendingPinFlag) != 0) {
    if (DrDebugOn()) {
      dbgDrSkipPending.fetch_add(1, std::memory_order_relaxed);
    }
    return;  // already pending - the first entry owns the release
  }
  if (DrDebugOn()) {
    dbgDrQueued.fetch_add(1, std::memory_order_relaxed);
  }
  // Thread-local batch (same shape as the candidate buffer): container churn
  // detaches children on every destroy - a per-detach mutex would tax the
  // hot path (container-churn benchmarks regressed measurably); the batch
  // amortizes the lock to one acquisition per kNewbornBatchFlush detaches.
  if (EmbedTeardown()) {
    // Host teardown: the thread-local batch's destructor may already have
    // run - push directly under the mutex.
    std::lock_guard<std::mutex> lock(dataReleaseMutex_);
    pendingDataReleases_.push_back(h);
    return;
  }
  auto &batch = DataReleaseBatch().batch;
  batch.push_back(h);
  if (batch.size() < kDataReleaseBatchFlush) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(dataReleaseMutex_);
    pendingDataReleases_.insert(pendingDataReleases_.end(), batch.begin(), batch.end());
  }
  batch.clear();
  // Volume cap: pending children sit on the all-objects list and inflate the
  // incremental live count the adaptive threshold scales with - unbounded
  // pending growth would feed back into a higher threshold and starve the
  // very rounds that drain it (the churn-ratchet face). Past the cap, ask
  // for a drain-only round: cheap, and it releases the pins.
  if (pendingDataReleases_.size() > kPendingDataReleaseCap && vm_ != nullptr) {
    vm_->HandleGcThreshold(true);
  }
}

void GcCollector::FlushThreadDataReleaseBatch() {
  auto &wrap = DataReleaseBatch();
  if (wrap.batch.empty()) {
    return;
  }
  std::lock_guard<std::mutex> lock(dataReleaseMutex_);
  pendingDataReleases_.insert(pendingDataReleases_.end(), wrap.batch.begin(), wrap.batch.end());
  wrap.batch.clear();
}

bool GcCollector::PendingDataReleasePressure() {
  std::lock_guard<std::mutex> lock(dataReleaseMutex_);
  return pendingDataReleases_.size() > kPendingDataReleaseCap;
}

bool GcCollector::HasPendingDataReleases() {
  {
    std::lock_guard<std::mutex> lock(dataReleaseMutex_);
    if (!pendingDataReleases_.empty()) {
      return true;
    }
  }
  return !DataReleaseBatch().batch.empty();
}

// TLS-batch destructor: the last-chance flush for a thread that exits
// without another drain (worker teardown, pool thread). The collector is a
// leaked singleton, so the mutex is always valid here.
GcCollector::DataReleaseBatchWrap::~DataReleaseBatchWrap() {
  if (batch.empty()) {
    return;
  }
  std::lock_guard<std::mutex> lock(GcCollector::instance().dataReleaseMutex_);
  GcCollector::instance().pendingDataReleases_.insert(GcCollector::instance().pendingDataReleases_.end(), batch.begin(),
                                                      batch.end());
  batch.clear();
}

void GcCollector::DrainPendingDataReleases() {
  // Fold this thread's deferred-batch residue in first: a drain without it
  // would miss children detached since the last flush on this thread.
  FlushThreadDataReleaseBatch();
  if (DrDebugOn()) {
    std::fprintf(stderr,
                 "[DRDBG] totals queued=%llu skipPinned=%llu skipPending=%llu ghost=%llu stale=%llu pendingNow=%zu\n",
                 (unsigned long long)dbgDrQueued.load(std::memory_order_relaxed),
                 (unsigned long long)dbgDrSkipPinned.load(std::memory_order_relaxed),
                 (unsigned long long)dbgDrSkipPending.load(std::memory_order_relaxed),
                 (unsigned long long)dbgDrGhost.load(std::memory_order_relaxed),
                 (unsigned long long)dbgDrStale.load(std::memory_order_relaxed), pendingDataReleases_.size());
  }
  std::vector<GcHeader *> pending;
  {
    std::lock_guard<std::mutex> lock(dataReleaseMutex_);
    pending.swap(pendingDataReleases_);
  }
  for (GcHeader *h : pending) {
    // Stale-entry gate FIRST, before any header touch: an entry whose child
    // already died (free-site canary intact) names memory that may have been
    // REUSED - the flag ticket below would then read or clear the NEW
    // occupant's pending-pin state (the silent wrong-ticket / wrong-unref
    // shape behind the DRAIN-DEAD busts on the pool-thread safepoint UT).
    // The probe reads shadow/canary only, never live-slot semantics, so it
    // is safe on freed memory. Under a plain release build (no canary paint)
    // the gate is inert and the drain keeps the ticket-only discipline.
    if (memdbg::MemDebugOn() || memdbg::DeadRefOn()) {
      uint64_t canary = 0;
      if (lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &canary) && slab().DeadRefCanaryHit(h, &canary)) {
        if (DrDebugOn()) {
          dbgDrStale.fetch_add(1, std::memory_order_relaxed);
        }
        continue;
      }
    }
    // Dead-child probe (AL_DEAD_REF): a pending entry whose child already
    // died (free-site canary present) means the pin accounting lost a unit.
    if (memdbg::DeadRefOn()) {
      uint64_t canary = 0;
      if (lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &canary) && slab().DeadRefCanaryHit(h, &canary)) {
        std::fprintf(stderr, "[DRAIN-DEAD] pending release on freed child: h=%p type=%d\n", (void *)h, (int)h->type);
        std::fflush(stderr);
        *(volatile int *)0 = 0;
      }
    }
    // Release-ticket discipline: a same-round sweep/verdict collection
    // cleared the flag via FreeObject - the pin's memory is gone, skip. A
    // flag already clear at drain time (ghost) means the object's flag was
    // wiped without its entry being consumed - the wedge signature the
    // sweep-grace accumulation face produced.
    if ((h->sweepGrace.fetch_and(~kPendingPinFlag, std::memory_order_acq_rel) & kPendingPinFlag) == 0) {
      if (DrDebugOn()) {
        dbgDrGhost.fetch_add(1, std::memory_order_relaxed);
      }
      continue;
    }
    GcUnrefNoCandidate(h);
  }
}

void GcCollector::RequestDeferredPressureRound() {
  if (vm_ != nullptr) {
    // Drain-only round: retired buffers return to the slab without any
    // mark/sweep - allocator churn must not demand full collections.
    vm_->HandleGcThreshold(true);
  }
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
// cross-coroutine aliasing that SPEC 13.5 already puts on the user, and the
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

// ---------- Newborn registry + candidate buffer (cycle mode) ----------

void GcCollector::RegisterNewborn(GcHeader *h) {
  // TLS batch push, no lock: the birth pin's release no longer goes through
  // the registry (the kBirthPinFlag arbitration owns exactly one release),
  // so the batch entry is bookkeeping for the prune's classification only -
  // it can lag arbitrarily behind the birth without a soundness cost. The
  // batch reaches the prune via the safepoint-arrival splice (or the thread
  // exit's wrapper destructor).
  NewbornBatch().batch.push_back(NewbornRec{h, CandidateGenOf(h)});
  newbornPending_.fetch_add(1, std::memory_order_relaxed);
  if (NewbornBatch().batch.size() > kNewbornPruneThreshold && vm_ != nullptr) {
    // Prune rides a drain-only round: cheap, and it must not wait for a
    // collect-level trigger since every lingering entry pins its object.
    vm_->HandleGcThreshold(true);
  }
}

GcCollector::NewbornBatchWrap::~NewbornBatchWrap() {
  // Thread exit: splice the residue so a worker/pool thread that never
  // reached another safepoint still has its newborns classified (the
  // entries hold raw pointers; the epoch/stamp checks at prune time retire
  // anything freed meanwhile).
  GcCollector::instance().FlushNewbornBatch();
}

void GcCollector::FlushNewbornBatch() {
  auto &batch = NewbornBatch().batch;
  if (batch.empty()) {
    return;
  }
  std::lock_guard<std::mutex> lock(newbornMutex_);
  newbornPendingList_.insert(newbornPendingList_.end(), batch.begin(), batch.end());
  batch.clear();
}

void GcReleaseNewbornPin(GcHeader *h) { GcCollector::instance().ReleaseNewbornPin(h); }

void GcCollector::ReleaseNewbornPin(GcHeader *h) {
  if (EmbedTeardown()) {
    // Host teardown: ReleaseAll frees the heap wholesale; nothing to
    // release against. Skip.
    return;
  }
  // Flag arbitration, no registry: exactly one clearer of kBirthPinFlag
  // owns the pin's refcount unit. A first reference that finds the flag
  // already clear lost the race (the prune's release pass or another
  // thread's first reference consumed the unit) and does nothing. The
  // release may cascade into a destroy whose child releases re-enter
  // here - the flag keeps every path exactly-once.
  if ((h->sweepGrace.fetch_and(~kBirthPinFlag, std::memory_order_acq_rel) & kBirthPinFlag) != 0) {
    GcUnrefNoCandidate(h);
  }
}

void GcCollector::PruneNewborns() {
  // Runs inside the sweeping gate (BeginSweep..EndSweep): destroy cascades
  // racing this walk are claim-deferred into EndSweep like any other round.
  //
  // Soundness contract (TLS-batch edition): the classified entries were
  // spliced at safepoint arrivals and every ALang thread is parked at the
  // barrier, so no first reference can race the pass; the flag arbitration
  // keeps the release exactly-once regardless. Identity reads the header
  // bytes directly - slab pages stay mapped for the process lifetime, so a
  // freed slot's stamp/generation fields sit in place and a mismatch retires
  // the entry (the old per-entry SafeReadQword mach trap cost ~470ns per
  // entry and made any accumulate-then-classify design untenable); the freed
  // slot itself is only ever probed through its ASan shadow bytes, never
  // dereferenced.
  std::vector<NewbornRec> batch;
  {
    std::lock_guard<std::mutex> lock(newbornMutex_);
    batch.swap(newbornPendingList_);
  }
  std::vector<GcHeader *> releasePins;  // referenced newborns: release the pin's unit
  for (const NewbornRec &rec : batch) {
    GcHeader *h = rec.h;
    // Freed-slot guard BEFORE the identity read: an eagerly un-pinned newborn
    // (the first reference's flag arbitration released the pin's unit and the
    // RC path ran the destroy) leaves the entry naming a freed-unreused slot,
    // and the poison layer seals [8..slotSize) at free - the plain read below
    // would shadow-fault before the stamp compare could retire the entry (the
    // prune use-after-poison crash on the fibonacci smoke). Probe the shadow
    // bytes only (never the slot); a freed-then-reused slot is unpoisoned but
    // carries the free-time generation bump, so the stamp/gen check retires
    // it. A live slot is always unpoisoned - no false retire.
    if (memdbg::MemDebugOn() && slab_.AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
      continue;
    }
    // Identity in one plain read (bytes 8..15): the registered stamp
    // (offset 9) and the candidate generation (10..11) - a freed-then-reused
    // slot carries a bumped generation, an unreused freed slot lost its
    // stamp at free (FreeObject clears flags; the stamp lives in the same
    // header region the free path rewrites... the poison paint starts at
    // offset 8, so a freed-unreused slot reads poisoned bytes here and
    // fails the stamp compare - either way the entry retires).
    uint64_t probe = 0;
    std::memcpy(&probe, reinterpret_cast<const uint8_t *>(h) + 8, sizeof(probe));
    if (((probe >> 8) & 0xff) != kRegisteredStamp || ((probe >> 16) & 0xffff) != rec.gen) {
      continue;
    }
    if ((h->sweepGrace.load(std::memory_order_relaxed) & kBirthPinFlag) == 0) {
      // First reference already released the pin through the flag
      // arbitration - the entry's classification work is done.
      continue;
    }
    const uint64_t rc = h->refcount.load(std::memory_order_relaxed) & ~kInternedFlag;
    if (rc == 0) {
      // Died inside the round (a round-internal release drove it to zero;
      // the destroy is claim-deferred into EndSweep). The pin's unit died
      // with the object - drop the entry.
      continue;
    }
    if (rc == 1) {
      // Abandoned newborn: keep the birth pin and LEAK the object until VM
      // teardown (ReleaseAll frees the heap wholesale). Destroying here is
      // unsafe by construction: native handout windows (module API LangSlot
      // holders, non-participant I/O threads) can borrow a just-created
      // object across rounds without any refcount edge or barrier
      // participation, and a destroy under such a borrow is the
      // premature-free family (the pty/stdout churn crashes). Abandonment
      // only happens on exception paths mid-construction, so the leak is
      // bounded and rare. The entry drops: the release mechanism is the
      // flag now, so a late first reference releases the pin without any
      // registry lookup.
      h->sweepGrace.fetch_and(~kBirthPinFlag, std::memory_order_acq_rel);
      abandonedNewborns_.fetch_add(1, std::memory_order_relaxed);
      continue;
    }
    // Referenced newborn that never took the eager release: release the
    // pin's unit (flag clear precedes the unref so GcUnrefImpl's candidacy
    // check sees the release as a real decrement).
    h->sweepGrace.fetch_and(~kBirthPinFlag, std::memory_order_acq_rel);
    releasePins.push_back(h);
  }
  for (GcHeader *h : releasePins) {
    GcUnref(h);
  }
  roundAcc_.abandonedNewborns = abandonedNewborns_.load(std::memory_order_relaxed);
  newbornPending_.store(0, std::memory_order_relaxed);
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

void GcCollector::FreeObject(GcHeader *obj) {
  // Weak-clear choke point: every free path funnels here. The destroy path
  // in GcUnrefImpl already set the dying flag and cleared before its
  // cascade, but the collector-driven frees (island members, sweep victims)
  // die with rc>0 and never ran that hook - set the flag and clear their
  // weak referers here so no get() can observe freed memory. Idempotent for
  // the destroy path (the shard lookup returns an empty entry).
  if ((obj->sweepGrace.load(std::memory_order_relaxed) & kWeakDyingFlag) == 0) {
    obj->sweepGrace.fetch_or(kWeakDyingFlag, std::memory_order_acq_rel);
    WeakRegistry::ClearTarget(obj);
  }
  // Ledger reset: recs are keyed by address, so a freed node's counters must
  // not bleed into the next object allocated at the same address.
  memdbg::ClearNodeLedger(reinterpret_cast<uint64_t>(obj));
  // Double-free entry probe (AL_DEAD_REF): FreeObject's flag cleanup runs
  // BEFORE the free-site canary paint, so a second FreeObject on an already-
  // freed slot flips a canary bit and blinds the [SLABDBL] check downstream.
  // Bust HERE, on the first canary read, with both frees' attribution.
  if (memdbg::DeadRefOn()) {
    uint64_t canary = 0;
    if (GcCollector::instance().slab().DeadRefCanaryHitFast(obj, &canary)) {
      std::fprintf(stderr, "[SLABDBL2] double FreeObject: obj=%p type=%d\n", (void *)obj, (int)obj->type);
      std::fflush(stderr);
      *(volatile int *)0 = 0;
    }
  }
  // RC-free-held probe (forensic, AL_RC_FREE_HELD=1): the refcount path just
  // decided this object is dead, yet a live frame slot may still reference
  // it - the premature-free family. A hit names the exact frame and slot
  // whose holder the mark roots missed (or whose ref was consumed twice).
  // Gated on SweepInProgress: the frame-stack walk reads OTHER executors'
  // stacks, which is only safe when every thread is parked at the barrier
  // (EndSweep's deferred-destroy drain runs there; mutator-thread frees
  // skip the probe and rely on the trap/REFREC evidence instead).
  if (rcFreeHeldProbeOn_ && vm_ != nullptr && rcFreeHeldBudget_ > 0 && obj->type == GcType_Object &&
      SweepInProgress()) {
    --rcFreeHeldBudget_;
    vm_->ScanExecFramesForPtr(obj);
  }
  // Weak-registry probe (forensic, AL_RAWHOLDER_PROBE=1): a destroy the RC path
  // decided is final must not be referenced by any raw-pointer registry.
  // try_lock per registry keeps destroys fired from inside a registry
  // critical section (prune/detach paths) deadlock-free - they skip.
  if (weakHolderProbeOn_ && weakHolderProbeBudget_ > 0 && !EmbedTeardown() && vm_ != nullptr) {
    --weakHolderProbeBudget_;
    vm_->ScanWeakRegistriesForPtr(obj);
  }
  // Unlink under the register mutex: GcNew splices run on any worker, and an
  // unguarded unlink racing a splice corrupts the all-objects list (cycles
  // that hang the next mark phase's ClearAllMarks walk). The destructor may
  // cascade GcUnref->FreeObject on children - each takes the mutex for its
  // own unlink, so no recursion on this mutex occurs here.
  //
  // Parked-registration guard (kPendingRegFlag): an object allocated mid-
  // sweep is not on the all-objects list yet - its prev/next are stale slab
  // memory, and a same-round destroy (deferred into EndSweep's drain, which
  // runs BEFORE the pending splice) reached here with a null/garbage prev:
  // the unlink wrote through null+0x18 (the downstream crash family).
  // Skip the unlink; EndSweep's splice skips the dead entry by the same
  // cleared flag.
  if ((obj->sweepGrace.fetch_and(~kPendingRegFlag, std::memory_order_acq_rel) & kPendingRegFlag) != 0) {
    // Parked and freed before publication: nothing to unlink. ERASE the
    // pending entry here - EndSweep's splice loop cannot consult the in-slot
    // flag after this free (the slot returns to the slab poisoned, and the
    // flag read itself faulted on it - the use-after-poison family), so the
    // registration list must not carry the dead pointer past this point.
    std::lock_guard<std::mutex> lock(pendingRegMutex_);
    for (auto it = pendingRegistrations_.begin(); it != pendingRegistrations_.end(); ++it) {
      if (*it == obj) {
        pendingRegistrations_.erase(it);
        break;
      }
    }
  } else {
    std::lock_guard<std::mutex> lock(registerMutex_);
    obj->prev->next = obj->next;
    obj->next->prev = obj->prev;
  }
  liveCount_.fetch_sub(1, std::memory_order_relaxed);
  // Candidate/pending-pin flag cleanup: a freed object's buffer entries are
  // recognized as dead at round time by these cleared flags (see
  // BufferCandidate / DeferDataChildRelease).
  if ((obj->sweepGrace.load(std::memory_order_relaxed) & (kCandidateFlag | kPendingPinFlag)) != 0) {
    obj->sweepGrace.fetch_and(~(kCandidateFlag | kPendingPinFlag), std::memory_order_relaxed);
  }
  // The weak bits must not leak into the slot's next occupant: a recycled
  // header inheriting the dying flag would make every upgrade against the
  // new object decline forever.
  obj->sweepGrace.fetch_and(~(kWeakDyingFlag | kWeakReferedBit), std::memory_order_relaxed);

  size_t size = 0;
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      size = sizeof(Object);
      o->~Object();
      break;
    }
    case GcType_List: {
      auto *a = reinterpret_cast<List *>(obj);
      size = sizeof(List);
      a->~List();
      break;
    }
    case GcType_Dict: {
      auto *d = reinterpret_cast<Dict *>(obj);
      size = sizeof(Dict);
      d->~Dict();
      break;
    }
    case GcType_Set: {
      auto *s = reinterpret_cast<Set *>(obj);
      size = sizeof(Set);
      s->~Set();
      break;
    }
    case GcType_String: {
      auto *gs = reinterpret_cast<GcString *>(obj);
      size = sizeof(GcString);
      gs->~GcString();
      break;
    }
    case GcType_Bytes: {
      auto *gb = reinterpret_cast<GcBytes *>(obj);
      size = sizeof(GcBytes);
      gb->~GcBytes();
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      size = sizeof(HeapFrame);
      hf->~HeapFrame();
      break;
    }
    case GcType_ExceptionInfo: {
      auto *ex = reinterpret_cast<ExceptionInfo *>(obj);
      size = sizeof(ExceptionInfo);
      ex->~ExceptionInfo();
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      size = sizeof(Iterator);
      it->~Iterator();
      break;
    }
    default: {
      return;
    }
  }
  // Candidate-entry generation bump: a buffered entry must never be
  // confused with this slot's next occupant at round time (the round
  // compares entry generation vs header generation - see CandidateGenOf).
  // Must precede the slab return: once the slot is allocatable it may be
  // reused and re-stamped. The padding survives placement-new, so the bump
  // persists until this slot is freed again.
  {
    uint16_t gen;
    std::memcpy(&gen, reinterpret_cast<const uint8_t *>(obj) + 10, sizeof(gen));
    gen = static_cast<uint16_t>(gen + 1);
    std::memcpy(reinterpret_cast<uint8_t *>(obj) + 10, &gen, sizeof(gen));
  }
  slab_.Free(obj, size);
}

// Deferred container-buffer frees (see SlabAllocator::DeferFree). The list
// is drained at every collection quorum, so it holds at most one round of
// deallocations.
//
// Double-retire detection uses a retired marker written into the buffer's
// (already destroyed) payload instead of scanning the list: container
// churn between two quorums routinely retires hundreds of thousands of
// buffers, and a per-push scan over that list is quadratic - benchmark
// loops with per-iteration container allocation ground to a multi-minute
// halt inside this lock. The buffer is exclusively owned by the deferred
// list between retire and drain, so its first qword is free real estate;
// the drain clears the marker before the freelist takes the memory back.
void SlabAllocator::DeferFree(void *ptr, size_t size) {
  std::lock_guard<std::mutex> lock(pageMutex_);
  if (ptr != nullptr && size >= sizeof(uint64_t)) {
    auto *stamp = reinterpret_cast<volatile uint64_t *>(ptr);
    if (*stamp == kDeferredRetireMagic) {
      std::fprintf(stderr, "[SLABDEFER] double retire: ptr=%p size=%zu (a container buffer deallocated twice)\n", ptr,
                   size);
      std::fflush(stderr);
      // Controlled bust: the abort forensics dump carries the second
      // deallocator's native backtrace (the culprit).
      *(volatile int *)0 = 0;
    }
    *stamp = kDeferredRetireMagic;
  }
  deferredFrees_.emplace_back(ptr, size);
  deferredBytes_.fetch_add(size, std::memory_order_relaxed);
  // Volume-driven round request: string-payload and container churn retires
  // buffers without any GcNew (in-place appends realloc through SlabAlloc
  // directly), so the object threshold sees none of this volume. Past the
  // pressure cap, ask for a safepoint round - the quorum barrier is the only
  // safe drain point. The load is relaxed and the collector's request path
  // coalesces, so firing this on every push past the cap is one atomic load
  // on the hot path.
  if (deferredBytes_.load(std::memory_order_relaxed) > GcCollector::kDeferredBytesPressureCap) {
    GcCollector::instance().RequestDeferredPressureRound();
  }
}

void SlabAllocator::DrainDeferredFrees() {
  std::vector<std::pair<void *, size_t>> deferred;
  {
    // Swap the list out under the lock; Free must run UNLOCKED (it takes
    // pageMutex_ internally - a recursive lock here would self-deadlock).
    std::lock_guard<std::mutex> lock(pageMutex_);
    if (deferredFrees_.empty()) {
      return;
    }
    deferred = std::move(deferredFrees_);
    deferredFrees_.clear();
    deferredBytes_.store(0, std::memory_order_relaxed);
    // Clear the retired markers before the buffers go back: a slot reused
    // from the freelist must never start life looking retired, or its own
    // eventual retire would read as a double retire.
    for (auto &d : deferred) {
      if (d.first != nullptr && d.second >= sizeof(uint64_t)) {
        *reinterpret_cast<volatile uint64_t *>(d.first) = 0;
      }
    }
  }
  for (auto &d : deferred) {
    Free(d.first, d.second);
  }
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
  SweepPhase();
  roundAcc_.sweepMs = SteadyNowMs2() - sweepStart;
  const int64_t adjustStart = SteadyNowMs2();
  AdjustThreshold();
  roundAcc_.adjustMs = SteadyNowMs2() - adjustStart;
  // Reap upvalues whose refcount reached 0 (no closures and no openUpvalues_
  // chain reference them). This must run AFTER SweepPhase so that captured
  // GC objects held in the upvalue's heapValue Slot - which were marked
  // alive via the all-upvalues trace in GcMarkRoots - are not already freed.
  // The upvalue's heapValue Slot destructor GcUnref's the captured object;
  // if that reaches 0, FreeObject runs on a still-marked object (safe).
  if (vm_ != nullptr) {
    const int64_t reapStart = SteadyNowMs2();
    vm_->ReapDeadUpvalues();
    roundAcc_.reapMs = SteadyNowMs2() - reapStart;
  }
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
  DrainPendingDataReleases();
  roundAcc_.drainMs = SteadyNowMs2() - drainStart;
  slab_.ReleaseTrappedPages();
  roundAcc_.totalMs = SteadyNowMs2() - roundStart;
  memdbg::RecordGcRound(roundAcc_, 0, slab_.PageCount());
  if (GcStatsOn()) {
    EmitStatsTrace();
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
  while (HasQueuedCandidates()) {
    BeginSweep();
    CycleRound();
    EndSweep();
  }
  // Retired container buffers (deferred slab frees) must land before the
  // leak gates read the allocator state at exit. Deferred data-child pin
  // releases drain here too: every object is pinned below, so the releases
  // cannot cascade and the batch free proceeds uniformly.
  slab_.DrainDeferredFrees();
  DrainPendingDataReleases();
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

void GcCollector::DeferFree(GcHeader *h) {
  std::lock_guard<std::mutex> lock(deferMutex_);
  deferredFrees_.push_back(h);
}

// EndSweep's deferred-destroy drain sets this to the round's swept set: a
// deferred object's slot values may reference partners the sweep already
// freed this round (the value took grace/verdict and joined toFree while the
// owner's rc-destroy was claim-deferred). Unrefing freed memory is the
// dead-object bust family; the ref is moot anyway (the target's memory is
// gone), so the release degrades to clearing the slot.
thread_local std::unordered_set<GcHeader *> *t_endSweepDeadSet = nullptr;

void GcCollector::EndSweep() {
  std::vector<GcHeader *> pending;
  {
    std::lock_guard<std::mutex> lock(deferMutex_);
    pending.swap(deferredFrees_);
    sweeping_.store(false, std::memory_order_release);
  }
  // Drain deferred frees now that the sweep no longer iterates the
  // all-objects list. Each entry's refcount already reached zero; a pinned
  // entry (0x7FFFFFFF family) is skipped by the same zero-check the inline
  // path uses. An entry whose object joined THIS round's toFree is skipped
  // by pointer match before any refcount read: the sweep already ran the
  // cascade and freed it (the slot may even be reused by a published-later
  // allocation), so its memory must not be touched here. Parked all-objects
  // publications splice back after the drain, still inside the barrier
  // window - the walks are done and no mutator has woken yet.
  // O(1) membership probe for the drain's skip below: a linear find over
  // sweepBuffer_ per deferred entry burned quadratic time under threshold-1
  // churn (thousands of both) and stalled the barrier round past the
  // sysmon's safepoint budget.
  std::unordered_set<GcHeader *> sweptSet(sweepBuffer_.begin(), sweepBuffer_.end());
  t_endSweepDeadSet = &sweptSet;
  // Duplicate-defer suppression: the same header must never appear twice in
  // one drain (a resurrect-then-redefer sequence lands two entries; the first
  // frees the slot, the second would read poisoned memory). The deferred-
  // destroy ref guard in GcRefDeadProbe closes the resurrection itself; this
  // is the drain-side belt.
  std::unordered_set<GcHeader *> drainSeen;
  // Drain census (AL_GC_STATS token "sweep"): where the deferred-destroy entries
  // go. A healthy drain shows every entry landing in exactly one bucket;
  // entries skipped with rc != 0 (pinned/survived) are the #221/#222 family.
  const bool drainDebugOn = DrDebugOn();
  uint64_t dbgEntries = 0;
  uint64_t dbgDup = 0;
  uint64_t dbgSwept = 0;
  uint64_t dbgProbe = 0;
  uint64_t dbgRcNonZero = 0;
  uint64_t dbgFreed = 0;
  for (auto *h : pending) {
    if (!drainSeen.insert(h).second) {
      ++dbgDup;
      continue;
    }
    ++dbgEntries;
    if (sweptSet.find(h) != sweptSet.end()) {
      ++dbgSwept;
      continue;
    }
    // Stale-entry guard: an entry whose slot was already freed (poisoned by
    // whichever path ran its destroy first) must not be touched - the rc
    // load below faults on the ASan shadow (the drain use-after-poison
    // family). The probe reads shadow bytes only, never the slot, so it is
    // safe on freed memory and costs nothing in release builds.
    if (memdbg::MemDebugOn() && slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
      ++dbgProbe;
      continue;
    }
    if (h->refcount.load(std::memory_order_relaxed) != 0) {
      ++dbgRcNonZero;
      continue;
    }
    CallFinalizer(h);
    UnrefChildSlots(h);
    // No manual unlink: FreeObject unlinks under the register mutex (the
    // old unlink here double-unlinked with FreeObject's own).
    FreeObject(h);
    ++dbgFreed;
  }
  if (drainDebugOn) {
    std::fprintf(
      stderr, "[DRAINDBG] entries=%llu dup=%llu swept=%llu probe=%llu rcNonZero=%llu freed=%llu sweptSetSize=%zu\n",
      (unsigned long long)dbgEntries, (unsigned long long)dbgDup, (unsigned long long)dbgSwept,
      (unsigned long long)dbgProbe, (unsigned long long)dbgRcNonZero, (unsigned long long)dbgFreed, sweptSet.size());
  }
  t_endSweepDeadSet = nullptr;
  std::vector<GcHeader *> parked;
  {
    std::lock_guard<std::mutex> lock(pendingRegMutex_);
    parked.swap(pendingRegistrations_);
  }
  if (!parked.empty()) {
    std::lock_guard<std::mutex> lock(registerMutex_);
    for (auto *h : parked) {
      // Freed-entry skip WITHOUT touching the slot: an entry whose object
      // this round's drain (or the sweep) freed carries a poisoned slot -
      // the in-slot kPendingRegFlag read below would fault on it (the
      // drain UAP family; the drain's own erase only cleans the LIVE
      // pendingRegistrations_, not this pre-drain snapshot). MarkVerify-
      // LooksFreed probes the shadow first and the free-site canary second,
      // both without dereferencing live-slot semantics.
      if (slab().MarkVerifyLooksFreed(h)) {
        continue;
      }
      // A parked object whose destroy landed in this round's drain was
      // already freed (kPendingRegFlag cleared by FreeObject's skip path) -
      // splicing freed memory would poison the all-objects list.
      if ((h->sweepGrace.load(std::memory_order_relaxed) & kPendingRegFlag) == 0) {
        continue;
      }
      h->sweepGrace.fetch_and(~kPendingRegFlag, std::memory_order_relaxed);
      h->next = sentinel_.next;
      h->prev = &sentinel_;
      sentinel_.next->prev = h;
      sentinel_.next = h;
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

namespace {

// Release one child slot on the refcount destroy path: unref the child the
// slot owns (any GC-heap type - strings were hand-decremented here before,
// but object/iterator/coro children were silently leaked, leaving them
// reachable only at refcount>0 for the sweep to kill under their surviving
// holders) and clear the slot storage. Interned strings own no reference.
// Callable slots (function/graph/class) surface only their defining module
// through GcPtr: that back-pointer is weak - the module namespace stays
// rooted by moduleCache_ and GC tracing - so the slot owns no reference on
// it and must not unref it, or destroying any frame/attr holding a closure
// steals the module cache's pin and frees the namespace under its holders.
void ReleaseChildSlot(Slot &s) {
  const SlotType type = s.Type();
  if (type != SlotFunction && type != SlotGraph && type != SlotClass) {
    GcHeader *h = s.GcPtr();
    if (h != nullptr && !IsInterned(h) &&
        (t_endSweepDeadSet == nullptr || t_endSweepDeadSet->find(h) == t_endSweepDeadSet->end())) {
      GcUnref(h);
    }
  }
  Slot::ReleaseAndClear(s);
}

}  // namespace

void GcCollector::NoteRcDestroyFrame() {
  // Same accessor RecordRefOp uses: the calling thread's executor top frame.
  // Threads outside a VM slice (native teardown, GC-only threads) record no
  // frame; the bust replay prints frame=native for those frees.
  VMExec *e = VM::CurrentThreadExec();
  if (e != nullptr && e->frameDepth_ > 0 && e->frame_ != nullptr) {
    memdbg::SetRecordFreeFrame(static_cast<uint32_t>(e->frame_->code), static_cast<uint32_t>(e->frame_->pc), true);
  } else {
    memdbg::SetRecordFreeFrame(0, 0, false);
  }
}

// Orphan side of the lockstep (see KeepDataChildrenAlive in gc_full.cc): the
// parent's child-clearing paths null the data-struct fields; drop the keep
// stamp so the orphaned struct collects on the next sweep instead of leaking
// forever. Self-linked children are this round's toFree members (memory
// valid, stamp irrelevant) - skip them.
void GcCollector::ResetDataChildGrace(GcHeader *child) {
  if (child == nullptr || child->prev == child || child->next == child) {
    return;
  }
  // Clear the keep stamp + grace counter, PRESERVING the flag bits: a
  // pending data-child release entry on the child must stay recognisable
  // for the drain's release ticket.
  child->sweepGrace.fetch_and(~(kSweepGraceCounterMask | kSweepKeepFlag), std::memory_order_relaxed);
}

void GcCollector::UnrefChildSlots(GcHeader *obj) {
  // Frameless callers (sweep pass, EndSweep drain, native teardown cascades)
  // stamp their entries with the collector site; frame-active callers keep
  // the frame identity (RecordRefOp prefers the frame stamp).
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::SweepRelease);
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      if (vm_ != nullptr) {
        vm_->UnregisterSyncPayload(o);
      }
      o->attrs.ForEach([](uint32_t key, Slot &val) { ReleaseChildSlot(val); });
      for (auto &v : o->flatAttrs) {
        ReleaseChildSlot(v);
      }
      // Schedule the data children's pin releases for the round drain
      // (DrainPendingDataReleases): the pins stay live until then, so
      // borrow windows over the children's buffers remain valid past the
      // parent's death - the lifetime model the orphan sweep always
      // provided. A child still pinned elsewhere (e.g. an iterator
      // container hold) outlives the release on its own refcount.
      auto &gc = GcCollector::instance();
      if (o->listData != nullptr) {
        gc.DeferDataChildRelease(reinterpret_cast<GcHeader *>(o->listData));
        o->listData = nullptr;
      }
      if (o->dictData != nullptr) {
        gc.DeferDataChildRelease(reinterpret_cast<GcHeader *>(o->dictData));
        o->dictData = nullptr;
      }
      if (o->setData != nullptr) {
        gc.DeferDataChildRelease(reinterpret_cast<GcHeader *>(o->setData));
        o->setData = nullptr;
      }
      if (o->generatorHf != nullptr) {
        GcUnref(reinterpret_cast<GcHeader *>(o->generatorHf));
        o->generatorHf = nullptr;
      }
      if (o->weakContainerData != nullptr) {
        delete o->weakContainerData;
        o->weakContainerData = nullptr;
      }
      if (o->waitData != nullptr) {
        delete o->waitData;
        o->waitData = nullptr;
      }
      if (o->mutexData != nullptr) {
        delete o->mutexData;
        o->mutexData = nullptr;
      }
      if (o->atomicData != nullptr) {
        delete o->atomicData;
        o->atomicData = nullptr;
      }
      if (o->chanData != nullptr) {
        delete o->chanData;
        o->chanData = nullptr;
      }
      if (o->scopeData != nullptr) {
        // Sweep-time release: drop the scope's child pins, then the payload.
        for (auto *hf : o->scopeData->children) {
          GcUnref(reinterpret_cast<GcHeader *>(hf));
        }
        delete o->scopeData;
        o->scopeData = nullptr;
      }
      if (o->weakData != nullptr) {
        // Unlink from the referent's registry list, then drop the payload.
        // No child release happens here: the payload holds no refcount unit
        // on the referent (that is the entire contract).
        WeakRegistry::Detach(o->weakData);
        delete o->weakData;
        o->weakData = nullptr;
      }
      break;
    }
    case GcType_List: {
      for (auto &e : reinterpret_cast<List *>(obj)->elements) {
        ReleaseChildSlot(e);
      }
      break;
    }
    case GcType_Dict: {
      auto *d = reinterpret_cast<Dict *>(obj);
      d->entries.ForEach([&](const Slot &key, Slot &value) {
        ReleaseChildSlot(const_cast<Slot &>(key));
        ReleaseChildSlot(value);
      });
      break;
    }
    case GcType_Set: {
      auto *s = reinterpret_cast<Set *>(obj);
      for (const Slot &m : s->members) {
        ReleaseChildSlot(const_cast<Slot &>(m));
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      if (it->container != nullptr) {
        // Ownership contract (CreateIterator): the iterator pins its container
        // for every kind, so the rc destroy path releases that hold here.
        GcHeader *h = it->container;
        if (!IsInterned(h)) {
          GcUnref(h);
        }
      }
      for (auto &s : it->slots) {
        ReleaseChildSlot(s);
      }
      it->container = nullptr;
      break;
    }
    case GcType_String: {
      break;
    }
    case GcType_Bytes: {
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          ReleaseChildSlot(s);
        }
        for (auto &s : f.vars) {
          ReleaseChildSlot(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            ReleaseChildSlot(const_cast<Slot &>(s));
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            ReleaseChildSlot(sv);
          }
        }
      }
      ReleaseChildSlot(hf->result);
      ReleaseChildSlot(hf->thrownValue);
      break;
    }
    case GcType_ExceptionInfo: {
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::DecRefChildStrings(GcHeader *obj) {
  auto decRef = [](const Slot &s) {
    GcHeader *h = const_cast<Slot &>(s).GcPtr();
    if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
        h->refcount.load(std::memory_order_relaxed) > 0) {
      h->refcount.fetch_sub(1, std::memory_order_relaxed);
    }
  };
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      o->attrs.ForEach([&](uint32_t, Slot &val) { decRef(val); });
      for (auto &v : o->flatAttrs) {
        decRef(v);
      }
      // Do NOT recurse into listData/dictData/setData: those containers are
      // tracked as their own GC objects and are swept (and string-decremented)
      // independently in the same cycle when unreachable.
      break;
    }
    case GcType_List: {
      for (auto &e : reinterpret_cast<List *>(obj)->elements) {
        decRef(e);
      }
      break;
    }
    case GcType_Dict: {
      reinterpret_cast<Dict *>(obj)->entries.ForEach([&](const Slot &key, Slot &value) {
        decRef(key);
        decRef(value);
      });
      break;
    }
    case GcType_Set: {
      for (const Slot &m : reinterpret_cast<Set *>(obj)->members) {
        decRef(m);
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      if (it->container != nullptr) {
        GcHeader *h = it->container;
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
      }
      for (auto &s : it->slots) {
        decRef(s);
      }
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          decRef(s);
        }
        for (auto &s : f.vars) {
          decRef(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            decRef(s);
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            decRef(sv);
          }
        }
      }
      decRef(hf->result);
      decRef(hf->thrownValue);
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::ClearChildSlots(GcHeader *obj) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::SweepRelease);
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      if (vm_ != nullptr) {
        vm_->UnregisterSyncPayload(o);
      }
      o->attrs.ForEach([](uint32_t key, Slot &val) { Slot::ReleaseAndClear(val); });
      for (auto &v : o->flatAttrs) {
        Slot::ReleaseAndClear(v);
      }
      ResetDataChildGrace(reinterpret_cast<GcHeader *>(o->listData));
      ResetDataChildGrace(reinterpret_cast<GcHeader *>(o->dictData));
      ResetDataChildGrace(reinterpret_cast<GcHeader *>(o->setData));
      o->listData = nullptr;
      o->dictData = nullptr;
      o->setData = nullptr;
      if (o->generatorHf != nullptr) {
        GcUnref(reinterpret_cast<GcHeader *>(o->generatorHf));
        o->generatorHf = nullptr;
      }
      if (o->weakContainerData != nullptr) {
        delete o->weakContainerData;
        o->weakContainerData = nullptr;
      }
      if (o->waitData != nullptr) {
        delete o->waitData;
        o->waitData = nullptr;
      }
      if (o->mutexData != nullptr) {
        delete o->mutexData;
        o->mutexData = nullptr;
      }
      if (o->atomicData != nullptr) {
        delete o->atomicData;
        o->atomicData = nullptr;
      }
      if (o->chanData != nullptr) {
        delete o->chanData;
        o->chanData = nullptr;
      }
      if (o->scopeData != nullptr) {
        // Pre-free clear: children are being swept; drop the scope's pins
        // without running child unref chains.
        for (auto *hf : o->scopeData->children) {
          GcUnref(reinterpret_cast<GcHeader *>(hf));
        }
        delete o->scopeData;
        o->scopeData = nullptr;
      }
      if (o->weakData != nullptr) {
        // Sweep-time release: unlink the registry node (no release - the
        // payload holds no unit) and drop the payload.
        WeakRegistry::Detach(o->weakData);
        delete o->weakData;
        o->weakData = nullptr;
      }
      break;
    }
    case GcType_List: {
      for (auto &e : reinterpret_cast<List *>(obj)->elements) {
        Slot::ReleaseAndClear(e);
      }
      break;
    }
    case GcType_Dict: {
      auto *d = reinterpret_cast<Dict *>(obj);
      d->entries.ForEach([](const Slot &key, Slot &value) {
        Slot::ReleaseAndClear(const_cast<Slot &>(key));
        Slot::ReleaseAndClear(value);
      });
      break;
    }
    case GcType_Set: {
      auto *s = reinterpret_cast<Set *>(obj);
      for (const Slot &m : s->members) {
        Slot::ReleaseAndClear(const_cast<Slot &>(m));
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      for (auto &s : it->slots) {
        Slot::ReleaseAndClear(s);
      }
      it->slots.clear();
      if (it->container != nullptr && !IsInterned(it->container)) {
        // Sweep-side release mirrors UnrefChildSlots: the iterator owned a
        // reference for every container kind, so the pre-free clear drops it
        // here. Refcounts of toFree members are pinned, so the unref cannot
        // cascade into a recursive free mid-sweep.
        GcUnref(it->container);
      }
      it->container = nullptr;
      break;
    }
    case GcType_String: {
      break;
    }
    case GcType_Bytes: {
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          Slot::ReleaseAndClear(s);
        }
        for (auto &s : f.vars) {
          Slot::ReleaseAndClear(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            Slot::ReleaseAndClear(const_cast<Slot &>(s));
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            Slot::ReleaseAndClear(sv);
          }
        }
      }
      Slot::ReleaseAndClear(hf->result);
      Slot::ReleaseAndClear(hf->thrownValue);
      break;
    }
    case GcType_ExceptionInfo: {
      auto *ex = reinterpret_cast<ExceptionInfo *>(obj);
      Slot::ReleaseAndClear(ex->payload);
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::CallFinalizer(GcHeader *obj) {
  // Second net behind the GcUnref guard: a finalizer dispatch on memory the
  // slab already freed busts with the full forensics chain instead of
  // reading the dead object's attrs (the use-after-poison capture shape).
  if (memdbg::MemDebugOn() && slab_.AsanProbeRangePublic(reinterpret_cast<char *>(obj) + 8, sizeof(uint64_t))) {
    slab_.BustDeadUnrefPublic(obj, obj->refcount.load(std::memory_order_relaxed));
  }
  if (obj->type != GcType_Object) {
    return;
  }
  // Objects freed before SetVM binds the VM (a threshold trip during VM
  // construction - OnAlloc's Collect runs with vm_ == nullptr) have no name
  // interner and no native-module surface to finalize against.
  if (vm_ == nullptr) {
    return;
  }
  auto *o = reinterpret_cast<Object *>(obj);
  auto *found = o->attrs.Find(vm_->InternName("__finalize"));
  if (found != nullptr && found->Type() == SlotNativeFunc) {
    auto *nf = found->GetNativeFunc();
    auto nativeFunc = reinterpret_cast<LangNativeFunc>(nf->func);
    auto *apiStruct = static_cast<LangModuleApi *>(nf->api);
    // nf->api is the module's SHARED api struct: parallel workers hold cached
    // shallow clones of it, and any thread may be entering a native call while
    // this finalizer runs. Never mutate the shared struct here - a worker's
    // next native call would observe heapFrame == nullptr or a stale
    // namespaceObj pointing at this dying object (UAF after the sweep frees
    // it). Run the finalizer on this thread's own clone and restore its
    // per-call fields afterwards so sequential finalizers stay isolated.
    auto *api = vm_->CloneApiForThread(apiStruct);
    void *savedHeapFrame = api->heapFrame;
    void *savedResumeContext = api->resumeContext;
    void *savedNamespaceObj = api->namespaceObj;
    api->heapFrame = nullptr;
    api->resumeContext = nullptr;
    api->namespaceObj = o;
    LangSlot args[1];
    // GcGuard prevents a re-entrant sweep if the finalizer allocates GC
    // objects (OnAlloc fires Collect when gcDisableCount_ == 0), which
    // would corrupt the sweep iteration we are currently inside.
    GcGuard _g;
    try {
      nativeFunc(api, args, 0);
    } catch (const Exception &) {
      api->heapFrame = savedHeapFrame;
      api->resumeContext = savedResumeContext;
      api->namespaceObj = savedNamespaceObj;
      throw;
    } catch (const std::exception &e) {
      api->heapFrame = savedHeapFrame;
      api->resumeContext = savedResumeContext;
      api->namespaceObj = savedNamespaceObj;
      // A native finalizer can fire mid-sweep or during teardown, where no
      // ALang frame exists to receive an error and an escaping exception
      // would terminate the process. Report loudly and let the destroy
      // cascade continue: a failing destructor must not block reclamation.
      std::fprintf(stderr, "[FATAL] native finalizer failed: %s\n", e.what());
    } catch (...) {
      api->heapFrame = savedHeapFrame;
      api->resumeContext = savedResumeContext;
      api->namespaceObj = savedNamespaceObj;
      std::fprintf(stderr, "[FATAL] native finalizer failed: unknown error\n");
    }
    api->heapFrame = savedHeapFrame;
    api->resumeContext = savedResumeContext;
    api->namespaceObj = savedNamespaceObj;
  }
}

}  // namespace vm
}  // namespace lang