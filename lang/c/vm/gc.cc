/**
 * Copyright 2025 Zhang Qinghua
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

// GC stats trace (mem_suite leak localization): env-gated stderr lines
// ("[GCSTATS] ...") sampling live object counts per GcType plus the GC
// heap's OS footprint (slab pages + live malloc-fallback bytes), emitted
// once per collection. Discriminates an accumulating object type from a
// non-GC (malloc) leak and from allocator fragmentation. Zero cost when
// AL_GC_STATS is unset.
struct GcStatsTrace {
  bool on = false;

  GcStatsTrace() { on = lang::vm::memdbg::MemDebugOn() && std::getenv("AL_GC_STATS") != nullptr; }
};

GcStatsTrace g_gcStats;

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

void GcCollector::RequestDeferredPressureRound() {
  if (vm_ != nullptr) {
    vm_->HandleGcThreshold();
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

void GcCollector::FreeObject(GcHeader *obj) {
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
  // Unlink under the register mutex: GcNew splices run on any worker, and an
  // unguarded unlink racing a splice corrupts the all-objects list (cycles
  // that hang the next mark phase's ClearAllMarks walk). The destructor may
  // cascade GcUnref->FreeObject on children - each takes the mutex for its
  // own unlink, so no recursion on this mutex occurs here.
  {
    std::lock_guard<std::mutex> lock(registerMutex_);
    obj->prev->next = obj->next;
    obj->next->prev = obj->prev;
  }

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

void GcCollector::Collect() {
  // Retired container buffers (deferred frees) return to the slab here:
  // every ALang thread is parked at the quorum, so no concurrent attrs Find
  // can be mid-walk on memory that is about to return to the freelist.
  slab_.DrainDeferredFrees();
  SweepPhase();
  AdjustThreshold();
  // Reap upvalues whose refcount reached 0 (no closures and no openUpvalues_
  // chain reference them). This must run AFTER SweepPhase so that captured
  // GC objects held in the upvalue's heapValue Slot - which were marked
  // alive via the all-upvalues trace in GcMarkRoots - are not already freed.
  // The upvalue's heapValue Slot destructor GcUnref's the captured object;
  // if that reaches 0, FreeObject runs on a still-marked object (safe).
  if (vm_ != nullptr) {
    vm_->ReapDeadUpvalues();
  }
  // AL_SLAB_VERIFY=2: validate the shared freelists right after the sweep,
  // when they hold the largest population. Env-gated inside; see gc.h.
  const uint64_t sharedNodes = slab_.VerifySharedFreelists();
  // GC round ring: the crash dump replays the last 32 rounds so the
  // allocator's recent history (freed volume, shared-freelist residency,
  // page growth) is visible at the fault site, not only in pre-crash logs.
  memdbg::RecordGcRound(lastSweepFreed_, sharedNodes, slab_.PageCount());
  // AL_SLAB_TRAP=1: return the previous round's trapped (protected) pages to
  // circulation, bounding the trapped memory to one round's free volume.
  slab_.ReleaseTrappedPages();
  // Stats sampling lives at the END of Collect, not in OnAlloc: the walk
  // below takes registerMutex_, but SweepPhase unlinks objects with raw
  // pointer ops OUTSIDE that mutex - a concurrent OnAlloc-triggered walk
  // could traverse a just-unlinked (freed) node. After SweepPhase returns,
  // only mutex-guarded RegisterObject/FreeObject mutations remain, so a
  // mutex-held walk here is safe.
  if (g_gcStats.on) {
    EmitStatsTrace();
  }
#ifdef ALANG_GC_DEBUG
  DumpDiagnostics();
#endif
}

void GcCollector::ReleaseAll() {
  // Retired container buffers (deferred slab frees) must land before the
  // leak gates read the allocator state at exit.
  slab_.DrainDeferredFrees();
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

// Same-round orphan collection: a parent joining toFree this round takes its
// stamped rc-0 data children with it NOW. Collecting them only on the next
// round left the parent's container buffers alive while every slot value
// they reference (cycle partners) was already freed - the deferred/next-round
// UnrefChildSlots of the orphan then unref'd freed partners (the mem-suite
// gc_cycle_* SIGABRT face). The children join toFree BEFORE the pin pass, so
// their own child-slot releases hit pinned partners and stay safe.
static void CollectDataChildrenNow(GcHeader *parent, std::vector<GcHeader *> &toFree) {
  if (parent->type != GcType_Object) {
    return;
  }
  auto *o = reinterpret_cast<Object *>(parent);
  GcHeader *children[3] = {
    reinterpret_cast<GcHeader *>(o->listData),
    reinterpret_cast<GcHeader *>(o->dictData),
    reinterpret_cast<GcHeader *>(o->setData),
  };
  for (GcHeader *child : children) {
    if (child == nullptr || child->marked || child->refcount.load(std::memory_order_relaxed) != 0) {
      continue;
    }
    // Self-linked = already collected this round.
    if (child->prev == child || child->next == child) {
      continue;
    }
    child->sweepGrace.store(0, std::memory_order_relaxed);
    child->prev->next = child->next;
    child->next->prev = child->prev;
    child->prev = child;
    child->next = child;
    toFree.push_back(child);
  }
}

void GcCollector::SweepPhase() {
  // Collect unmarked objects, unlink them, then clear+free.
  // Must unlink before free because malloc releases memory immediately,
  // so accessing obj->prev/next after free would be use-after-free.
  // Must also clear ALL child slots before freeing ANY object, because
  // destructors call ~Slot which may GcUnref other objects being swept.
  //
  // GcStrings/GcBytes cannot form reference cycles, so refcount > 0 means
  // alive even when unmarked (e.g., held by C++ local variables invisible to
  // GcMarkRoots). Safely skip them.
  //
  // Use the reusable sweepBuffer_ member instead of a local std::vector
  // to avoid malloc/free churn on every sweep. Under ASan, freed buffers
  // go to the quarantine, inflating RSS linearly with sweep count.
  auto &toFree = sweepBuffer_;
  toFree.clear();
  sweepVerdictBuffer_.clear();
  // Grace-lockstep PRE-PASS: stamp the rc-0 data-struct children
  // (listData/dictData/setData) of every unmarked Object with a live
  // refcount BEFORE the collection walk. The walk frees unmarked rc==0
  // objects immediately, and a data child often sits EARLIER in the
  // all-objects list than its parent - without this pre-pass the child was
  // collected before the parent's grace/verdict branch could protect it,
  // leaving the surviving parent with a dangling field that the next mark
  // round walked into freed/reused memory (the mark-phase SIGSEGV family).
  // Order-independent by construction: every parent stamps before ANY child
  // is collected. The stamps self-clear on marking or orphaning.
  {
    GcHeader *cur = sentinel_.next;
    while (cur != &sentinel_) {
      if (!cur->marked && cur->refcount.load(std::memory_order_relaxed) > 0) {
        KeepDataChildrenAlive(cur);
      }
      cur = cur->next;
    }
  }
  // Per-sweep budget for the grace-expired island verdict (full-heap passes
  // across ALL victims this round). See GcCollector::verdictScanBudget_.
  verdictScanBudget_ = 64;
  rcFreeHeldBudget_ = 32;
  // Forensic probe: sweep-live frees. An unmarked non-string object whose
  // refcount is still positive is either a reference cycle (legitimate -
  // mark-sweep exists to collect those) or a live holder invisible to the
  // mark roots (the stale-slot bug class: the sweep frees the object, the
  // holder's later slot op unrefs freed memory). Record every occurrence in
  // the memdbg sweep-live ring (replayed by dead-object busts) and echo the
  // first few of each round to stderr; classes that show up here right
  // before a [SLABDEAD] identify the premature sweep as the free path.
  // Echo cap: silent by default (capture sessions raise it via
  // AL_SWEEPLIVE_ECHO); the full per-round picture stays in the ring and
  // every dead-object bust replays it. The default-on echo flooded stderr
  // on debug/ASan builds for every rc>0 graced object under churn.
  static const int sweepLiveEchoCap = [] {
    const char *v = std::getenv("AL_SWEEPLIVE_ECHO");
    if (v == nullptr || *v == '\0') {
      return 0;
    }
    char *endp = nullptr;
    const long parsed = std::strtol(v, &endp, 10);
    if (endp == v || parsed < 0) {
      return 0;
    }
    return static_cast<int>(parsed);
  }();
  // Holder-island scan gate: AL_SWEEPLIVE_SCAN=1 runs the forensic holder
  // walk (VM::SweepLiveScanIsland) for the first few sweep-live victims of
  // each round - it names the exact untraced field or the C++-side holder
  // that keeps a "dead" object alive. Forensic builds only.
  static const bool sweepLiveScanOn = [] {
    const char *v = std::getenv("AL_SWEEPLIVE_SCAN");
    return v != nullptr && *v != '\0' && *v != '0';
  }();
  static const int sweepLiveScanCap = 8;
  int sweepLiveLogged = 0;
  // Verdict-collect emit budget: same capture-session knob as the sweep-live
  // echo (AL_SWEEPLIVE_ECHO); silent by default, ring always keeps entries.
  uint64_t verdictEmitBudget = static_cast<uint64_t>(sweepLiveEchoCap);
  int verdictScanCount = 0;
  // Independent budget for the per-victim ref-history stderr emit (see the
  // emit site below): decremented per emission so the emit closes after the
  // cap regardless of the echo counter's own gating.
  uint64_t victimEmitBudget = static_cast<uint64_t>(sweepLiveEchoCap);
  sweepScanExtra_ = &toFree;
  GcHeader *cur = sentinel_.next;
  // Watchdog progress tick: the sweep's C++ region has no slice cadence
  // checks, so the sysmon heartbeat goes stale for the whole collect. Tick
  // the collector progress counter every 1024 walked objects (and in the
  // free loop / mark drain below) - movement separates a healthy long
  // collect from a wedged one (see sysmon's collect budget).
  uint64_t walkTicks = 0;
  while (cur != &sentinel_) {
    ++walkTicks;
    if ((walkTicks & 1023) == 0) {
      collectProgress_.fetch_add(1, std::memory_order_relaxed);
    }
    GcHeader *next = cur->next;
    if (!cur->marked) {
      if (IsInterned(cur) || (cur->type == GcType_String && cur->refcount.load(std::memory_order_relaxed) > 0) ||
          (cur->type == GcType_Bytes && cur->refcount.load(std::memory_order_relaxed) > 0)) {
        cur->marked = false;
      } else {
        // Acquire load: a rc==0 read synchronizes with the claiming
        // fetch_sub (acq_rel) of a cross-thread destroy, so the claim flag
        // it published before the sub is visible here.
        const uint64_t rc = cur->refcount.load(std::memory_order_acquire);
        if (rc == 0 && (cur->sweepGrace.load(std::memory_order_acquire) & kDestroyDeferredFlag) != 0) {
          // A cross-thread destroy already claimed this object (GcUnref
          // deferred it into EndSweep). Leave it linked; EndSweep runs the
          // cascade and the unlink/free. Collecting it here would double-
          // destroy it.
          cur = next;
          continue;
        }
        // Sweep-live census on the FIRST grace entry only: a graced object
        // re-arrives here for up to two more rounds, and re-echoing it every
        // round would flood the capture without new information.
        const bool firstSweepLive = rc > 0 && (cur->sweepGrace.load(std::memory_order_relaxed) & kSweepGraceMask) == 0;
        if (memdbg::MemDebugOn() && firstSweepLive) {
          const char *cls = "?";
          if (cur->type == GcType_Object) {
            cls = reinterpret_cast<Object *>(cur)->className.c_str();
          } else if (cur->type == GcType_HeapFrame) {
            cls = "HeapFrame";
          } else if (cur->type == GcType_Iterator) {
            cls = "Iterator";
          } else if (cur->type == GcType_List) {
            cls = "List";
          } else if (cur->type == GcType_Dict) {
            cls = "Dict";
          } else if (cur->type == GcType_Set) {
            cls = "Set";
          }
          memdbg::RecordSweepLive(reinterpret_cast<uint64_t>(cur), rc, cls);
          if (sweepLiveLogged < sweepLiveEchoCap) {
            if (sweepLiveLogged == 0) {
#if defined(__APPLE__)
              // Slide once per echo batch: the echoed ref histories carry
              // runtime caller addresses that nm/atos need it to resolve.
              std::fprintf(stderr, "[SWEEPLIVE] image slide: 0x%llx\n",
                           (unsigned long long)_dyld_get_image_vmaddr_slide(0));
#endif
              std::fprintf(stderr, "[SWEEPLIVE] echo batch start (cap=%llu)\n", (unsigned long long)sweepLiveEchoCap);
            }
            std::fprintf(stderr, "[SWEEPLIVE] obj=%p type=%d cls=%s count=%llu\n", reinterpret_cast<void *>(cur),
                         static_cast<int>(cur->type), cls, (unsigned long long)rc);
            ++sweepLiveLogged;
          }
          if (sweepLiveScanOn && sweepLiveLogged <= sweepLiveScanCap && vm_ != nullptr) {
            // Memory is still intact (frees happen below); the scan is
            // read-only and the heap is quiesced at the safepoint barrier.
            // 1-based victim ordinal: the echo branch already incremented
            // sweepLiveLogged, so the first victim passes 1 - the raw
            // C++-memory attribution gate inside the island scan.
            vm_->sweepLiveLogged_ = sweepLiveLogged;
            vm_->SweepLiveScanIsland(cur);
          }
          // Acquisition stamp: the ref ring tail for this node shows WHO
          // took the surviving reference (native handout vs VM frame) - the
          // holder the mark walk could not see. Ref-rec gated, and capped to
          // the echo budget: objects oscillating between marked and
          // unmarked across rounds re-enter first grace every round, so an
          // uncapped emit floods stderr (~30K lines/s through the pty on
          // long-lived apps) and dominates the sweep. The ring keeps every
          // entry regardless - a dead-object bust replays the full history
          // from the ring, not from this echo. Capture sessions that need
          // the live emit raise AL_SWEEPLIVE_ECHO.
          if (memdbg::RefRecOn() && victimEmitBudget > 0) {
            --victimEmitBudget;
            memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(cur));
          }
        }
        // Sweep grace: keep an unmarked object with a live refcount for two
        // more rounds before collecting it. The roots-invisible holder seen
        // in the field churn is transient (released within a round or two);
        // true RC cycles keep failing the grace and are collected on the
        // third unmarked round. Collecting immediately freed objects under
        // live C++ holders - the premature-sweep UAF family.
        if (rc > 0 && (cur->sweepGrace.load(std::memory_order_relaxed) & kSweepGraceMask) < 2) {
          cur->sweepGrace.fetch_add(1, std::memory_order_relaxed);
          KeepDataChildrenAlive(cur);
          cur = next;
          continue;
        }
        if (rc > 0) {
          // Grace expired with the refcount still positive. Two shapes share
          // this state: a true RC cycle (every holder sits inside the unmarked
          // island - collectable) and a live holder invisible to the mark
          // roots (C++ memory - freeing here is the premature-sweep UAF
          // family). Park the object; the holder-island verdict after the
          // walk decides. It stays heap-linked and rc-managed until then.
          sweepVerdictBuffer_.push_back(cur);
          cur = next;
          continue;
        }
        // Orphaned-keep check: a data struct stamped by a still-kept parent
        // (KeepDataChildrenAlive) survives here. The stamp clears when the
        // child is marked again or when the parent's child-clearing paths
        // orphan it, so an unmarked rc==0 object WITHOUT the stamp is a true
        // orphan/cycle and still collects.
        if ((cur->sweepGrace.load(std::memory_order_relaxed) & kSweepGraceMask) >= kSweepGraceKeep) {
          cur = next;
          continue;
        }
        cur->prev->next = cur->next;
        cur->next->prev = cur->prev;
        cur->prev = cur;
        cur->next = cur;
        toFree.push_back(cur);
        CollectDataChildrenNow(cur, toFree);
      }
    } else {
      // Marks stay set after this walk: the grace-expired verdict pass below
      // needs the round's mark state to distinguish a mark-edge holder from a
      // cycle partner, and ReapDeadUpvalues (Collect) wants survivors marked.
      // The next mark round clears them first thing (ClearAllMarks).
      cur->sweepGrace.store(0, std::memory_order_relaxed);
    }
    cur = next;
  }
  // Grace-expired verdict pass: decide each parked victim with the round's
  // marks intact and the full toFree set visible (sweepScanExtra_). A victim
  // whose island is rooted outside the mark roots (C++ holder, or a mark edge
  // on a live holder) stays heap-linked - the rc path frees it the round its
  // real holder releases it. An island that closes entirely under unmarked
  // GC holders is a true RC cycle and joins toFree. Budget exhaustion and
  // unattributable fan-in keep the object: a leak is recoverable, a premature
  // free under a live holder is not.
  for (auto *v : sweepVerdictBuffer_) {
    if (v->refcount.load(std::memory_order_relaxed) == 0) {
      v->prev->next = v->next;
      v->next->prev = v->prev;
      v->prev = v;
      v->next = v;
      toFree.push_back(v);
      continue;
    }
    if ((v->sweepGrace.load(std::memory_order_relaxed) & kSweepGraceMask) >= kSweepGraceKeep) {
      continue;  // cached KeepAlive verdict from an earlier round
    }
    if (vm_ != nullptr && vm_->SweepIslandVerdict(v) == VM::SweepVerdict::KeepAlive) {
      v->sweepGrace.store(kSweepGraceKeep, std::memory_order_relaxed);
      KeepDataChildrenAlive(v);
      if (memdbg::MemDebugOn()) {
        const char *cls = "?";
        if (v->type == GcType_Object) {
          cls = reinterpret_cast<Object *>(v)->className.c_str();
        }
        std::fprintf(stderr,
                     "[SWEEPKEEP] obj=%p type=%d cls=%s rc=%llu kept: holder island rooted outside the mark roots\n",
                     reinterpret_cast<void *>(v), static_cast<int>(v->type), cls,
                     (unsigned long long)v->refcount.load(std::memory_order_relaxed));
      }
      continue;
    }
    // Verdict-collect forensics: an rc>0 object the island verdict condemns
    // had a holder the mark roots never reached - exactly the premature-free
    // family. Emit its ref-history ring BEFORE the free: the ring tail names
    // the last holder (a frame slot the mark missed, or an undeclared native
    // handout), and the registered-stamp byte at header offset 9 says whether
    // that holder declared itself to the collector.
    if (memdbg::RefRecOn() && verdictEmitBudget > 0) {
      --verdictEmitBudget;
      const char *cls = "?";
      if (v->type == GcType_Object) {
        cls = reinterpret_cast<Object *>(v)->className.c_str();
      } else if (v->type == GcType_HeapFrame) {
        cls = "HeapFrame";
      } else if (v->type == GcType_Iterator) {
        cls = "Iterator";
      } else if (v->type == GcType_List) {
        cls = "List";
      } else if (v->type == GcType_Dict) {
        cls = "Dict";
      } else if (v->type == GcType_Set) {
        cls = "Set";
      }
      const uint8_t *vbytes = reinterpret_cast<const uint8_t *>(v);
      std::fprintf(stderr, "[VERDICT-COLLECT] obj=%p type=%d cls=%s rc=%llu stamp=0x%02x grace=%llu\n",
                   reinterpret_cast<void *>(v), static_cast<int>(v->type), cls,
                   (unsigned long long)v->refcount.load(std::memory_order_relaxed), vbytes[9],
                   (unsigned long long)(v->sweepGrace.load(std::memory_order_relaxed) & kSweepGraceMask));
      memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(v));
      // Holder-island scan at the verdict moment: the condemned object had a
      // live holder the mark roots never reached. The scan names it (exec
      // frame + slot index, upvalue, or the GC-object holder chain with
      // marked flags) - the exact gap to close.
      if (sweepLiveScanOn && verdictScanCount < sweepLiveScanCap && vm_ != nullptr) {
        ++verdictScanCount;
        // sweepLiveLogged_ stays 0: the raw C++-memory pass (allowRawScan)
        // reads malloc regions ASan may have poisoned - it belongs to the
        // first-grace capture path. The verdict scan only needs the traced
        // surfaces (exec frames, upvalues, GC-object frontier).
        vm_->SweepLiveScanIsland(v);
      }
    }
    v->prev->next = v->next;
    v->next->prev = v->prev;
    v->prev = v;
    v->next = v;
    toFree.push_back(v);
    CollectDataChildrenNow(v, toFree);
  }
  sweepVerdictBuffer_.clear();
  sweepScanExtra_ = nullptr;
  // Third pass: collect strings/bytes whose refcount dropped to 0 above.
  // GcStrings/GcBytes hold no GC-managed children, so a single extra pass
  // suffices (no cascading re-collection is required). A claimed object
  // (cross-thread destroy deferred into EndSweep) is left to that drain.
  cur = sentinel_.next;
  while (cur != &sentinel_) {
    GcHeader *next = cur->next;
    if ((cur->type == GcType_String || cur->type == GcType_Bytes) && !IsInterned(cur) &&
        cur->refcount.load(std::memory_order_acquire) == 0 &&
        (cur->sweepGrace.load(std::memory_order_acquire) & kDestroyDeferredFlag) == 0) {
      cur->prev->next = cur->next;
      cur->next->prev = cur->prev;
      cur->prev = cur;
      cur->next = cur;
      toFree.push_back(cur);
    }
    cur = next;
  }
  // Pin all objects' refcounts before calling finalizers. A finalizer may modify
  // attributes, dropping the last RC reference to another object already in toFree.
  // Without pinning, GcUnref would recursively FreeObject that object, and the
  // subsequent UnrefChildSlots/FreeObject passes would operate on freed memory.
  for (auto *obj : toFree) {
    obj->refcount.store(0x7FFFFFFF, std::memory_order_relaxed);
  }
  // Call __finalize on objects with native C heap resources before clearing slots.
  // This frees native resources (e.g., FsContext for file objects) while the Object's
  // attrs are still intact so the finalizer can read __ctx pointers.
  for (auto *obj : toFree) {
    CallFinalizer(obj);
  }

  // Release every swept object's child pins (the same ReleaseChildSlot walk
  // the rc destroy path uses: GcUnref each GC child, then clear the slot).
  // The sweep was ref-neutral here (ClearChildSlots) on the assumption that
  // swept children are swept independently - but a child that is NOT in
  // toFree (graced, verdict-kept, or marked) keeps the dead parent's pin
  // forever: its refcount never reaches zero, the rc path never destroys it,
  // its native resources (FsContext etc.) leak and its finalizer never runs.
  // With the pins released, such a child dies through the normal rc path the
  // round its last real holder goes away. Cross-thread destroys racing this
  // pass defer into EndSweep (the round-active claim), and toFree members
  // absorb the unrefs through their pinned refcounts.
  for (auto *obj : toFree) {
    UnrefChildSlots(obj);
  }
  // Now safely free all objects (destructors won't call GcUnref on already-freed objects).
  // The free-path tag attributes these frees to the sweep in the memdbg
  // recent-frees ring, so a dead-object bust can tell a sweep-driven free
  // (mark-roots gap) from a refcount-driven one (arithmetic bug).
  memdbg::SetRecordFreePath(1);
  // Clear the destroying-frame stamp: sweep frees have no single mutator
  // frame, and a stamp left by an earlier rc destroy on this thread would
  // mislabel them.
  memdbg::SetRecordFreeFrame(0, 0, false);
  uint64_t freeTicks = 0;
  for (auto *obj : toFree) {
    ++freeTicks;
    if ((freeTicks & 1023) == 0) {
      collectProgress_.fetch_add(1, std::memory_order_relaxed);
    }
    FreeObject(obj);
  }
  memdbg::SetRecordFreePath(0);
  lastSweepFreed_ = toFree.size();
}
// Forensic scanner: deliberately reads freed (poison-sealed) slab slots to
// find raw pointer copies of a sweep-live victim, so the ASan shadow must
// not abort on the walk. Barrier-quiesced, single-threaded, read-only.
__attribute__((no_sanitize("address"))) int SlabAllocator::SweepLiveRawScan(uint64_t needle, uint64_t *hits,
                                                                            int maxHits) {
  // Barrier quiesced; take the page mutex so CarveNewSlot cannot extend a
  // page list mid-walk (VerifyThreadCaches runs at the same barrier).
  std::lock_guard<std::mutex> lock(pageMutex_);
  needle &= 0x0000FFFFFFFFFFFFULL;  // match NaN-boxed slot payloads, not tags
  int found = 0;
  for (size_t idx = 0; idx < buckets_.size(); ++idx) {
    const Bucket &b = buckets_[idx];
    if (b.slotSize == 0) {
      continue;
    }
    for (SlabPage *page = b.pages; page != nullptr; page = page->next) {
      const char *slots = page->Slots();
      const size_t span = b.slotsPerPage * b.slotSize;
      for (size_t off = 0; off + sizeof(uint64_t) <= span; off += alignof(std::max_align_t)) {
        // Direct load, not memcpy: ASan INTERCEPTS memcpy and validates the
        // range regardless of this function's no_sanitize, and freed slots
        // here are deliberately poisoned (the scan reads them on purpose).
        uint64_t v = *reinterpret_cast<const uint64_t *>(slots + off);
        if ((v & 0x0000FFFFFFFFFFFFULL) == needle) {
          if (found < maxHits) {
            hits[found * 2] = reinterpret_cast<uint64_t>(page);
            hits[found * 2 + 1] = static_cast<uint64_t>(slots - reinterpret_cast<const char *>(page)) + off;
          }
          ++found;
        }
      }
    }
  }
  return found;
}

// No-lock variant for the dead-object bust path (see the declaration in
// gc.h). Page-chain hops go through the safe-read primitive; slot-area reads
// are plain copies (pages stay mapped; the ASan shadow is disabled on the
// caller because freed slots are read deliberately).
__attribute__((no_sanitize("address"))) int SlabAllocator::SweepLiveRawScanUnlocked(uint64_t needle, uint64_t *hits,
                                                                                    int maxHits) {
  needle &= 0x0000FFFFFFFFFFFFULL;  // match NaN-boxed slot payloads, not tags
  int found = 0;
  for (size_t idx = 0; idx < buckets_.size(); ++idx) {
    const Bucket &b = buckets_[idx];
    if (b.slotSize == 0) {
      continue;
    }
    SlabPage *page = b.pages;
    while (page != nullptr) {
      SlabPage *next = nullptr;
      if (!SafeReadQword(reinterpret_cast<uintptr_t>(page), reinterpret_cast<uint64_t *>(&next))) {
        break;  // chain unreadable (concurrently retired): stop this bucket
      }
      const char *slots = page->Slots();
      const size_t span = b.slotsPerPage * b.slotSize;
      for (size_t off = 0; off + sizeof(uint64_t) <= span; off += alignof(std::max_align_t)) {
        // Direct load, not memcpy: ASan INTERCEPTS memcpy and validates the
        // range regardless of this function's no_sanitize, and freed slots
        // here are deliberately poisoned (the scan reads them on purpose).
        uint64_t v = *reinterpret_cast<const uint64_t *>(slots + off);
        if ((v & 0x0000FFFFFFFFFFFFULL) == needle) {
          if (found < maxHits) {
            hits[found * 2] = reinterpret_cast<uint64_t>(page);
            hits[found * 2 + 1] = static_cast<uint64_t>(slots - reinterpret_cast<const char *>(page)) + off;
          }
          ++found;
        }
      }
      page = next;
    }
  }
  return found;
}

void GcCollector::MarkPush(GcHeader *obj) {
  if (obj == nullptr || obj->marked) {
    return;
  }
  // AL_MARK_VERIFY push-time guard: the pushed pointer must be a REGISTERED
  // GC object. A raw SlabAlloc container buffer pushed as a "header" takes
  // its marked=true write on the buffer's second slot - corrupting a live
  // slot payload (the +1 misaligned-pointer crash family) - and a freed
  // slot's canary paint (which covers the stamp byte) means a stale push.
  // Checked BEFORE the marked write so the bust catches the corruptor with
  // the push-provenance ring intact.
  static const bool pushVerifyOn = std::getenv("AL_MARK_VERIFY") != nullptr;
  if (pushVerifyOn && *(reinterpret_cast<const uint8_t *>(obj) + 9) != kRegisteredStamp) {
    ReportMarkDead(obj, "mark push of unregistered memory (raw container buffer or freed slot)");
    return;
  }
  obj->marked = true;
  markPushRingObj_[markPushRingIdx_ % kMarkPushRingLen] = obj;
  markPushRingBy_[markPushRingIdx_ % kMarkPushRingLen] = markCurrentObj_;
  ++markPushRingIdx_;
  markStack_.push_back(obj);
}

// Drain the deferred mark worklist. Closure upvalues (CallableExt is not
// GC-managed) are handled with a parallel pending stack: the traceInProgress
// flag cannot guard cycles under deferred marking, so each callable is
// processed once (its upvalue slots re-push objects; re-pushes of the same
// callable are drops because the pending set is drained before re-adding...
// simple approach: a callable already on the stack is skipped via its
// traceInProgress flag set for the duration of the drain).
void GcCollector::DrainMarkStack() {
  // Unified drain: object children and closure upvalues feed each other, so
  // both stacks drain until empty. A callable already processed during this
  // drain is skipped via traceInProgress (closure upvalue cycles: A's
  // upvalues reference B, B's reference A); the flags reset at the end.
  std::vector<CallableExt *> processed;
  uint64_t markTicks = 0;
  // AL_MARK_VERIFY=1: pop-time stale-reference detector (see
  // CheckMarkedObjectAlive). The trail ring and the active flag are
  // unconditional - they feed the fatal-signal forensics path.
  static const bool markVerifyOn = std::getenv("AL_MARK_VERIFY") != nullptr;
  markPhaseActive_ = true;
  while (!markStack_.empty() || !markCallableStack_.empty()) {
    ++markTicks;
    if ((markTicks & 1023) == 0) {
      collectProgress_.fetch_add(1, std::memory_order_relaxed);
    }
    if (!markStack_.empty()) {
      GcHeader *obj = markStack_.back();
      markStack_.pop_back();
      markTrail_[markTrailIdx_ % kMarkTrailLen] = obj;
      ++markTrailIdx_;
      if (markVerifyOn) {
        CheckMarkedObjectAlive(obj);
      }
      markCurrentObj_ = obj;
      MarkProcessOne(obj);
      markCurrentObj_ = nullptr;
      continue;
    }
    CallableExt *ext = markCallableStack_.back();
    markCallableStack_.pop_back();
    if (ext->traceInProgress || ext->upvalues == nullptr) {
      continue;
    }
    ext->traceInProgress = true;
    processed.push_back(ext);
    for (int i = 0; i < ext->upvalueCount; ++i) {
      Upvalue *uv = ext->upvalues[i];
      if (uv == nullptr) {
        continue;
      }
      if (uv->isClosed) {
        MarkPushSlot(uv->heapValue);
      } else if (uv->stackPtr != nullptr) {
        MarkPushSlot(*uv->stackPtr);
      }
    }
  }
  for (auto *ext : processed) {
    ext->traceInProgress = false;
  }
  markPhaseActive_ = false;
}

// AL_MARK_VERIFY detector: a popped mark-stack object whose slot looks freed
// (ASan poison over the payload, or the free-site canary at [8..16)) is a
// live reference to dead memory - the premature-release family caught at
// mark time, in the collector's own context, before the attrs walk faults
// with no trail. All ALang threads are parked at the barrier while this
// runs, so the slot state is stable and the bust is decisive.
void GcCollector::CheckMarkedObjectAlive(GcHeader *obj) {
  if (slab_.MarkVerifyLooksFreed(obj)) {
    ReportMarkDead(obj, "freed slot popped off the mark stack (stale live reference)");
    return;
  }
  // Reachable-but-unreferenced: GcNew births objects at rc=0, but every
  // storing slot refs on insert, so a REACHED object carries at least its
  // referer's count. Exception: List/Dict/Set data structs are attached to
  // their owning Object without a GcRef (rc=0 by design, marked through the
  // parent) - skip those. All ALang threads are parked here and mid-round
  // destroys are claim-flagged, so rc==0 without the flag means the
  // reference that reached this object was never accounted - the missing
  // GcRef face (leaks now, use-after-free once the sweep grace expires).
  int rc = obj->refcount.load(std::memory_order_relaxed);
  if ((rc & ~kInternedFlag) == 0 && !IsInterned(obj) && obj->type != GcType_List && obj->type != GcType_Dict &&
      obj->type != GcType_Set && (obj->sweepGrace.load(std::memory_order_relaxed) & kDestroyDeferredFlag) == 0) {
    ReportMarkDead(obj, "reachable object with refcount 0 (unaccounted live reference)");
  }
}

// Controlled bust for a mark-phase stale reference: dump everything the
// crash-dump layer knows about the dead object plus the mark trail that
// reached it, then exit. Mirrors SlabAllocator::BustDeadUnref's emitter
// chain so the two faces share the offline symbolication flow.
void GcCollector::ReportMarkDead(GcHeader *obj, const char *reason) {
  char buf[256];
  CrashDumpBegin("mark reached a freed slab slot (premature-release family)");
  std::snprintf(buf, sizeof(buf), "[MARKDEAD] %s\n", reason);
  CrashEmitStr(buf);
  std::snprintf(buf, sizeof(buf), "[MARKDEAD] victim=%p\n", static_cast<void *>(obj));
  CrashEmitStr(buf);
  uint64_t w = 0;
  for (int off = 0; off < 64; off += 8) {
    if (SafeReadQword(reinterpret_cast<uintptr_t>(obj) + off, &w)) {
      std::snprintf(buf, sizeof(buf), "[MARKDEAD]  +%03d: %016llx\n", off, (unsigned long long)w);
    } else {
      std::snprintf(buf, sizeof(buf), "[MARKDEAD]  +%03d: <unmapped>\n", off);
    }
    CrashEmitStr(buf);
  }
  DumpMarkTrail();
  // Native backtrace of the pushing/busting context: names the exact caller
  // (the roots-walk edge or MarkProcessOne surface that produced the bad
  // push). POSIX-only, mirroring BustDeadUnref's capture.
#if !defined(_MSC_VER)
  {
    void *frames[24];
    int n = backtrace(frames, 24);
    CrashEmitStr("[MARKDEAD] bust-site backtrace (raw pc, symbolize with the image slide):\n");
    for (int i = 0; i < n; ++i) {
      std::snprintf(buf, sizeof(buf), "[MARKDEAD]  mark[%d] pc=0x%011llx\n", i,
                    (unsigned long long)reinterpret_cast<uintptr_t>(frames[i]));
      CrashEmitStr(buf);
    }
    uint64_t cur0 = 0;
    bool curOk = markCurrentObj_ != nullptr && SafeReadQword(reinterpret_cast<uintptr_t>(markCurrentObj_), &cur0);
    std::snprintf(buf, sizeof(buf), "[MARKDEAD] markCurrentObj=%p hdr=%s%016llx\n", (void *)markCurrentObj_,
                  curOk ? "" : "!", (unsigned long long)cur0);
    CrashEmitStr(buf);
  }
#endif
  // Push provenance: which object's processing pushed the victim (or a root,
  // when by==nullptr). Names the exact parent whose slot/field reached it.
  {
    size_t live = markPushRingIdx_ < kMarkPushRingLen ? markPushRingIdx_ : kMarkPushRingLen;
    size_t start = markPushRingIdx_ - live;
    CrashEmitStr("[MARKDEAD] push provenance ring (matching victim):\n");
    for (size_t k = 0; k < live; ++k) {
      size_t slot = (start + k) % kMarkPushRingLen;
      if (markPushRingObj_[slot] != obj) {
        continue;
      }
      uint64_t by0 = 0;
      bool ok =
        markPushRingBy_[slot] != nullptr && SafeReadQword(reinterpret_cast<uintptr_t>(markPushRingBy_[slot]), &by0);
      std::snprintf(buf, sizeof(buf), "[MARKDEAD]  push#%zu obj=victim by=%p byHdr=%s%016llx\n", start + k,
                    static_cast<void *>(markPushRingBy_[slot]), ok ? "" : "!", (unsigned long long)by0);
      CrashEmitStr(buf);
    }
    CrashEmitStr("[MARKDEAD]  (by=nullptr means a root push)\n");
    // Pusher payload dump: the pusher's child surfaces name which buffer
    // held the bad slot (List elements / Object data fields / Dict entries).
    {
      size_t live = markPushRingIdx_ < kMarkPushRingLen ? markPushRingIdx_ : kMarkPushRingLen;
      size_t start = markPushRingIdx_ - live;
      GcHeader *pusher = nullptr;
      for (size_t k = live; k > 0; --k) {
        size_t slot = (start + k - 1) % kMarkPushRingLen;
        if (markPushRingObj_[slot] == obj) {
          pusher = markPushRingBy_[slot];
          break;
        }
      }
      if (pusher != nullptr) {
        std::snprintf(buf, sizeof(buf), "[MARKDEAD] pusher=%p payload dump:\n", static_cast<void *>(pusher));
        CrashEmitStr(buf);
        uint64_t q[16];
        for (int i = 0; i < 16; ++i) {
          q[i] = 0;
          SafeReadQword(reinterpret_cast<uintptr_t>(pusher) + i * 8, &q[i]);
        }
        for (int i = 0; i < 16; ++i) {
          std::snprintf(buf, sizeof(buf), "[MARKDEAD]  pusher+%03d: %016llx\n", i * 8, (unsigned long long)q[i]);
          CrashEmitStr(buf);
        }
        uint32_t ptype = static_cast<uint32_t>(q[0] >> 32);
        if (ptype == GcType_List) {
          // List: header(32) + elements{begin,end,cap} + intElements{...} + intMode
          const uint64_t begin = q[4], end = q[5], cap = q[6];
          std::snprintf(buf, sizeof(buf),
                        "[MARKDEAD]  List.elements begin=%016llx end=%016llx cap=%016llx count=%lld\n",
                        (unsigned long long)begin, (unsigned long long)end, (unsigned long long)cap,
                        begin != 0 && end >= begin ? (long long)((end - begin) / 8) : -1);
          CrashEmitStr(buf);
          for (int i = 0; i < 24; ++i) {
            uint64_t w = 0;
            if (begin != 0 && SafeReadQword(begin + i * 8, &w)) {
              std::snprintf(buf, sizeof(buf), "[MARKDEAD]   elem[%d] @%llx: %016llx\n", i,
                            (unsigned long long)(begin + i * 8), (unsigned long long)w);
              CrashEmitStr(buf);
            }
          }
        }
      }
    }
  }
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  EmitSweepLiveCrashTrace();
  EmitVictimFreeHistory(reinterpret_cast<uint64_t>(obj));
  memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(obj));
  memdbg::EmitRefRingTail();
  EmitVmFrameCrashTrace();
  VM::DumpDeadObjectHolders(obj);
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::_Exit(139);
}

// Emit the mark-trail ring (oldest first, safe-read headers) and the pending
// mark-stack frontier. Called from the controlled bust above and from the
// fatal-signal dump path (DumpMarkTrailIfActive) - the ring's most recent
// entry is the object being processed when the fault hit.
void GcCollector::DumpMarkTrail() {
  char buf[256];
  size_t live = markTrailIdx_ < kMarkTrailLen ? markTrailIdx_ : kMarkTrailLen;
  size_t start = markTrailIdx_ - live;
  std::snprintf(buf, sizeof(buf), "[MARKTRAIL] last %zu processed mark objects (oldest first):\n", live);
  CrashEmitStr(buf);
  for (size_t k = 0; k < live; ++k) {
    GcHeader *h = markTrail_[(start + k) % kMarkTrailLen];
    uint64_t w0 = 0;
    uint64_t w1 = 0;
    bool ok0 = SafeReadQword(reinterpret_cast<uintptr_t>(h), &w0);
    bool ok1 = SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &w1);
    std::snprintf(buf, sizeof(buf), "[MARKTRAIL]  #%zu obj=%p hdr0=%s%016llx hdr1=%s%016llx\n", start + k,
                  static_cast<void *>(h), ok0 ? "" : "!", (unsigned long long)w0, ok1 ? "" : "!",
                  (unsigned long long)w1);
    CrashEmitStr(buf);
  }
  size_t frontier = markStack_.size() < 64 ? markStack_.size() : 64;
  std::snprintf(buf, sizeof(buf), "[MARKTRAIL] pending frontier (top first, %zu of %zu):\n", frontier,
                markStack_.size());
  CrashEmitStr(buf);
  for (size_t k = 0; k < frontier; ++k) {
    GcHeader *h = markStack_[markStack_.size() - 1 - k];
    uint64_t w0 = 0;
    bool ok0 = SafeReadQword(reinterpret_cast<uintptr_t>(h), &w0);
    std::snprintf(buf, sizeof(buf), "[MARKTRAIL]  f%zu obj=%p hdr0=%s%016llx\n", k, static_cast<void *>(h),
                  ok0 ? "" : "!", (unsigned long long)w0);
    CrashEmitStr(buf);
  }
}

void GcCollector::DumpMarkTrailIfActive() {
  if (!markPhaseActive_) {
    return;
  }
  DumpMarkTrail();
  // The trail's most recent entry is the object whose processing faulted:
  // run the full victim-history chain on it so the fatal-signal path matches
  // the controlled bust's evidence (free/ref history + holder census).
  if (markTrailIdx_ > 0) {
    GcHeader *last = markTrail_[(markTrailIdx_ - 1) % kMarkTrailLen];
    EmitVictimFreeHistory(reinterpret_cast<uint64_t>(last));
    memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(last));
    VM::DumpDeadObjectHolders(last);
  }
}

// Slot-aware push: heap pointers queue for marking; closure slots queue the
// callable for deferred upvalue processing (mirrors TraceSlot's contract).
void GcCollector::MarkPushSlot(const Slot &slot) {
  if (auto *h = slot.GcPtr()) {
    MarkPush(h);
    return;
  }
  SlotType st = slot.Type();
  if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
    CallableExt *ext = slot.GetCallable();
    if (ext != nullptr && ext->upvalues != nullptr) {
      markCallableStack_.push_back(ext);
    }
  }
}

void GcCollector::TraceSlot(const Slot &slot) {
  if (auto *h = slot.GcPtr()) {
    MarkPush(h);
    return;
  }
  // Closures are NOT GC-managed (refcounted), but their upvalues can reference
  // GC objects. GcMarkRoots only traces open upvalues on the VM's openUpvalues_
  // chain; once a capturing frame returns its upvalues close and leave that
  // chain, so captured non-string objects (Dict/List/Object) become invisible
  // to marking and get swept while the closure still references them. That
  // dangling reference leads to a double-free and slab freelist corruption
  // (segfault in SlabAllocator::Alloc). Queue the callable for deferred
  // upvalue processing in DrainMarkStack (traceInProgress cannot guard cycles
  // under deferred marking, so the drain processes each queued callable once).
  SlotType st = slot.Type();
  if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
    CallableExt *ext = slot.GetCallable();
    if (ext != nullptr && ext->upvalues != nullptr) {
      markCallableStack_.push_back(ext);
    }
  }
}

void GcCollector::TraceObject(GcHeader *obj) { MarkPush(obj); }

// Process one object off the mark worklist: mark it and push its children.
// Deferred marking (explicit worklist instead of recursion) keeps the mark
// phase safe for arbitrarily deep object graphs - the parallel runtime can
// legitimately build chains thousands of levels deep (e.g. module-var slots
// holding coroutine handles across an iteration loop), which overflowed the
// 8MB main-stack when marking recursed.
void GcCollector::MarkProcessOne(GcHeader *obj) {
  // Concurrent native mutation guard (see DrainMarkStack's callers): a worker
  // inside a NATIVE call (GcGuard-active) cannot park at the barrier and may
  // be mutating containers through the module API (ApiListAppend/ApiDictPut
  // rehash/realloc, all under VM::ContainerGuard). Walking elements/entries/
  // attrs WITHOUT the same lock reads mid-rehash state and freed old buffers
  // - stale slots and dangling control pointers crash the walk (the
  // AdvancePastEmpty SIGSEGV family). Scoped per walk (not per drain) so
  // in-flight native calls interleave between objects; lock ordering matches
  // every mutation path (container lock first, then slab/malloc).
  auto markGuard = [this]() {
    return vm_ != nullptr ? std::optional<VM::ContainerGuard>(std::in_place, *vm_) : std::nullopt;
  };
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      {
        auto guard = markGuard();
        for (auto it = o->attrs.begin(); it != o->attrs.end(); ++it) {
          MarkPushSlot(it.Value());
        }
        for (auto &v : o->flatAttrs) {
          MarkPushSlot(v);
        }
      }
      if (o->listData != nullptr) {
        MarkPush(&o->listData->header);
      }
      if (o->dictData != nullptr) {
        MarkPush(&o->dictData->header);
      }
      if (o->setData != nullptr) {
        MarkPush(&o->setData->header);
      }
      break;
    }
    case GcType_List: {
      auto guard = markGuard();
      for (auto &e : reinterpret_cast<List *>(obj)->elements) {
        MarkPushSlot(e);
      }
      break;
    }
    case GcType_Dict: {
      auto guard = markGuard();
      reinterpret_cast<Dict *>(obj)->entries.ForEach([this](const Slot &key, Slot &value) {
        MarkPushSlot(key);
        MarkPushSlot(value);
      });
      break;
    }
    case GcType_Set: {
      auto guard = markGuard();
      for (const Slot &m : reinterpret_cast<Set *>(obj)->members) {
        MarkPushSlot(m);
      }
      break;
    }
    case GcType_String: {
      break;  // No children to trace
    }
    case GcType_Bytes: {
      break;  // No children to trace
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      MarkPushSlot(hf->retainedClosure);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          MarkPushSlot(s);
        }
        for (auto &s : f.vars) {
          MarkPushSlot(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            MarkPushSlot(s);
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            MarkPushSlot(sv);
          }
        }
        if (f.moduleObject != nullptr) {
          MarkPush(reinterpret_cast<GcHeader *>(f.moduleObject));
        }
      }
      MarkPushSlot(hf->result);
      MarkPushSlot(hf->thrownValue);
      // Parked result observers are reachable only through this frame's
      // waiter list (MnParkForResult registers them in no scheduler queue
      // and no park registry); without this trace the sweep frees them
      // mid-wait regardless of refcount.
      for (auto *waiter : hf->resultWaiters) {
        MarkPush(reinterpret_cast<GcHeader *>(waiter));
      }
      // The observing side of the same pair: a parked observer pins its
      // target through resultPinFor (MnWaitForResult's GcRef). The pin is a
      // refcount edge the sweep ignores - after the target leaves every
      // queue (FinishCoro pop) the pin can be the only reachability left,
      // so the mark walk must traverse it or the sweep frees a frame whose
      // result is still pending observation.
      if (hf->resultPinFor != nullptr) {
        MarkPush(reinterpret_cast<GcHeader *>(hf->resultPinFor));
      }
      Upvalue *uv = hf->openUpvalues;
      while (uv != nullptr) {
        if (uv->isClosed) {
          MarkPushSlot(uv->heapValue);
        }
        uv = uv->next;
      }
      break;
    }
    case GcType_ExceptionInfo: {
      auto *ex = reinterpret_cast<ExceptionInfo *>(obj);
      MarkPushSlot(ex->payload);
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      if (it->container != nullptr) {
        MarkPush(it->container);
      }
      for (auto &s : it->slots) {
        MarkPushSlot(s);
      }
      break;
    }
    default: {
      break;
    }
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
        if (slab_.DeferredBytes() > kDeferredBytesPressureCap || nowMs - last >= kGcRequestIntervalFloorMs) {
          lastDeferredRequestMs_.store(nowMs, std::memory_order_relaxed);
          vm_->HandleGcThreshold();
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
  for (auto *h : pending) {
    if (sweptSet.find(h) != sweptSet.end()) {
      continue;
    }
    if (h->refcount.load(std::memory_order_relaxed) != 0) {
      continue;
    }
    CallFinalizer(h);
    UnrefChildSlots(h);
    // No manual unlink: FreeObject unlinks under the register mutex (the
    // old unlink here double-unlinked with FreeObject's own).
    FreeObject(h);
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
  // Count live objects remaining after sweep
  int liveCount = 0;
  GcHeader *cur = sentinel_.next;
  while (cur != &sentinel_) {
    ++liveCount;
    cur = cur->next;
  }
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

// Grace-lockstep for the rc-0 data-struct children (called from SweepPhase):
// listData/dictData/setData are attached WITHOUT a GcRef (refcount 0 by
// design; the owning Object is their only lifetime), but the sweep's grace
// path protects only objects with a live refcount. An unmarked graced (or
// verdict-kept) parent therefore had its data struct swept out from under
// it; the dangling field then fed the next round's mark walk freed/reused
// memory (garbage entries buffers, misaligned child slots - the
// mark-phase SIGSEGV family). While the parent survives a sweep unmarked,
// stamp its data-struct children with the same keep verdict. The stamp
// self-clears when the child is marked again (the marked branch resets
// sweepGrace) and is dropped when the child-clearing paths orphan it, so
// the child dies within a round of its parent's real death.
void GcCollector::KeepDataChildrenAlive(GcHeader *parent) {
  if (parent->type != GcType_Object) {
    return;
  }
  auto *o = reinterpret_cast<Object *>(parent);
  GcHeader *children[3] = {
    reinterpret_cast<GcHeader *>(o->listData),
    reinterpret_cast<GcHeader *>(o->dictData),
    reinterpret_cast<GcHeader *>(o->setData),
  };
  for (GcHeader *child : children) {
    if (child == nullptr || child->marked) {
      continue;
    }
    // Self-linked = already collected into this round's toFree set; the free
    // loop does not re-check grace, and touching late-walk members is
    // pointless (they are about to die regardless of any stamp).
    if (child->prev == child || child->next == child) {
      continue;
    }
    child->sweepGrace.store(kSweepGraceKeep, std::memory_order_relaxed);
  }
}

// Orphan side of the lockstep: the parent's child-clearing paths null the
// data-struct fields; drop the keep stamp so the orphaned struct collects on
// the next sweep instead of leaking forever. Self-linked children are this
// round's toFree members (memory valid, stamp irrelevant) - skip them.
static void ResetDataChildGrace(GcHeader *child) {
  if (child == nullptr || child->prev == child || child->next == child) {
    return;
  }
  child->sweepGrace.store(0, std::memory_order_relaxed);
}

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
    } catch (...) {
      api->heapFrame = savedHeapFrame;
      api->resumeContext = savedResumeContext;
      api->namespaceObj = savedNamespaceObj;
      throw;
    }
    api->heapFrame = savedHeapFrame;
    api->resumeContext = savedResumeContext;
    api->namespaceObj = savedNamespaceObj;
  }
}

}  // namespace vm
}  // namespace lang