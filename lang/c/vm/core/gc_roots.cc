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

// GC root registration: frame-stack tracing, the full root walk
// (GcMarkRoots) and the allocation-threshold hook, extracted verbatim
// from vm.cc.
#include "vm/vm.h"
#include "common/logger.h"
#include "vm/crash_dump.h"

#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "vm/gc_children.h"

namespace lang {
namespace vm {

void VM::TraceFrameStack(GcCollector &gc, std::vector<Frame> &stack) {
  for (size_t i = 0; i < stack.size(); ++i) {
    auto &f = stack[i];
    for (auto &v : f.vars) {
      gc.TraceSlot(v);
    }
    for (auto &s : f.slots) {
      gc.TraceSlot(s);
    }
    if (f.names) {
      for (auto &[_, s] : *f.names) {
        gc.TraceSlot(s);
      }
    }
    if (f.savedVars != nullptr) {
      for (auto &sv : *f.savedVars) {
        gc.TraceSlot(sv);
      }
    }
    if (f.moduleObject != nullptr) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(f.moduleObject));
    }
  }
}

void VM::GcMarkRoots() {
  auto &gc = GcCollector::instance();

  // Clear all marks before tracing. GcNew sets marked=true on every freshly
  // allocated object (a stale guard); without this clear, those objects appear
  // "already marked" to TraceObject (which early-returns on marked objects),
  // so SweepPhase treats them as alive even when unreachable. The net effect
  // was that nothing allocated since the last sweep was freed on the *next*
  // sweep - cycles accumulated across the whole program when only one GC fired
  // (e.g. gc_cycle_basic). With this clear, mark-sweep behaves correctly:
  // only roots reachable from the stack/frames/modules end up marked, and
  // unreachable new objects are freed. C++-local GC temporaries are protected
  // by GcGuard (GC is deferred while a guard is active) or, for the
  // list/set/dict intrinsics, by temporary root registration (traced below);
  // any temporary not covered by either is a latent UAF bug that marked=true
  // was masking.
  gc.ClearAllMarks();

  // 2. Temporary C++-local roots (objects created by the list/set/dict
  //    intrinsics before they are pushed onto the operand stack). The
  //    registry is shared across threads: the barrier collector must see
  //    registrations made by OTHER parked executors/pool threads too
  //    (e.g. a sorted() key comparator parked mid-callback on another
  //    executor - a thread_local registry made those temporaries invisible
  //    here and the sweep freed them under the parked owner).
  std::vector<GcHeader *> tempRoots = gc.SnapshotTempRoots();
  for (GcHeader *t : tempRoots) {
    gc.TraceObject(t);
  }

  // 1. All frames in E().frameStack_, not just [0, E().frameDepth_). Frames at
  //    [E().frameDepth_, size()) are stale: PopFrame and exception unwind leave
  //    them in place without clearing their vars/slots. SweepPhase frees
  //    unmarked non-string objects regardless of refcount, so a stale frame
  //    holding the only reference to an object would let the sweep free it
  //    before PushFrame's reset GcUnrefs the slot - a use-after-free. Tracing
  //    all frames (like the HeapFrame trace in gc.cc already does for hf->stack)
  //    keeps stale-frame references marked and safe. Stale slots are released
  //    when the frame is reused (PushFrame clears vars/slots). Never-used
  //    default-constructed frames (empty vars/slots, null pointers) are safe.
  TraceFrameStack(gc, E().frameStack_);

  // 1b. Saved main stack during coroutine execution (GC safety)
  //     Same stale-frame rationale as section 1: trace all frames, not just
  //     [0, coroSavedDepth_).
  if (E().coroSavedStack_ != nullptr) {
    TraceFrameStack(gc, *E().coroSavedStack_);
  }

  // 1c. Parallel-runtime roots: scheduler-owned runnable coroutines and every
  //     registered worker executor's live state. Workers are parked at the
  //     safepoint barrier while this runs, so their frame stacks are stable.
  //     A parked worker's saved main stack (coroSavedStack_) and thrown slot
  //     hold GC references exactly like the main thread's.
  if (sched_ != nullptr) {
    {
      std::lock_guard<std::mutex> lock(sched_->mu_);
      for (auto *hf : sched_->globalQueue_) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
      }
      for (auto &dq : sched_->localQueues_) {
        for (auto *hf : dq) {
          gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
        }
      }
      for (auto *hf : sched_->inFlightDrives_) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
      }
    }
    for (auto *we : RegisteredExecs()) {
      TraceFrameStack(gc, we->frameStack_);
      if (we->coroSavedStack_ != nullptr) {
        TraceFrameStack(gc, *we->coroSavedStack_);
      }
      gc.TraceSlot(we->thrownValue_);
      gc.TraceSlot(we->coroExceptionValue_);
      if (we->currentCoro_ != nullptr) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(we->currentCoro_));
      }
    }
    // The main thread's executor (execDefault_) is never registered in
    // sched_->execs_ (only MnWorkerLoop registers); a worker collector must
    // trace it the same way: main can sit at the safepoint barrier mid-
    // nested-drive with live frames in its exec (a native callback
    // re-entering ALang observes .result and pumps), and its currentCoro_
    // may be a frame popped from every queue mid-slice.
    TraceFrameStack(gc, execDefault_.frameStack_);
    if (execDefault_.coroSavedStack_ != nullptr) {
      TraceFrameStack(gc, *execDefault_.coroSavedStack_);
    }
    gc.TraceSlot(execDefault_.thrownValue_);
    gc.TraceSlot(execDefault_.coroExceptionValue_);
    if (execDefault_.currentCoro_ != nullptr) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(execDefault_.currentCoro_));
    }
    // Pool-thread execs (chunk callbacks etc.): their frames hold live GC
    // references while a native call drives ALang code on a pool thread.
    std::lock_guard<std::mutex> poolLock(poolExecMutex_);
    for (auto *pe : poolExecs_) {
      TraceFrameStack(gc, pe->frameStack_);
      if (pe->coroSavedStack_ != nullptr) {
        TraceFrameStack(gc, *pe->coroSavedStack_);
      }
      gc.TraceSlot(pe->thrownValue_);
      gc.TraceSlot(pe->coroExceptionValue_);
      if (pe->currentCoro_ != nullptr) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(pe->currentCoro_));
      }
    }
  }

  // 2. Module cache
  for (auto &[_, s] : moduleCache_) {
    gc.TraceSlot(s);
  }

  // 2a. Class-init var snapshots (Code::cachedClassInitVars): the snapshots
  // own strong refs to the attr-initializer values (lists/dicts/sets built
  // by the class init bytecode) and are held in C++ memory the graph walk
  // does not otherwise reach. Untraced, those values graded unmarked every
  // round (the mark-root-invisible family downstream).
  for (auto &cd : codes_) {
    if (cd.cachedClassInitVars == nullptr) {
      continue;
    }
    const auto *snapVars = static_cast<const std::vector<Slot> *>(cd.cachedClassInitVars);
    for (const Slot &snapVar : *snapVars) {
      gc.TraceSlot(snapVar);
    }
  }

  // 2b. Native module cache - trace namespace objects
  for (auto &[_, entry] : nativeModuleCache_) {
    if (entry.namespaceObj != nullptr) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(entry.namespaceObj));
    }
  }

  // 3. Upvalue heap values
  // Open upvalues (in the E().openUpvalues_ chain) point to live frame vars which
  // are already traced via the frame walk above. Closed upvalues are NOT in
  // the chain (CloseUpvaluesForFrame unlinks them) but still hold a captured
  // GC reference in heapValue. Walk the all-upvalues list to trace captured
  // values held by closed upvalues; without this, a closed upvalue whose
  // closure was freed would let the GC sweep free its captured object while
  // the upvalue's heapValue Slot still references it, leaving a dangling
  // pointer that corrupts the slab freelist when the upvalue is later reaped.
  upvaluePool_.ForEachUpvalue([&gc](Upvalue *uv) {
    if (uv->isClosed) {
      gc.TraceSlot(uv->heapValue);
    }
  });

  // 4. Thrown/coroutine exception values
  gc.TraceSlot(E().thrownValue_);
  gc.TraceSlot(E().coroExceptionValue_);

  // 5. Coroutine queues - trace all HeapFrame entries
  DrainPendingWakes();
  for (auto *hf : readyQueue_) {
    gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
  }
  // Coroutines submitted by pool execs that the coordinator has not merged
  // into readyQueue_ yet (single-worker RunFunctionToCompletion handoff).
  {
    std::lock_guard<std::mutex> lock(externalSubmitMutex_);
    for (auto *hf : externalSubmitCoros_) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
    }
  }
  for (auto *hf : CopyStdinBlockedCoros()) {
    gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
  }
  // Coroutines parked on cooperative stdout (full-buffer parks and
  // write-ownership waiters) are reachable only from these lists; without
  // tracing, a GC cycle while a coroutine is parked would sweep it. The
  // snapshots are NON-destructive: a swap-out here would unpin every parked
  // writer for the rest of the cycle and empty the drain registry.
  for (auto *hf : CopyStdoutBlockedCoros()) {
    gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
  }
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    for (auto *hf : stdoutLockWaiters_) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
    }
  }
  // Coroutines parked on a native wait (CoroBlock/CoroBlockWithCleanup) with
  // no other reference - e.g. a bare `co { s.serve() }` whose handle was
  // discarded - are kept alive by the parked-coroutine pins (see
  // ParkNativeCoros); trace them so a mark-sweep cycle mid-wait never frees
  // a frame that a wakeup or teardown will still touch.
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    for (auto *hf : nativeParkedCoros_) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
    }
  }

  // 6. Interned strings in string pool
  stringPool_.GcTraceAll();

  // 7. Trace hook function (sys.setTrace)
  gc.TraceSlot(traceHook_);

  // 8. Debug callback function (debug module)
  gc.TraceSlot(debugCallback_);

  // 8b. Exit handlers (registerExitHandler) and the main-module global-var
  // mirror used by RunExitHandlers. Without these roots, a GC cycle triggered
  // while an exit handler runs could sweep the registered functions
  // (CallableExt upvalues) or the mirrored module values.
  for (auto &h : exitHandlers_) {
    gc.TraceSlot(h);
  }
  for (auto &v : moduleVarsMirror_) {
    gc.TraceSlot(v);
  }

  // 8c. Sync-primitive and generator payloads reachable only from their
  // owning Object: channel buffers/waiters, mutex/WaitGroup/coScope waiters,
  // and the suspended HeapFrame of a generator object. The pre-parallel GC
  // relied on these coroutines being referenced elsewhere (e.g. a live
  // handle Slot in the creator's frame); the parallel runtime parks many
  // more coroutines at safepoints, so the collector traces the payloads
  // directly. Traced from the creation-time registry instead of a full-heap
  // walk - the walk made threshold-driven GC quadratic under churn (a
  // 30-second mark under ASan stalled the whole safepoint barrier).
  {
    std::lock_guard<std::mutex> lock(syncPayloadMutex_);
    for (auto *o : syncPayloadObjects_) {
      if (o == nullptr) {
        continue;
      }
      // Deliberately NOT taking each payload's primitive mutex: allocations
      // happen inside primitive critical sections (e.g. the select scan's
      // returnPair under the channel lock), and a single-worker inline
      // collection on the allocating thread - or a barrier collection on any
      // executor - acquiring the same mutex here self-deadlocks. Mutation
      // during the mark is excluded by the safepoint barrier: executor
      // threads park at slice boundaries and pool-thread members (the
      // CallFunctionAndReturn quorum guard) park at the nested dispatch
      // loop's cadence check, so no ALang execution is in flight while this
      // runs.
      if (o->chanData != nullptr) {
        for (auto &v : o->chanData->buffer) {
          gc.TraceSlot(v);
        }
        for (auto &w : o->chanData->sendWaiters) {
          if (w.hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(w.hf));
          }
          gc.TraceSlot(w.value);
        }
        for (auto &w : o->chanData->recvWaiters) {
          if (w.hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(w.hf));
          }
          gc.TraceSlot(w.value);
        }
      }
      if (o->waitData != nullptr) {
        for (auto *hf : o->waitData->waiters) {
          if (hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
          }
        }
      }
      if (o->mutexData != nullptr) {
        for (auto &w : o->mutexData->waiters) {
          if (w.hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(w.hf));
          }
        }
      }
      if (o->scopeData != nullptr) {
        for (auto *hf : o->scopeData->children) {
          if (hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
          }
        }
      }
      if (o->generatorHf != nullptr) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(o->generatorHf));
      }
    }
  }

  // 9. CallFunction auto-retainer objects (thread_local in module_api.cc)
  GcTraceCallResultRetainers(gc);
  // 9b. Native-held GC references (module api handouts): the refcount bumps
  // are invisible here, so the registry is the only thing keeping a
  // native-held object marked across the sweep.
  GcTraceNativeHeldRefs(gc);

  // Deferred marking: process the worklist until the reachable set is fully
  // marked. SweepPhase (in Collect) relies on complete marks.
  gc.DrainMarkStack();
}

// ==================== sweep-live island scan (forensic) ====================
//
// AL_SWEEPLIVE_SCAN=1: after a sweep collects its unmarked+rc>0 victims, this
// scan answers the question the SWEEPLIVE echo cannot: WHO still references
// each victim? It walks every live GC object's child surfaces (the same
// surfaces the mark walk uses) plus the VM's C++ slot holders (executor frame
// stacks - including fields GcMarkRoots does not trace - and the upvalue
// pool) and prints the holder chain. A chain ending at a MARKED object names
// the exact untraced field (the missing root edge); a chain ending with no
// GC-object holder means the holder lives in C++ memory outside the roots.
// Read-only and bounded: at most a few dozen full-heap passes per sweep.

namespace {

constexpr int kSweepLiveScanMaxHolders = 4;
constexpr int kSweepLiveScanMaxScans = 24;
constexpr int kSweepLiveScanMaxLevel = 5;

struct SweepLiveHit {
  GcHeader *holder;  // nullptr for non-GC C++ holders
  std::string edge;
};

const char *SweepLiveClassOf(GcHeader *obj) {
  switch (obj->type) {
    case GcType_Object:
      return reinterpret_cast<Object *>(obj)->className.c_str();
    case GcType_List:
      return "List";
    case GcType_Dict:
      return "Dict";
    case GcType_Set:
      return "Set";
    case GcType_String:
      return "String";
    case GcType_Bytes:
      return "Bytes";
    case GcType_HeapFrame:
      return "HeapFrame";
    case GcType_ExceptionInfo:
      return "ExceptionInfo";
    case GcType_Iterator:
      return "Iterator";
    default:
      return "?";
  }
}

// Walk one object's child surfaces exactly like MarkProcessOne and report the
// first direct reference to `victim`. Returns false when there is none.
bool SweepLiveScanChildren(GcHeader *holder, GcHeader *victim, std::string &edgeOut) {
  auto hit = [&](const Slot &s, const std::string &edge) -> bool {
    if (s.GcPtr() == victim) {
      edgeOut = edge;
      return true;
    }
    return false;
  };
  switch (holder->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(holder);
      size_t idx = 0;
      for (auto it = o->attrs.begin(); it != o->attrs.end(); ++it, ++idx) {
        if (hit(it.Value(), "attrs#" + std::to_string(idx))) {
          return true;
        }
      }
      for (size_t i = 0; i < o->flatAttrs.size(); ++i) {
        if (hit(o->flatAttrs[i], "flatAttrs[" + std::to_string(i) + "]")) {
          return true;
        }
      }
      if (o->listData != nullptr && reinterpret_cast<GcHeader *>(o->listData) == victim) {
        edgeOut = "listData";
        return true;
      }
      if (o->dictData != nullptr && reinterpret_cast<GcHeader *>(o->dictData) == victim) {
        edgeOut = "dictData";
        return true;
      }
      if (o->setData != nullptr && reinterpret_cast<GcHeader *>(o->setData) == victim) {
        edgeOut = "setData";
        return true;
      }
      break;
    }
    case GcType_List: {
      auto &elements = reinterpret_cast<List *>(holder)->elements;
      for (size_t i = 0; i < elements.size(); ++i) {
        if (hit(elements[i], "elem[" + std::to_string(i) + "]")) {
          return true;
        }
      }
      break;
    }
    case GcType_Dict: {
      size_t idx = 0;
      bool found = false;
      reinterpret_cast<Dict *>(holder)->entries.ForEach([&](const Slot &key, Slot &value) {
        if (found) {
          return;
        }
        if (key.GcPtr() == victim) {
          edgeOut = "entry[" + std::to_string(idx) + "].key";
          found = true;
        } else if (value.GcPtr() == victim) {
          edgeOut = "entry[" + std::to_string(idx) + "].value";
          found = true;
        }
        ++idx;
      });
      if (found) {
        return true;
      }
      break;
    }
    case GcType_Set: {
      auto &members = reinterpret_cast<Set *>(holder)->members;
      size_t idx = 0;
      for (const Slot &m : members) {
        if (hit(m, "member[" + std::to_string(idx) + "]")) {
          return true;
        }
        ++idx;
      }
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(holder);
      if (hit(hf->retainedClosure, "retainedClosure")) {
        return true;
      }
      if (hit(hf->result, "result")) {
        return true;
      }
      if (hit(hf->thrownValue, "thrownValue")) {
        return true;
      }
      for (size_t fi = 0; fi < hf->stack.size(); ++fi) {
        auto &f = hf->stack[fi];
        for (size_t i = 0; i < f.vars.size(); ++i) {
          if (hit(f.vars[i], "hf.vars[" + std::to_string(fi) + "][" + std::to_string(i) + "]")) {
            return true;
          }
        }
        for (size_t i = 0; i < f.slots.Size(); ++i) {
          if (hit(f.slots[i], "hf.slots[" + std::to_string(fi) + "][" + std::to_string(i) + "]")) {
            return true;
          }
        }
        if (f.names != nullptr) {
          for (auto &[nm, s] : *f.names) {
            if (hit(s, "hf.names[" + nm + "]")) {
              return true;
            }
          }
        }
        if (f.savedVars != nullptr) {
          for (size_t i = 0; i < f.savedVars->size(); ++i) {
            if (hit((*f.savedVars)[i], "hf.savedVars[" + std::to_string(fi) + "][" + std::to_string(i) + "]")) {
              return true;
            }
          }
        }
        if (f.moduleObject != nullptr && reinterpret_cast<GcHeader *>(f.moduleObject) == victim) {
          edgeOut = "hf.moduleObject[" + std::to_string(fi) + "]";
          return true;
        }
      }
      for (size_t wi = 0; wi < hf->resultWaiters.size(); ++wi) {
        if (reinterpret_cast<GcHeader *>(hf->resultWaiters[wi]) == victim) {
          edgeOut = "resultWaiters[" + std::to_string(wi) + "]";
          return true;
        }
      }
      Upvalue *uv = hf->openUpvalues;
      size_t ui = 0;
      while (uv != nullptr) {
        if (uv->isClosed && uv->heapValue.GcPtr() == victim) {
          edgeOut = "openUpvalue[" + std::to_string(ui) + "].heapValue";
          return true;
        }
        uv = uv->next;
        ++ui;
      }
      break;
    }
    case GcType_ExceptionInfo: {
      if (hit(reinterpret_cast<ExceptionInfo *>(holder)->payload, "payload")) {
        return true;
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(holder);
      if (it->container == victim) {
        edgeOut = "iterator.container";
        return true;
      }
      for (size_t i = 0; i < it->slots.size(); ++i) {
        if (hit(it->slots[i], "iterator.slots[" + std::to_string(i) + "]")) {
          return true;
        }
      }
      break;
    }
    default:
      break;
  }
  return false;
}

// Raw C++-side holder scans for one EXTERNAL verdict: slab pages (SlabAlloc
// containers), every readable mapping (thread stacks, module .data/.bss and
// the malloc heap - each hit is attributed to its mapping's pathname), and a
// census of coroutines parked with a native context (opaque C++ memory the
// roots cannot trace). Forensic builds only; the memory walk is bounded by
// an RSS growth guard so unpopulated anon pages cannot balloon RSS.
// Forensic scanner: walks slab pages and every readable mapping looking for
// raw pointer copies of a sweep-live victim - freed/poisoned memory is read
// DELIBERATELY, so the ASan shadow must not abort on the walk.
// Lines go through the `emit` sink so the dead-object bust census can write
// them into the crash dump file (plain fprintf lands on stderr only).
// slabHitsOut (optional) collects the absolute address of every slab hit so
// the caller can identify the enclosing object with safe reads.
// lockedSlabScan selects the slab-scan mode: the sweep-time island scan runs
// barrier-quiesced and takes pageMutex_ (true); the dead-object bust census
// runs at process death with unknown locks held and uses the no-lock
// safe-read variant (false).
template <typename Emit>
__attribute__((no_sanitize("address"))) void SweepLiveRawScanEmit(GcHeader *victim, Emit emit,
                                                                  std::vector<uintptr_t> *slabHitsOut,
                                                                  bool lockedSlabScan) {
  // Masked needle: VM slots store objects as NaN-boxed (kTagObject | ptr),
  // so a full-qword compare never matches a real slot holder. Compare the
  // payload bits only - raw C++ pointers and tagged slots both match.
  const uint64_t needle = reinterpret_cast<uint64_t>(victim) & 0x0000FFFFFFFFFFFFULL;
#if !defined(__APPLE__)
  // Linux RSS guard baseline; the macOS path guards with phys_footprint
  // (footprint0 below), so this is compiled on Linux only to stay -Wunused-free.
  auto rssPages = []() -> long {
    FILE *s = std::fopen("/proc/self/statm", "r");
    if (s == nullptr) {
      return -1;
    }
    long total = 0;
    long resid = 0;
    if (std::fscanf(s, "%ld %ld", &total, &resid) != 2) {
      resid = -1;
    }
    std::fclose(s);
    return resid;
  };
  const long rss0 = rssPages();
#endif

  // 1) Slab pages: a hit means a SlabAlloc-backed container (flat hash map
  //    buckets, SlabAlloc vectors) holds the victim.
  char obuf[512];
  {
    uint64_t hits[16];
    const int found = lockedSlabScan ? GcCollector::instance().slab().SweepLiveRawScan(needle, hits, 8)
                                     : GcCollector::instance().slab().SweepLiveRawScanUnlocked(needle, hits, 8);
    std::snprintf(obuf, sizeof(obuf), "[SWEEPLIVE-SCAN] slab scan: %d hit(s) for %p\n", found, (void *)victim);
    emit(obuf);
    for (int i = 0; i < found && i < 8; ++i) {
      if (slabHitsOut != nullptr) {
        slabHitsOut->push_back(static_cast<uintptr_t>(hits[i * 2]) + static_cast<uintptr_t>(hits[i * 2 + 1]));
      }
      std::snprintf(obuf, sizeof(obuf), "[SWEEPLIVE-SCAN]   slab hit page=%p byteOffset=%" PRIu64 "\n",
                    (void *)hits[i * 2], hits[i * 2 + 1]);
      emit(obuf);
    }
  }

  // 2) Every readable mapping: thread stacks (C++ locals / native frames),
  //    named module regions (a module global holding the pointer) and the
  //    malloc heap (module contexts). ASan shadow bands are skipped by
  //    address range; the RSS guard aborts the walk if population of
  //    uncommitted pages exceeds the budget.
  {
    int hitCount = 0;
    bool rssBail = false;
    int regionsScanned = 0;
#if defined(__APPLE__)
    // macOS has no /proc/self/maps: enumerate regions with
    // mach_vm_region_recurse and scan the same classes the Linux path scans
    // (writable regions = malloc heap + thread stacks + module .data). A
    // zero-hit slab scan plus a hit HERE names the stale slot's holder
    // (malloc-backed C++ structure or a native call frame).
    const uint64_t kDarwinShadowBase = 0x100000000000ULL;  // ASan arm64 high shadow
    mach_port_t task = mach_task_self();
    // Footprint guard (the Linux path's RSS guard): reading untouched pages
    // of the ASan allocator's sparse regions populates them, so the walk
    // bails once the physical footprint grows by ~400MB.
    auto footprintNow = [&task]() -> long {
      task_vm_info_data_t vmInfo;
      mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
      if (task_info(task, TASK_VM_INFO, (task_info_t)&vmInfo, &count) != KERN_SUCCESS) {
        return -1;
      }
      return static_cast<long>(vmInfo.phys_footprint / 1024);
    };
    const long footprint0 = footprintNow();
    mach_vm_address_t addr = 0;
    for (;;) {
      // Plain top-level walk (no recurse): submaps report as their outer
      // range and interior holes are handled by the 64KiB safe-read probes.
      mach_vm_size_t size = 0;
      vm_region_basic_info_data_64_t info;
      mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
      mach_port_t objName = MACH_PORT_NULL;
      kern_return_t kr =
        mach_vm_region(task, &addr, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &objName);
      if (kr != KERN_SUCCESS) {
        std::snprintf(obuf, sizeof(obuf), "[SWEEPLIVE-SCAN] region walk ended: kr=%d at addr=%llx\n", (int)kr,
                      (unsigned long long)addr);
        emit(obuf);
        break;
      }
      const uint64_t beg = addr;
      const uint64_t end = addr + size;
      addr = end;
      if ((info.protection & VM_PROT_READ) == 0 || size < 4096) {
        continue;
      }
      if (beg >= kDarwinShadowBase) {
        continue;  // ASan arm64 high shadow (the low band is x86_64 Linux only)
      }
      const uint64_t span = end - beg;
      const uint64_t cap = span > (64ULL << 20) ? (64ULL << 20) : span;
      const char *kind = (info.protection & VM_PROT_WRITE) != 0 ? "rw-heap/stack/data" : "ro";
      for (uint64_t off = 0; off + sizeof(uint64_t) <= cap; off += 8) {
        if ((off & 0xFFFFULL) == 0) {
          // Chunk probe: a reported region can still carry unmapped holes
          // (submap ranges, guard pages); one safe read per 64KiB keeps the
          // direct loads below from faulting the forensics.
          uint64_t probe = 0;
          if (!SafeReadQword(beg + off, &probe)) {
            break;
          }
          if ((off & 0x3FFFFFULL) == 0 && footprint0 >= 0) {
            const long now = footprintNow();
            if (now - footprint0 > 400000) {  // ~400MB footprint growth
              rssBail = true;
              break;
            }
          }
        }
        uint64_t v = *reinterpret_cast<const uint64_t *>(beg + off);
        if ((v & 0x0000FFFFFFFFFFFFULL) == needle && hitCount < 8) {
          ++hitCount;
          std::snprintf(obuf, sizeof(obuf),
                        "[SWEEPLIVE-SCAN]   mem hit at %p region=%s (%" PRIx64 "-%" PRIx64 " off=%" PRIu64 ")\n",
                        (void *)(beg + off), kind, beg, end, off);
          emit(obuf);
          // Context: 40 bytes around the hit, inside the region bounds.
          const uint64_t lo = (beg + off > beg + 32) ? beg + off - 32 : beg;
          const uint64_t hi = (beg + off + 40 <= end) ? beg + off + 40 : end;
          for (uint64_t a = lo & ~static_cast<uint64_t>(7); a + 8 <= hi; a += 8) {
            uint64_t w = *reinterpret_cast<const uint64_t *>(a);
            std::snprintf(obuf, sizeof(obuf), "[SWEEPLIVE-SCAN]     %012" PRIx64 ": %016llx%s\n", a,
                          (unsigned long long)w, a == beg + off ? "  <== victim ptr" : "");
            emit(obuf);
          }
        }
      }
      ++regionsScanned;
      if (rssBail) {
        break;
      }
    }
    std::snprintf(obuf, sizeof(obuf), "[SWEEPLIVE-SCAN] mem scan done: %d region(s), %d hit(s), rssBail=%d\n",
                  regionsScanned, hitCount, rssBail ? 1 : 0);
    emit(obuf);
#else
    FILE *f = std::fopen("/proc/self/maps", "r");
    if (f == nullptr) {
      emit("[SWEEPLIVE-SCAN] mem scan: cannot open /proc/self/maps\n");
    } else {
      char line[1024];
      const uint64_t kShadowLo = 0x7fff8000ULL;
      const uint64_t kShadowHi = 0x10007fff8000ULL;
      while (!rssBail && std::fgets(line, sizeof(line), f) != nullptr) {
        uint64_t beg = 0;
        uint64_t end = 0;
        char perms[8] = {0};
        if (std::sscanf(line, "%" SCNx64 "-%" SCNx64 " %7s", &beg, &end, perms) != 3) {
          continue;
        }
        if (perms[0] != 'r' || end <= beg || end - beg < 65536) {
          continue;
        }
        if (beg >= kShadowLo && beg < kShadowHi) {
          continue;  // ASan shadow bands (low + high shadow)
        }
        // Pathname: the 7th field (start end perms offset dev inode path).
        const char *p = line;
        for (int field = 0; field < 6 && p != nullptr; ++field) {
          p = std::strchr(p, ' ');
          if (p != nullptr) {
            while (*p == ' ') {
              ++p;
            }
          }
        }
        char name[256] = "<anon>";
        bool named = false;
        if (p != nullptr && *p != '\0' && *p != '\n') {
          char pathBuf[240] = {0};
          const size_t len = std::strcspn(p, "\n");
          if (len < sizeof(pathBuf)) {
            std::memcpy(pathBuf, p, len);
            pathBuf[len] = '\0';
            std::snprintf(name, sizeof(name), "%s", pathBuf);
            named = true;
          }
        }
        // Skip named file-backed regions EXCEPT the main thread stack: file
        // mappings are code/rodata (read-only or shared), and writable module
        // .data/.bss still appear as NAMED rw regions - those we keep.
        const bool mainStack = std::strstr(name, "[stack]") != nullptr;
        if (named && !mainStack && perms[1] != 'w') {
          continue;
        }
        const uint64_t span = end - beg;
        const uint64_t cap = span > (512ULL << 20) ? (512ULL << 20) : span;
        for (uint64_t off = 0; off + sizeof(uint64_t) <= cap; off += 8) {
          if ((off & ((64ULL << 20) - 1)) == 0) {
            const long now = rssPages();
            if (now >= 0 && rss0 >= 0 && now - rss0 > 100000) {  // ~400MB
              rssBail = true;
              break;
            }
          }
          uint64_t v = *reinterpret_cast<const uint64_t *>(reinterpret_cast<const char *>(beg) + off);
          if ((v & 0x0000FFFFFFFFFFFFULL) == needle && hitCount < 8) {
            ++hitCount;
            std::snprintf(obuf, sizeof(obuf),
                          "[SWEEPLIVE-SCAN]   mem hit at %p region=%s (%" PRIx64 "-%" PRIx64 " off=%" PRIu64 ")\n",
                          (void *)(beg + off), name, beg, end, off);
            emit(obuf);
            // Context: 40 bytes around the hit, inside the region bounds.
            const uint64_t lo = (beg + off > beg + 32) ? beg + off - 32 : beg;
            const uint64_t hi = (beg + off + 40 <= end) ? beg + off + 40 : end;
            for (uint64_t a = lo & ~static_cast<uint64_t>(7); a + 8 <= hi; a += 8) {
              uint64_t w = *reinterpret_cast<const uint64_t *>(a);
              std::snprintf(obuf, sizeof(obuf), "[SWEEPLIVE-SCAN]     %012" PRIx64 ": %016" PRIx64 "%s\n", a, w,
                            a == beg + off ? "  <== victim ptr" : "");
              emit(obuf);
            }
          }
        }
        if (!rssBail) {
          ++regionsScanned;
        }
      }
      std::fclose(f);
      std::snprintf(obuf, sizeof(obuf), "[SWEEPLIVE-SCAN] mem scan done: %d region(s), %d hit(s), rssBail=%d\n",
                    regionsScanned, hitCount, rssBail ? 1 : 0);
      emit(obuf);
    }
#endif
  }

  // 3) Census: coroutines parked with a native context. The ctx is opaque
  //    C++ memory; its payload is a prime EXTERNAL candidate. Only in the
  //    quiesced (island-scan) mode: the unlocked bust mode must not walk the
  //    all-objects list raw - a concurrent free would fault the forensics.
  if (lockedSlabScan) {
    int ctxCoros = 0;
    GcCollector::instance().ForEachHeapObject([&](GcHeader *h) {
      if (h->type != GcType_HeapFrame) {
        return;
      }
      auto *hf = reinterpret_cast<HeapFrame *>(h);
      if (hf->coroNativeContext.load(std::memory_order_relaxed) != nullptr) {
        std::snprintf(obuf, sizeof(obuf), "[SWEEPLIVE-SCAN] native-ctx coro=%llu state=%d ctx=%p retryPc=%zu\n",
                      (unsigned long long)hf->logCoroId, static_cast<int>(hf->state),
                      hf->coroNativeContext.load(std::memory_order_relaxed), hf->retryPc);
        emit(obuf);
        ++ctxCoros;
      }
    });
    std::snprintf(obuf, sizeof(obuf), "[SWEEPLIVE-SCAN] native-ctx coros: %d\n", ctxCoros);
    emit(obuf);
  }
}

// Plain-stderr wrapper used by the sweep-live island scan (live sweeps print
// straight to stderr; only the dead-object bust census needs the crash-file
// sink).
__attribute__((no_sanitize("address"))) void SweepLiveRawScan(GcHeader *victim) {
  SweepLiveRawScanEmit(victim, [](const char *s) { std::fputs(s, stderr); }, nullptr, true);
}

}  // namespace

// Dead-object holder census for the SLABDEAD bust path. By the time the
// detector fires, the victim's ref ring has usually been overwritten by the
// churn that kept the object alive, so "who still holds the stale slot" is
// unanswered. This census answers it once, into the crash file:
//   1. the full raw scan (slab pages, every readable mapping, native-park
//      census) locates every raw pointer copy of the victim and attributes
//      it to its region;
//   2. each slab hit is walked back with safe reads to the enclosing
//      object's header - GC-object storage and SlabAlloc container buffers
//      share the slab, so a stale Slot copy inside a live object's attrs or
//      a container buffer lands here, and the header qwords (type/refcount)
//      plus the first payload qwords identify the holder.
// The victim itself is never dereferenced (freed memory); safe reads keep a
// concurrently mutated heap from faulting the forensics. Runs at process
// death - no locks are taken or needed.
void VM::DumpDeadObjectHolders(GcHeader *victim) {
  char buf[512];
  std::snprintf(buf, sizeof(buf), "[CENSUS] dead-object holder scan for victim=%p:\n", (void *)victim);
  CrashEmitStr(buf);
  std::vector<uintptr_t> slabHits;
  SweepLiveRawScanEmit(victim, [](const char *s) { CrashEmitStr(s); }, &slabHits, false);
  for (uintptr_t hit : slabHits) {
    const uintptr_t base = hit & ~static_cast<uintptr_t>(7);
    const uintptr_t floor = base > 8192 ? base - 8192 : 0;
    // Field-offset owner scan: dict/list data structures (List/Dict/Set) are
    // GC objects held through RAW Object fields (listData/dictData/setData)
    // and Iterator::container - not through NaN-boxed slots, so the raw
    // needle's holder sits at a known offset below a plausible header.
    // Check EVERY 16-aligned candidate (the first plausible header below the
    // hit is often an unrelated neighbor) and name the exact owning field.
    struct FieldProbe {
      const char *name;
      size_t off;
      uint32_t wantType;
    };
    static const FieldProbe probes[] = {
      {"Object.listData", offsetof(Object, listData), GcType_Object},
      {"Object.dictData", offsetof(Object, dictData), GcType_Object},
      {"Object.setData", offsetof(Object, setData), GcType_Object},
      {"Object.generatorHf", offsetof(Object, generatorHf), GcType_Object},
      {"Iterator.container", offsetof(Iterator, container), GcType_Iterator},
    };
    for (uintptr_t c = (base & ~static_cast<uintptr_t>(15)); c > floor; c -= 16) {
      uint64_t q0 = 0;
      if (!SafeReadQword(c, &q0)) {
        break;  // walked out of the mapped region
      }
      const uint32_t typeHi = static_cast<uint32_t>(q0 >> 32);
      const uint64_t rcLow = q0 & 0x3fffffffULL;
      if (rcLow == 0 || rcLow > 100000000ULL) {
        continue;
      }
      for (const FieldProbe &fp : probes) {
        if (typeHi != fp.wantType || c + fp.off != hit) {
          continue;
        }
        uint64_t cls[3] = {0, 0, 0};
        for (int ci = 0; ci < 3; ++ci) {
          SafeReadQword(c + offsetof(Object, className) + ci * 8, &cls[ci]);
        }
        char className[24];
        size_t cn = 0;
        for (int ci = 0; ci < 3; ++ci) {
          for (int b = 0; b < 8; ++b) {
            char ch = static_cast<char>((cls[ci] >> (8 * b)) & 0xff);
            className[cn++] = (ch >= 0x20 && ch < 0x7f) ? ch : '.';
          }
        }
        className[23] = 0;
        std::snprintf(buf, sizeof(buf),
                      "[CENSUS] FIELD OWNER: %s holds victim: owner=%p rc=%llu type=%u className=%.23s "
                      "(owner hdr q0=%016llx)\n",
                      fp.name, (void *)c, (unsigned long long)rcLow, typeHi, className, (unsigned long long)q0);
        CrashEmitStr(buf);
      }
    }
    bool identified = false;
    for (uintptr_t c = base; c > floor; c -= 8) {
      uint64_t q0 = 0;
      if (!SafeReadQword(c, &q0)) {
        break;  // walked out of the mapped region
      }
      const uint32_t typeHi = static_cast<uint32_t>(q0 >> 32);
      const uint64_t rcLow = q0 & 0x3fffffffULL;
      if (typeHi > 12 || rcLow == 0 || rcLow > 100000000ULL) {
        continue;
      }
      uint64_t qPrev = 0;
      uint64_t qNext = 0;
      if (!SafeReadQword(c + 16, &qPrev) || !SafeReadQword(c + 24, &qNext)) {
        continue;
      }
      // Heap-list pointers: both null (unlinked) or both non-null - a
      // payload qword pair rarely matches all four checks at once.
      if ((qPrev == 0) != (qNext == 0)) {
        continue;
      }
      identified = true;
      std::snprintf(buf, sizeof(buf),
                    "[CENSUS] slab hit %p encloses header candidate at %p: q0=0x%016llx rc=%llu type=%u prev=%p "
                    "next=%p; payload qwords:\n",
                    (void *)hit, (void *)c, (unsigned long long)q0, (unsigned long long)rcLow, typeHi,
                    (void *)(uintptr_t)qPrev, (void *)(uintptr_t)qNext);
      CrashEmitStr(buf);
      for (uintptr_t a = c + 32; a + 8 <= c + 96; a += 8) {
        uint64_t w = 0;
        if (!SafeReadQword(a, &w)) {
          break;
        }
        std::snprintf(buf, sizeof(buf), "[CENSUS]   %012" PRIx64 ": %016" PRIx64 "\n", static_cast<uint64_t>(a), w);
        CrashEmitStr(buf);
      }
      break;  // the first plausible header below the hit encloses it
    }
    if (!identified) {
      std::snprintf(buf, sizeof(buf),
                    "[CENSUS] slab hit %p: no header candidate within 8KiB below "
                    "(malloc-backed container buffer?)\n",
                    (void *)hit);
      CrashEmitStr(buf);
    }
  }
  CrashEmitStr("[CENSUS] dead-object holder scan done\n");
}

// RC-free-held probe: scan every traced frame surface for a slot that still
// references a just-rc-freed object. A hit names the frame and slot whose
// holder the mark roots missed (or whose ref was consumed twice) - the exact
// evidence the premature-free family needs. Runs on the FreeObject path:
// NO locks beyond the ones listed (mu_ for the scheduler queues, the sync
// payload mutex), no allocation beyond the label strings.
void VM::ScanExecFramesForPtr(GcHeader *victim) {
  // The slot a destroy is currently releasing trivially still holds the
  // pointer (GcUnref runs BEFORE the slot's data_ is cleared) - exclude it
  // or every legitimate teardown fires a false hit.
  const void *destroyingSlot = memdbg::PeekRefSlotCtx();
  auto scanFrames = [&](std::vector<Frame> &stack, const char *label) {
    for (size_t fi = 0; fi < stack.size(); ++fi) {
      auto &f = stack[fi];
      auto check = [&](const Slot &s, const char *edge, size_t i) {
        if (s.GcPtr() == victim && (&s != destroyingSlot)) {
          std::fprintf(stderr,
                       "[RC-FREE-HELD] obj=%p cls=%s holder=%s frame=%zu edge=%s[%zu] holderSlot=%p "
                       "destroyingSlot=%p\n",
                       reinterpret_cast<void *>(victim),
                       victim->type == GcType_Object ? reinterpret_cast<Object *>(victim)->className.c_str() : "?",
                       label, fi, edge, i, reinterpret_cast<const void *>(&s), destroyingSlot);
          memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(victim));
        }
      };
      for (size_t i = 0; i < f.vars.size(); ++i) {
        check(f.vars[i], "vars", i);
      }
      for (size_t i = 0; i < f.slots.Size(); ++i) {
        check(f.slots[i], "slots", i);
      }
    }
  };
  // Parked coro frames (module-api parks) - the mark traces them via
  // nativeParkedCoros_, so a hit here means the mark itself missed.
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    for (auto *hf : nativeParkedCoros_) {
      scanFrames(hf->stack, "parkedCoro");
    }
  }
  // Sync-primitive waiters (channel send/recv entries hold parked frames).
  {
    std::lock_guard<std::mutex> lock(syncPayloadMutex_);
    for (auto *o : syncPayloadObjects_) {
      if (o == nullptr) {
        continue;
      }
      if (o->chanData != nullptr) {
        for (auto &w : o->chanData->sendWaiters) {
          if (w.hf != nullptr) {
            scanFrames(w.hf->stack, "chSendWaiter");
          }
        }
        for (auto &w : o->chanData->recvWaiters) {
          if (w.hf != nullptr) {
            scanFrames(w.hf->stack, "chRecvWaiter");
          }
        }
      }
    }
  }
  // Scheduler queues + registered executors (runnable/suspended coros).
  if (sched_ != nullptr) {
    {
      std::lock_guard<std::mutex> lock(sched_->mu_);
      for (auto *hf : sched_->globalQueue_) {
        scanFrames(hf->stack, "globalQueue");
      }
      for (auto &dq : sched_->localQueues_) {
        for (auto *hf : dq) {
          scanFrames(hf->stack, "localQueue");
        }
      }
      for (auto *hf : sched_->inFlightDrives_) {
        scanFrames(hf->stack, "inFlightDrive");
      }
    }
    for (auto *we : RegisteredExecs()) {
      scanFrames(we->frameStack_, "workerExec");
      if (we->coroSavedStack_ != nullptr) {
        scanFrames(*we->coroSavedStack_, "workerExec.saved");
      }
      if (we->currentCoro_ != nullptr) {
        scanFrames(we->currentCoro_->stack, "workerCurrent");
      }
    }
  }
  scanFrames(execDefault_.frameStack_, "execDefault");
  if (execDefault_.coroSavedStack_ != nullptr) {
    scanFrames(*execDefault_.coroSavedStack_, "execDefault.saved");
  }
  if (execDefault_.currentCoro_ != nullptr) {
    scanFrames(execDefault_.currentCoro_->stack, "mainCurrent");
  }
  std::lock_guard<std::mutex> poolLock(poolExecMutex_);
  for (auto *pe : poolExecs_) {
    scanFrames(pe->frameStack_, "poolExec");
    if (pe->coroSavedStack_ != nullptr) {
      scanFrames(*pe->coroSavedStack_, "poolExec.saved");
    }
  }
}

// Weak-registry probe (see vm.h): every C++ holder of a GC object by RAW
// pointer is checked the instant the RC path decides the object is dead. A
// hit is the premature-free family - the holder kept the object alive only
// through the sweeping collector's mark walk, and the refcount path never
// saw its reference. Each registry is taken with try_lock: a destroy fired
// from INSIDE a registry critical section (the prune/detach paths that
// GcUnref under their own mutex) must skip rather than self-deadlock on the
// non-recursive mutex - those destroys are legitimate removals by
// construction. Forensic only (AL_WEAK_PROBE=1), budget-bounded; aborts on
// the first hit so the dying object's ref history and the holder label land
// in one capture.
void VM::ScanWeakRegistriesForPtr(GcHeader *victim) {
  const void *v = reinterpret_cast<const void *>(victim);
  auto hit = [&](const char *label) {
    std::fprintf(stderr, "[WEAK-HELD] obj=%p type=%d cls=%s holder=%s\n", v, static_cast<int>(victim->type),
                 victim->type == GcType_Object ? reinterpret_cast<Object *>(victim)->className.c_str() : "?", label);
    std::fflush(stderr);
    memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(victim));
    std::abort();
  };
  auto scanHfList = [&](const auto &list, const char *label) {
    for (auto *hf : list) {
      if (reinterpret_cast<GcHeader *>(hf) == victim) {
        hit(label);
      }
    }
  };
  // Cooperative stdout parks + ownership waiters (stdoutStateMutex_).
  {
    std::unique_lock<std::mutex> lock(stdoutStateMutex_, std::try_to_lock);
    if (lock.owns_lock()) {
      scanHfList(stdoutBlockedCoros_, "stdoutBlockedCoros");
      scanHfList(stdoutLockWaiters_, "stdoutLockWaiters");
    }
  }
  // Stdin park registry.
  {
    std::unique_lock<std::mutex> lock(stdinMutex_, std::try_to_lock);
    if (lock.owns_lock()) {
      scanHfList(stdinBlockedCoros_, "stdinBlockedCoros");
    }
  }
  // Native-wait park registry (pinned, but a hit still names pin accounting).
  {
    std::unique_lock<std::mutex> lock(parkedCorosMutex_, std::try_to_lock);
    if (lock.owns_lock()) {
      scanHfList(nativeParkedCoros_, "nativeParkedCoros");
    }
  }
  // Pool-exec handoff mailbox + staged wakes + coordinator ready queue.
  {
    std::unique_lock<std::mutex> lock(externalSubmitMutex_, std::try_to_lock);
    if (lock.owns_lock()) {
      scanHfList(externalSubmitCoros_, "externalSubmitCoros");
    }
  }
  {
    std::unique_lock<std::mutex> lock(pendingWakesMutex_, std::try_to_lock);
    if (lock.owns_lock()) {
      scanHfList(pendingWakes_, "pendingWakes");
    }
  }
  scanHfList(readyQueue_, "readyQueue");
  // Scheduler queues + in-flight drives; also the resultWaiters lists of
  // every queued/parked frame (a dying observer still registered on a live
  // target would be CoroUnblock'ed through freed memory at completion).
  if (sched_ != nullptr) {
    std::unique_lock<std::mutex> lock(sched_->mu_, std::try_to_lock);
    if (lock.owns_lock()) {
      scanHfList(sched_->globalQueue_, "sched.globalQueue");
      for (auto &dq : sched_->localQueues_) {
        scanHfList(dq, "sched.localQueue");
      }
      scanHfList(sched_->inFlightDrives_, "sched.inFlightDrives");
      auto scanWaiters = [&](HeapFrame *hf, const char *label) {
        for (auto *w : hf->resultWaiters) {
          if (reinterpret_cast<GcHeader *>(w) == victim) {
            hit(label);
          }
        }
      };
      for (auto *hf : sched_->globalQueue_) {
        scanWaiters(hf, "resultWaiters(globalQueue)");
      }
      for (auto &dq : sched_->localQueues_) {
        for (auto *hf : dq) {
          scanWaiters(hf, "resultWaiters(localQueue)");
        }
      }
      for (auto *hf : sched_->inFlightDrives_) {
        scanWaiters(hf, "resultWaiters(inFlightDrives)");
      }
    }
  }
  // Sync payloads: a dying sync object still registered, or a dying frame
  // still registered as a waiter on a live payload (late completion would
  // touch freed memory).
  {
    std::unique_lock<std::mutex> lock(syncPayloadMutex_, std::try_to_lock);
    if (lock.owns_lock()) {
      for (auto *o : syncPayloadObjects_) {
        if (o == nullptr) {
          continue;
        }
        if (reinterpret_cast<GcHeader *>(o) == victim) {
          hit("syncPayloadObjects");
        }
        if (victim->type != GcType_HeapFrame) {
          continue;
        }
        if (o->chanData != nullptr) {
          for (auto &w : o->chanData->sendWaiters) {
            if (reinterpret_cast<GcHeader *>(w.hf) == victim) {
              hit("chanSendWaiters");
            }
          }
          for (auto &w : o->chanData->recvWaiters) {
            if (reinterpret_cast<GcHeader *>(w.hf) == victim) {
              hit("chanRecvWaiters");
            }
          }
        }
        if (o->waitData != nullptr) {
          for (auto *w : o->waitData->waiters) {
            if (reinterpret_cast<GcHeader *>(w) == victim) {
              hit("waitGroupWaiters");
            }
          }
        }
        if (o->mutexData != nullptr) {
          for (auto &w : o->mutexData->waiters) {
            if (reinterpret_cast<GcHeader *>(w.hf) == victim) {
              hit("mutexWaiters");
            }
          }
        }
        if (o->scopeData != nullptr) {
          for (auto *c : o->scopeData->children) {
            if (reinterpret_cast<GcHeader *>(c) == victim) {
              hit("coScopeChildren");
            }
          }
        }
      }
    }
  }
  // Native module namespace cache (entries are GcRef'd; a hit names import
  // ref accounting).
  for (auto &[name, entry] : nativeModuleCache_) {
    (void)name;
    if (entry.namespaceObj != nullptr && reinterpret_cast<GcHeader *>(entry.namespaceObj) == victim) {
      hit("nativeModuleCache");
    }
  }
  // Native-held handout registry (entries mirror real refs; a hit names a
  // release-side accounting bug - the object died with an entry standing).
  if (GcNativeHeldRegistryContains(victim)) {
    hit("nativeHeldRefs");
  }
}

void VM::SweepLiveScanIsland(GcHeader *victim) {
  // Raw C++-memory passes run once per sweep, for the first EXTERNAL verdict
  // at any level (the outmost GC-visible node of a C++-rooted island is the
  // one whose holder region the maps scan attributes). Later victims add no
  // attribution value.
  const bool allowRawScan = sweepLiveLogged_ == 1;
  bool rawScanDone = false;
  struct Node {
    GcHeader *obj;
    int level;
    std::string path;
  };
  std::vector<Node> frontier;
  frontier.push_back({victim, 0, "victim"});
  std::vector<GcHeader *> visited;
  visited.push_back(victim);
  int scans = 0;

  // Executor frame stacks: the same surfaces GcMarkRoots traces PLUS fields
  // it does not (retainedCallable) - a hit there names the missing trace.
  auto scanExecFrames = [&](std::vector<Frame> &stack, const std::string &label) {
    for (size_t fi = 0; fi < stack.size(); ++fi) {
      auto &f = stack[fi];
      auto check = [&](const Slot &s, const std::string &edge) {
        if (s.GcPtr() == victim) {
          std::fprintf(stderr, "[SWEEPLIVE-SCAN] C++ HOLDER %s frame=%zu edge=%s\n", label.c_str(), fi, edge.c_str());
        }
      };
      for (size_t i = 0; i < f.vars.size(); ++i) {
        check(f.vars[i], "vars[" + std::to_string(i) + "]");
      }
      for (size_t i = 0; i < f.slots.Size(); ++i) {
        check(f.slots[i], "slots[" + std::to_string(i) + "]");
      }
      if (f.retainedCallable.GcPtr() == victim) {
        std::fprintf(stderr,
                     "[SWEEPLIVE-SCAN] C++ HOLDER %s frame=%zu edge=retainedCallable (NOT traced by GcMarkRoots)\n",
                     label.c_str(), fi);
      }
    }
  };

  // Class-init var snapshots: owning refs held by Code::cachedClassInitVars
  // (untraced by GcMarkRoots before the 2a fix - a hit here names the
  // snapshot as the holder for the mark-invisible family).
  for (auto &cd : codes_) {
    const auto *snapVars = static_cast<const std::vector<Slot> *>(cd.cachedClassInitVars);
    if (snapVars == nullptr) {
      continue;
    }
    for (size_t si = 0; si < snapVars->size(); ++si) {
      if ((*snapVars)[si].GcPtr() == victim) {
        std::fprintf(stderr, "[SWEEPLIVE-SCAN] C++ HOLDER code=%s edge=cachedClassInitVars[%zu]\n", cd.name.c_str(),
                     si);
      }
    }
  }

  scanExecFrames(execDefault_.frameStack_, "execDefault");
  if (execDefault_.coroSavedStack_ != nullptr) {
    scanExecFrames(*execDefault_.coroSavedStack_, "execDefault.saved");
  }
  for (auto *we : RegisteredExecs()) {
    scanExecFrames(we->frameStack_, "workerExec");
    if (we->coroSavedStack_ != nullptr) {
      scanExecFrames(*we->coroSavedStack_, "workerExec.saved");
    }
  }
  {
    std::lock_guard<std::mutex> poolLock(poolExecMutex_);
    for (auto *pe : poolExecs_) {
      scanExecFrames(pe->frameStack_, "poolExec");
      if (pe->coroSavedStack_ != nullptr) {
        scanExecFrames(*pe->coroSavedStack_, "poolExec.saved");
      }
    }
  }
  // Upvalue pool: cells and closed upvalues hold captured slots.
  upvaluePool_.ForEachUpvalue([&](Upvalue *uv) {
    if (uv->heapValue.GcPtr() == victim) {
      std::fprintf(stderr, "[SWEEPLIVE-SCAN] C++ HOLDER upvalue=%p closed=%d rc=%d edge=heapValue\n", (void *)uv,
                   uv->isClosed ? 1 : 0, uv->refcount.load(std::memory_order_relaxed));
    }
  });

  while (!frontier.empty() && scans < kSweepLiveScanMaxScans) {
    Node node = frontier.back();
    frontier.pop_back();
    std::vector<SweepLiveHit> hits;
    GcCollector::instance().ForEachHeapObject([&](GcHeader *obj) {
      if (obj == node.obj) {
        return;  // a self-referencing victim is its own holder - skip
      }
      if (static_cast<int>(hits.size()) >= kSweepLiveScanMaxHolders) {
        return;
      }
      std::string edge;
      if (SweepLiveScanChildren(obj, node.obj, edge)) {
        hits.push_back({obj, edge});
      }
    });
    ++scans;
    if (hits.empty()) {
      std::fprintf(stderr,
                   "[SWEEPLIVE-SCAN] level=%d node=%p (%s, path=%s) EXTERNAL: no GC-object holder - the "
                   "reference lives in C++ memory outside every traced surface\n",
                   node.level, (void *)node.obj, SweepLiveClassOf(node.obj), node.path.c_str());
      if (allowRawScan && !rawScanDone) {
        rawScanDone = true;
        SweepLiveRawScan(node.obj);
      }
      continue;
    }
    for (auto &h : hits) {
      std::fprintf(stderr,
                   "[SWEEPLIVE-SCAN] level=%d node=%p(%s) <- holder=%p type=%d cls=%s rc=%llu marked=%d "
                   "path=%s edge=%s\n",
                   node.level, (void *)node.obj, SweepLiveClassOf(node.obj), (void *)h.holder,
                   static_cast<int>(h.holder->type), SweepLiveClassOf(h.holder),
                   (unsigned long long)h.holder->refcount.load(std::memory_order_relaxed),
                   h.holder->marked.load(std::memory_order_relaxed) ? 1 : 0, node.path.c_str(), h.edge.c_str());
      if (h.holder->marked.load(std::memory_order_relaxed)) {
        std::fprintf(stderr,
                     "[SWEEPLIVE-SCAN]   ROOT-EDGE: marked holder reaches the island via %s - the mark walk "
                     "misses this field\n",
                     h.edge.c_str());
        continue;
      }
      bool seen = false;
      for (auto *v : visited) {
        if (v == h.holder) {
          seen = true;
          break;
        }
      }
      if (!seen && node.level < kSweepLiveScanMaxLevel) {
        visited.push_back(h.holder);
        frontier.push_back({h.holder, node.level + 1, h.edge});
      }
    }
  }
  if (scans >= kSweepLiveScanMaxScans) {
    std::fprintf(stderr, "[SWEEPLIVE-SCAN] scan budget exhausted (%d full-heap passes); island walk truncated\n",
                 scans);
  }
}

void VM::SweepBatchIslandVerdicts(const std::vector<GcHeader *> &victims, std::vector<SweepVerdict> &out) {
  // Batch island verdict for a whole round's grace-expired victims, decided
  // from ONE reverse-edge heap pass plus in-memory closure walks.
  //
  // The reverse map records every heap edge whose TARGET is an unmarked,
  // non-interned object (keyed by target, values are the referencing heap
  // objects). Closure nodes are exactly the objects the old per-victim walk
  // could reach: victims (unmarked by construction), unmarked holders, and
  // their unmarked holders transitively. Edges into MARKED targets are not
  // recorded because the closure never continues through a marked node - a
  // marked source appearing in a holder list IS the keep signal, read
  // directly off the source header at walk time.
  //
  // Edge coverage: ForEachGcChild is the shared traversal (the forensic mark
  // and the cycle collector walk the same edges). The old walk used
  // SweepLiveScanChildren, the forensic scanner with the same surface set
  // minus resultPinFor - the batch therefore sees a superset of the old
  // edges. A holder visible ONLY through a surface the shared walk misses
  // degrades to a holder-less node (KeepAlive, proven C++-held): the safe
  // direction.
  //
  // Verdicts per weakly-connected component (start-invariant, so each
  // component is walked once and memoized for all its victims):
  //   - a holder with marked=true -> KeepAlive (the mark walk missed that
  //     field - the mark-gap family; proven alive);
  //   - a closure node absent from the reverse map (nothing in the heap
  //     references it) -> KeepAlive (the reference lives in C++ memory);
  //   - otherwise the island closes under unmarked GC holders ->
  //     CycleCollectable.
  // There are no per-walk caps: the closure is in-memory, so the old
  // scan-budget / level-5 / fan-in-32 caps (scan-economy guards, each of
  // which cached a KeepAlive verdict) have no role here. The one remaining
  // cap bounds the reverse-map build: past it the whole cohort is Ambiguous
  // and re-verdicted next round (uncached).
  out.assign(victims.size(), SweepVerdict::Ambiguous);
  if (victims.empty()) {
    return;
  }
  constexpr size_t kVerdictMaxEdges = 1ull << 24;  // 16M reverse edges
  std::unordered_map<GcHeader *, std::vector<GcHeader *>> holdersOf;
  holdersOf.reserve(victims.size() * 4 + 16);
  bool overflow = false;
  size_t edgeCount = 0;
  auto recordEdge = [&](GcHeader *src, GcHeader *target) {
    if (target == nullptr || target == src || IsInterned(target)) {
      return;
    }
    if (target->marked.load(std::memory_order_relaxed)) {
      return;  // closure never continues through a marked node
    }
    if (++edgeCount > kVerdictMaxEdges) {
      overflow = true;
      return;
    }
    holdersOf[target].push_back(src);
  };
  GcCollector::instance().ForEachHeapObject([&](GcHeader *obj) {
    if (overflow) {
      return;
    }
    ForEachGcChild(
      this, obj,
      [&](const Slot &s) {
        GcHeader *t = s.GcPtr();
        if (t == nullptr) {
          return;
        }
        // Callable slots resolve to their defining module - a
        // weak back-pointer, not a real reference (the same rule
        // the forensic scanner applies: its GcPtr comparison
        // names the module too). ClosureExt upvalue targets are
        // C++ memory on both walks - a target held ONLY through
        // an upvalue stays holder-less (KeepAlive): the safe
        // direction.
        const SlotType st = s.Type();
        if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
          return;
        }
        recordEdge(obj, t);
      },
      [&](GcHeader *t, bool refHeld) {
        // refHeld=false edges (weak module back-pointers, waiter
        // lists) reference real objects; record them for
        // reachability like the old walk's forensic scanner did
        // (a holder found is a holder found - keep direction).
        (void)refHeld;
        recordEdge(obj, t);
      });
  });
  if (overflow) {
    return;  // whole cohort stays Ambiguous: re-verdicted next round
  }
  // Component walks with memoization: a victim resolved by an earlier
  // component's walk inherits that verdict (the closure of a weakly-connected
  // component is start-invariant).
  std::unordered_map<GcHeader *, size_t> victimIndex;
  victimIndex.reserve(victims.size() * 2);
  for (size_t i = 0; i < victims.size(); ++i) {
    victimIndex.emplace(victims[i], i);
  }
  std::unordered_set<GcHeader *> resolved;
  resolved.reserve(victims.size() * 2);
  std::vector<GcHeader *> frontier;
  std::unordered_set<GcHeader *> compVisited;
  std::vector<size_t> compVictimIdx;
  for (size_t i = 0; i < victims.size(); ++i) {
    GcHeader *v = victims[i];
    if (resolved.find(v) != resolved.end()) {
      continue;
    }
    frontier.clear();
    compVisited.clear();
    compVictimIdx.clear();
    frontier.push_back(v);
    compVisited.insert(v);
    compVictimIdx.push_back(i);
    SweepVerdict verdict = SweepVerdict::CycleCollectable;
    bool proven = false;
    while (!frontier.empty() && !proven) {
      GcHeader *node = frontier.back();
      frontier.pop_back();
      auto it = holdersOf.find(node);
      if (it == holdersOf.end()) {
        // Nothing in the heap references this node: its surviving reference
        // lives in C++ memory the roots cannot see. Proven alive.
        verdict = SweepVerdict::KeepAlive;
        proven = true;
        break;
      }
      for (GcHeader *h : it->second) {
        if (h->marked.load(std::memory_order_relaxed)) {
          // A marked holder reaches the island: the mark walk missed that
          // field (the mark-gap family). Proven alive.
          verdict = SweepVerdict::KeepAlive;
          proven = true;
          break;
        }
        if (compVisited.insert(h).second) {
          frontier.push_back(h);
          auto vi = victimIndex.find(h);
          if (vi != victimIndex.end()) {
            compVictimIdx.push_back(vi->second);
          }
        }
      }
    }
    for (size_t idx : compVictimIdx) {
      out[idx] = verdict;
      resolved.insert(victims[idx]);
    }
  }
}

size_t VM::GetFreeVarCount(ssize_t codeIndex) const {
  if (codeIndex < 0 || static_cast<size_t>(codeIndex) >= codes_.size()) {
    return 0;
  }
  return codes_[static_cast<size_t>(codeIndex)].freeVarNames.size();
}

// Load the constants by index from const pool.

}  // namespace vm
}  // namespace lang
