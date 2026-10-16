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

#include <vector>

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

size_t VM::GetFreeVarCount(ssize_t codeIndex) const {
  if (codeIndex < 0 || static_cast<size_t>(codeIndex) >= codes_.size()) {
    return 0;
  }
  return codes_[static_cast<size_t>(codeIndex)].freeVarNames.size();
}

// Load the constants by index from const pool.

}  // namespace vm
}  // namespace lang
