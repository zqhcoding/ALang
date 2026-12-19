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

#ifndef __VM_GC_ROOT_WALK_H__
#define __VM_GC_ROOT_WALK_H__

// gc_root_walk.h - the SHARED enumeration of the VM's C++ root structures.
//
// Every consumer of the root set walks it through this one enumeration:
//   - the forensic full mark-sweep (GcMarkRoots -> MarkRootSink: mark+push),
//   - the production trial-deletion cycle collector's root-anchor census
//     (gc_cycle.cc -> pointer-set sink: direct root naming).
// A single source of truth keeps the two consumers' root coverage from
// drifting: a new C++ root structure (queue, registry, cache) extends the
// enumeration exactly once, and both the mark walk and the census see it.
// Same design contract as gc_children.h (the shared child traversal).
//
// Sink contract: Slot(s) fires for every root Slot value, Header(h) for every
// GcHeader* held directly by C++ root memory. The sink owns filtering: the
// mark sink traces everything it receives; the census sink skips interned
// strings and module namespaces (structural non-collectables the cycle scan
// also skips) and callable slots (C++ memory whose captured targets carry
// real refcount units the trial-deletion math already sees as external).
//
// Concurrency: identical to the old GcMarkRoots contract. Called from the
// collection body with every ALang-executing thread parked at the safepoint
// barrier and the scheduler lock RELEASED - this walk takes sched_->mu_ (the
// runnable-coroutine queues), poolExecMutex_ and the per-registry mutexes
// itself. Native threads never park: the registries they mutate (native-held
// handouts, call-result retainers) are snapshotted under their own mutexes.
//
// Include order: needs the complete VM type (frame/scheduler/registry
// members), so it must be included after vm/vm.h - never from gc.h.

#include <vector>

#include "vm/vm.h"

namespace lang {
namespace vm {

// The FULL mark-sweep's sink: mark + push onto the deferred mark worklist
// (TraceSlot/TraceObject; the drain runs after the enumeration).
//
// The closure root rule: a closure's captured values are roots only through
// REACHABLE closures. The walk therefore never emits captured values as
// standalone slots - reachability surfaces (Upvalue/Cell/Callable below)
// decide per hook what a hold means for them. Upvalue fires for every closed
// upvalue in the pool (accounting surfaces count the unit; the mark ignores
// it - an unreachable closure's captures are not roots). Cell fires for a
// capture cell owned by a walked (root) frame - root C++ memory holds the
// unit, so the mark traces the target. Callable fires for native-held
// closures (the LangFuncRef registry) - the mark queues the closure so the
// drain traces its captured values.
struct MarkRootSink {
  GcCollector &gc;
  void Slot(const Slot &s) { gc.TraceSlot(s); }
  void Header(GcHeader *h) { gc.TraceObject(h); }
  void Upvalue(struct Upvalue *uv) {}
  void Cell(struct Upvalue *uv) {
    if (uv != nullptr && uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
      gc.MarkPushSlot(uv->heapValue);
    }
  }
  void Callable(CallableExt *ext) { gc.TraceCallableExt(ext); }
};

// Walk one C++ frame stack's slots/vars (shared by the main executor, the
// saved main stack and the workers' registered executors). Stale frames at
// [depth, size) are walked too: PopFrame and exception unwind leave their
// slots in place, and every consumer of the root set must treat them as held
// until PushFrame's reuse clears them.
template <typename Sink>
void VM::ForEachFrameStackSlot(std::vector<Frame> &stack, Sink &sink) {
  for (size_t i = 0; i < stack.size(); ++i) {
    auto &f = stack[i];
    for (auto &v : f.vars) {
      sink.Slot(v);
    }
    for (auto &s : f.slots) {
      sink.Slot(s);
    }
    if (f.names) {
      for (auto &[_, s] : *f.names) {
        sink.Slot(s);
      }
    }
    if (f.savedVars != nullptr) {
      for (auto &sv : *f.savedVars) {
        sink.Slot(sv);
      }
    }
    // The frame's own closure identity: the callee frame anchors the running
    // closure (InstDoCall's move, the generator anchor, direct-call fallbacks).
    // The frame borrows the closure's upvalue array, so the closure must be
    // traced for as long as the frame lives - under the closure root rule this
    // frame slot is the reachable-closure source for everything the callee
    // captures. Traced as a plain slot: TraceSlot queues callables for the
    // drain, accounting sinks skip callable slots, match sinks gain coverage.
    sink.Slot(f.retainedCallable);
    // Capture cells the frame owns: cells captured from non-frame storage
    // (attrs maps) are C++ memory the frame retains beyond the closures that
    // reference them. Root-held cells are roots themselves - the mark traces
    // their targets, accounting sinks see the unit via the pool walk (cells
    // live in the all-upvalues list).
    if (f.captureCells != nullptr) {
      for (auto &entry : f.captureCells->cells) {
        sink.Cell(entry.second);
      }
    }
    sink.Slot(f.traceLocalHook);
    if (f.moduleObject != nullptr) {
      // Weak back-pointer: the namespace stays rooted by moduleCache_
      // (ReleaseChildSlot skips the unref for exactly this reason).
      sink.Header(reinterpret_cast<GcHeader *>(f.moduleObject));
    }
  }
}

// One registered/pool executor's live state (frames, saved main stack,
// thrown slots, the coroutine being sliced).
template <typename Sink>
void VM::ForEachExecStateSlot(VMExec *we, Sink &sink) {
  ForEachFrameStackSlot(we->frameStack_, sink);
  if (we->coroSavedStack_ != nullptr) {
    ForEachFrameStackSlot(*we->coroSavedStack_, sink);
  }
  sink.Slot(we->thrownValue_);
  // Fast-transport staging slot (VM::TrThrow -> longjmp landing): the staged
  // exception's value is a live GC reference between the throw and the
  // landing's handler search.
  sink.Slot(we->transportedException_.value());
  sink.Slot(we->coroExceptionValue_);
  if (we->currentCoro_ != nullptr) {
    sink.Header(reinterpret_cast<GcHeader *>(we->currentCoro_));
  }
}

template <typename Sink>
void VM::ForEachRootSlot(Sink &&sink) {
  // Temporary C++-local roots (objects created by the list/set/dict
  // intrinsics before they are pushed onto the operand stack). The registry
  // is shared across threads: the barrier collector must see registrations
  // made by OTHER parked executors/pool threads too (e.g. a sorted() key
  // comparator parked mid-callback on another executor - a thread_local
  // registry made those temporaries invisible here and the sweep freed them
  // under the parked owner).
  for (GcHeader *t : GcCollector::instance().SnapshotTempRoots()) {
    sink.Header(t);
  }

  // Deferred method-finalize entries (queued and the one draining now): the
  // queue's retained GcRef unit only stops the refcount path, so a
  // mark-sweep round triggered before the finalizer runs (or from inside its
  // body) would otherwise condemn the object and free it under the drain.
  for (GcHeader *h : GcCollector::instance().SnapshotPendingFinalizeRoots()) {
    sink.Header(h);
  }

  // All frames in E().frameStack_, not just [0, E().frameDepth_): stale
  // frames still hold references until PushFrame's reset releases them.
  ForEachFrameStackSlot(E().frameStack_, sink);

  // Saved main stack during coroutine execution (GC safety): same
  // stale-frame rationale.
  if (E().coroSavedStack_ != nullptr) {
    ForEachFrameStackSlot(*E().coroSavedStack_, sink);
  }

  if (sched_ != nullptr) {
    {
      // Parallel-runtime roots: scheduler-owned runnable coroutines. Workers
      // are parked at the safepoint barrier while this runs, so the queues
      // are stable.
      std::lock_guard<std::mutex> lock(sched_->mu_);
      for (auto *hf : sched_->globalQueue_) {
        sink.Header(reinterpret_cast<GcHeader *>(hf));
      }
      for (auto &dq : sched_->localQueues_) {
        for (auto *hf : dq) {
          sink.Header(reinterpret_cast<GcHeader *>(hf));
        }
      }
      for (auto *hf : sched_->inFlightDrives_) {
        sink.Header(reinterpret_cast<GcHeader *>(hf));
      }
    }
    // Every registered worker executor's live state (parked at the barrier:
    // frame stacks are stable), then the main thread's executor - never
    // registered in sched_->execs_, so a worker collector must trace it the
    // same way (main can sit at the barrier mid-nested-drive).
    for (auto *we : RegisteredExecs()) {
      ForEachExecStateSlot(we, sink);
    }
    ForEachExecStateSlot(&execDefault_, sink);
    // Pool-thread execs (chunk callbacks etc.): their frames hold live GC
    // references while a native call drives ALang code on a pool thread.
    std::lock_guard<std::mutex> poolLock(poolExecMutex_);
    for (auto *pe : poolExecs_) {
      ForEachExecStateSlot(pe, sink);
    }
  }

  // Module cache (module namespaces - the process-level import graph roots).
  for (auto &[_, s] : moduleCache_) {
    sink.Slot(s);
  }

  // Class-init var snapshots (Code::cachedClassInitVars): the snapshots own
  // strong refs to the attr-initializer values (lists/dicts/sets built by
  // the class init bytecode) and are held in C++ memory the graph walk does
  // not otherwise reach.
  for (auto &cd : codes_) {
    if (cd.cachedClassInitVars == nullptr) {
      continue;
    }
    const auto *snapVars = static_cast<const std::vector<Slot> *>(cd.cachedClassInitVars);
    for (const Slot &snapVar : *snapVars) {
      sink.Slot(snapVar);
    }
  }

  // Native module cache - namespace objects.
  for (auto &[_, entry] : nativeModuleCache_) {
    if (entry.namespaceObj != nullptr) {
      sink.Header(reinterpret_cast<GcHeader *>(entry.namespaceObj));
    }
  }

  // Closed upvalues: NOT roots by themselves (the closure root rule). The
  // accounting surfaces (rc audit ledger) count the unit each closed upvalue
  // holds - it exists in real refcounts until the reaper releases it - while
  // the reachability surfaces ignore the hook: an unreachable closure's
  // captured object must be condemn-able, and a reachable closure's captures
  // are traced through the closure itself (frame slots, native-held
  // registry, capture cells, the mark drain's closure recursion). Open
  // upvalues point to live frame vars already walked above.
  upvaluePool_.ForEachUpvalue([&sink](Upvalue *uv) {
    if (uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
      sink.Upvalue(uv);
    }
  });

  // Thrown/coroutine exception values of the calling executor.
  sink.Slot(E().thrownValue_);
  sink.Slot(E().coroExceptionValue_);

  // Coroutine queues. The pending-wake drain first: wake entries name frames
  // that are root-held only once they reach readyQueue_ - skipping the drain
  // hides them from this enumeration (the mark walk would free them; the
  // census would not name them).
  DrainPendingWakes();
  for (auto *hf : readyQueue_) {
    sink.Header(reinterpret_cast<GcHeader *>(hf));
  }
  // Coroutines submitted by pool execs that the coordinator has not merged
  // into readyQueue_ yet (single-worker RunFunctionToCompletion handoff).
  {
    std::lock_guard<std::mutex> lock(externalSubmitMutex_);
    for (auto *hf : externalSubmitCoros_) {
      sink.Header(reinterpret_cast<GcHeader *>(hf));
    }
  }
  for (auto *hf : CopyStdinBlockedCoros()) {
    sink.Header(reinterpret_cast<GcHeader *>(hf));
  }
  // Coroutines parked on cooperative stdout (full-buffer parks and
  // write-ownership waiters) are reachable only from these lists; the
  // snapshots are NON-destructive (a swap-out here would unpin every parked
  // writer for the rest of the collection and empty the drain registry).
  for (auto *hf : CopyStdoutBlockedCoros()) {
    sink.Header(reinterpret_cast<GcHeader *>(hf));
  }
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    for (auto *hf : stdoutLockWaiters_) {
      sink.Header(reinterpret_cast<GcHeader *>(hf));
    }
  }
  // Coroutines parked on a native wait (CoroBlock/CoroBlockWithCleanup) with
  // no other reference - e.g. a bare `co { s.serve() }` whose handle was
  // discarded - are kept alive by the parked-coroutine pins; a wakeup or the
  // teardown still touches their frames.
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    for (auto *hf : nativeParkedCoros_) {
      sink.Header(reinterpret_cast<GcHeader *>(hf));
    }
  }

  // Early native-wake handoff staging (earlyWakes_): entries pin their frame
  // (the staging can outlive the slice - see the member comment), so the
  // frame stays reachable and its pin unit is enumerable from here. Without
  // this pass a staged frame reads as an unaccounted rc unit (and the mark
  // walk could free a frame whose wake has not been replayed yet).
  {
    std::lock_guard<std::mutex> lock(earlyWakeMutex_);
    for (auto &entry : earlyWakes_) {
      if (entry.first != nullptr) {
        sink.Header(reinterpret_cast<GcHeader *>(entry.first));
      }
    }
  }

  // Trace hook (sys.setTrace) and debug callback.
  sink.Slot(traceHook_);
  sink.Slot(debugCallback_);

  // Exit handlers (registerExitHandler) and the main-module global-var
  // mirror used by RunExitHandlers: a collection firing while an exit
  // handler runs must not reclaim the registered functions or the mirrored
  // module values.
  for (auto &h : exitHandlers_) {
    sink.Slot(h.fn);
  }
  for (auto &v : moduleVarsMirror_) {
    sink.Slot(v);
  }

  // Sync-primitive and generator payloads reachable only from their owning
  // Object: channel buffers/waiters, mutex/WaitGroup/coScope waiters, and
  // the suspended HeapFrame of a generator object. Deliberately NOT taking
  // each payload's primitive mutex: allocations happen inside primitive
  // critical sections and re-acquiring them here self-deadlocks. Mutation
  // during the walk is excluded by the safepoint barrier.
  {
    std::lock_guard<std::mutex> lock(syncPayloadMutex_);
    for (auto *o : syncPayloadObjects_) {
      if (o == nullptr) {
        continue;
      }
      if (o->chanData != nullptr) {
        for (auto &v : o->chanData->buffer) {
          sink.Slot(v);
        }
        for (auto &oq : o->chanData->orphanQueue) {
          sink.Slot(oq.second);
        }
        for (auto &w : o->chanData->sendWaiters) {
          if (w.hf != nullptr) {
            sink.Header(reinterpret_cast<GcHeader *>(w.hf));
          }
          sink.Slot(w.value);
        }
        for (auto &w : o->chanData->recvWaiters) {
          if (w.hf != nullptr) {
            sink.Header(reinterpret_cast<GcHeader *>(w.hf));
          }
          sink.Slot(w.value);
        }
      }
      if (o->waitData != nullptr) {
        for (auto *hf : o->waitData->waiters) {
          if (hf != nullptr) {
            sink.Header(reinterpret_cast<GcHeader *>(hf));
          }
        }
      }
      if (o->mutexData != nullptr) {
        for (auto &w : o->mutexData->waiters) {
          if (w.hf != nullptr) {
            sink.Header(reinterpret_cast<GcHeader *>(w.hf));
          }
        }
      }
      if (o->scopeData != nullptr) {
        for (auto *hf : o->scopeData->children) {
          if (hf != nullptr) {
            sink.Header(reinterpret_cast<GcHeader *>(hf));
          }
        }
      }
      if (o->generatorHf != nullptr) {
        sink.Header(reinterpret_cast<GcHeader *>(o->generatorHf));
      }
    }
  }

  // Native Call (ApiCall) auto-retainer objects (thread_local in
  // module_api.cc) and native-held GC references (module api handouts). Native
  // threads register
  // and release without parking at the barrier, so both registries are
  // snapshotted under their own mutexes.
  std::vector<Object *> retainedResults;
  SnapshotCallResultRetainers(retainedResults);
  for (auto *obj : retainedResults) {
    sink.Header(reinterpret_cast<GcHeader *>(obj));
  }
  std::vector<GcHeader *> nativeHeld;
  SnapshotNativeHeldRefs(nativeHeld);
  for (GcHeader *h : nativeHeld) {
    sink.Header(h);
  }
  // Native-held closures (LangFuncRef handouts): the handout's retain lives
  // in C++ memory the walk cannot otherwise see, and the closure root rule
  // makes the closure itself the root that carries its captures. The mark
  // sink queues the closure for the drain (its captured values, and closures
  // reachable through them, get traced there); accounting and match sinks
  // consume the hook per their own semantics.
  std::vector<CallableExt *> nativeCallables;
  SnapshotNativeHeldCallables(nativeCallables);
  for (CallableExt *ext : nativeCallables) {
    sink.Callable(ext);
  }
}

// Root-unit ledger sink (the rc audit's expected_in accounting): every
// enumerated slot/header carries one refcount unit. Callable slots skip -
// the callable is C++ memory and its closed-upvalue targets are counted
// exactly once by the upvalue-pool walk inside ForEachRootSlot. Interned
// and module-namespace targets skip - both are excluded from the audit.
// Upvalue hook: every closed upvalue's heapValue carries one real unit
// until the reaper releases it, regardless of the owning closure's
// reachability - the audit compares against actual refcounts. Cell and
// Callable hooks skip: cells are pool upvalues (counted by the pool walk),
// callables are C++ memory.
struct LedgerUnitSink {
  std::unordered_map<GcHeader *, int64_t> &expected;
  void Bump(GcHeader *h) {
    if (h == nullptr || IsInterned(h) || (h->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
      return;
    }
    expected[h] += 1;
  }
  void Slot(const Slot &s) {
    const SlotType st = s.Type();
    if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
      return;
    }
    Bump(s.GcPtr());
  }
  void Header(GcHeader *h) { Bump(h); }
  void Upvalue(struct Upvalue *uv) {
    const struct Slot &hv = uv->heapValue;
    const SlotType st = hv.Type();
    if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
      return;
    }
    Bump(hv.GcPtr());
  }
  void Cell(struct Upvalue *uv) {}
  void Callable(CallableExt *ext) {}
};

// The coordinator exec's root surfaces, counted for the rc audit's ledger.
// ForEachRootSlot enumerates them twice (the direct E() walks precede the
// ForEachExecStateSlot(&execDefault_) pass, and the thrown-value slots ride
// both the direct walk and the exec-state walk); marking tolerates the
// duplication, unit counting does not. The audit runs this into a second
// map and subtracts it from the walk total so every unit counts once.
inline void VM::CountCoordinatorExecUnits(std::unordered_map<GcHeader *, int64_t> &expected) {
  LedgerUnitSink sink{expected};
  ForEachFrameStackSlot(E().frameStack_, sink);
  if (E().coroSavedStack_ != nullptr) {
    ForEachFrameStackSlot(*E().coroSavedStack_, sink);
  }
  sink.Slot(E().thrownValue_);
  sink.Slot(E().coroExceptionValue_);
}

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_ROOT_WALK_H__
