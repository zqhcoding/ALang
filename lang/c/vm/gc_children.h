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

#ifndef __VM_GC_CHILDREN_H__
#define __VM_GC_CHILDREN_H__

// gc_children.h - the SHARED per-type child traversal of GC-heap objects.
//
// Every collector mode walks object graphs through this one enumeration:
//   - the forensic full mark-sweep (gc_full.cc MarkProcessOne),
//   - the production trial-deletion cycle collector (gc_cycle.cc scan).
// A single source of truth is what keeps the two modes' edge coverage from
// drifting: a new GcType (or a new child field on an existing type) extends
// the traversal exactly once, and both collectors see the edge.
//
// Contract: visitSlot/visitHeader are invoked for every child edge of `obj`
// in the same order the mark drain has always used. Slots are passed by
// const ref (the visitor decides how to interpret callables - the mark drain
// queues CallableExt upvalue processing; the cycle scan treats a callable's
// upvalue slots as reachability-only, see below). Header children arrive as
// GcHeader* with a `refHeld` flag:
//   true  - the parent holds a real GcRef on the child (data structs,
//           iterator containers, generator frames, result pins): the cycle
//           scan counts the edge into the child's internal refcount.
//   false - reachability-only (weak module back-pointers, waiter lists, edges
//           whose reference is held by C++ upvalue/stack memory rather than
//           by the parent node): traversed so the scan SEES the subgraph, but
//           never counted - counting a non-ref edge would understate a
//           node's external refs and over-collect it. Under-counting is
//           always the safe direction (a missed edge keeps an island alive).
//
// Concurrency: identical to the mark drain's contract. A worker inside a
// NATIVE call (GcGuard-active) cannot park at the barrier and may be mutating
// containers through the module API (ApiListAppend/ApiDictPut rehash/realloc,
// all under VM::ContainerGuard). The container-walking cases take the same
// scoped ContainerGuard so in-flight native calls interleave between objects
// (lock ordering matches every mutation path: container lock first, then
// slab/malloc).
//
// Include order: this header needs the complete GC payload types (Object,
// List, Dict, Set, HeapFrame, ExceptionInfo, Iterator) and the VM type, so it
// must be included after vm/vm.h - never from gc.h.

#include <optional>

#include "vm/vm.h"

namespace lang {
namespace vm {

template <typename SlotFn, typename HeaderFn>
inline void ForEachGcChild(VM *vm, GcHeader *obj, SlotFn &&visitSlot, HeaderFn &&visitHeader) {
  // ContainerGuard is move-only, so the optional is built in place and
  // returned - NRVO or the implicit move on return hands it out; a ternary
  // producing `optional` vs nullopt (or a plain named return, which may
  // attempt the deleted copy) breaks MSVC C2280 / clang. Returning the local
  // directly also keeps gcc 15's pessimizing-move warning (-Werror) quiet.
  auto walkGuard = [vm]() {
    std::optional<VM::ContainerGuard> guard;
    if (vm != nullptr) {
      guard.emplace(*vm);
    }
    return guard;
  };
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      {
        auto guard = walkGuard();
        for (auto it = o->attrs.begin(); it != o->attrs.end(); ++it) {
          visitSlot(it.Value());
        }
        for (auto &v : o->flatAttrs) {
          visitSlot(v);
        }
      }
      if (o->listData != nullptr) {
        visitHeader(&o->listData->header, true);
      }
      if (o->dictData != nullptr) {
        visitHeader(&o->dictData->header, true);
      }
      if (o->setData != nullptr) {
        visitHeader(&o->setData->header, true);
      }
      break;
    }
    case GcType_List: {
      auto guard = walkGuard();
      auto *l = reinterpret_cast<List *>(obj);
      for (auto &e : l->elements) {
        visitSlot(e);
      }
      // Observer callbacks are GC children: the container keeps them alive
      // while it does.
      if (l->observers != nullptr) {
        visitSlot(l->observers->writeFn);
        visitSlot(l->observers->readFn);
      }
      break;
    }
    case GcType_Dict: {
      auto guard = walkGuard();
      auto *d = reinterpret_cast<Dict *>(obj);
      d->entries.ForEach([&visitSlot](const Slot &key, Slot &value) {
        visitSlot(key);
        visitSlot(value);
      });
      if (d->observers != nullptr) {
        visitSlot(d->observers->writeFn);
        visitSlot(d->observers->readFn);
      }
      break;
    }
    case GcType_Set: {
      auto guard = walkGuard();
      auto *s = reinterpret_cast<Set *>(obj);
      for (const Slot &m : s->members) {
        visitSlot(m);
      }
      if (s->observers != nullptr) {
        visitSlot(s->observers->writeFn);
        visitSlot(s->observers->readFn);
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
      visitSlot(hf->retainedClosure);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          visitSlot(s);
        }
        for (auto &s : f.vars) {
          visitSlot(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            visitSlot(s);
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            visitSlot(sv);
          }
        }
        // The frame's own closure identity (same surface as
        // ForEachFrameStackSlot): a suspended frame borrows the closure's
        // upvalue array, so the closure - and through it everything it
        // captured - stays reachable for as long as the frame lives. The
        // frame-local tracer slot is the same shape (a closure reachable
        // only from this frame).
        visitSlot(f.retainedCallable);
        visitSlot(f.traceLocalHook);
        if (f.captureCells != nullptr) {
          for (auto &entry : f.captureCells->cells) {
            Upvalue *uv = entry.second;
            if (uv != nullptr && uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
              visitSlot(uv->heapValue);
            }
          }
        }
        if (f.moduleObject != nullptr) {
          // Weak back-pointer: the namespace stays rooted by moduleCache_
          // (ReleaseChildSlot skips the unref for exactly this reason).
          visitHeader(reinterpret_cast<GcHeader *>(f.moduleObject), false);
        }
      }
      visitSlot(hf->result);
      visitSlot(hf->thrownValue);
      visitSlot(hf->rawExceptionValue);
      // Parked result observers are reachable only through this frame's
      // waiter list (MnParkForResult registers them in no scheduler queue
      // and no park registry); without this edge the sweep frees them
      // mid-wait regardless of refcount.
      for (auto *waiter : hf->resultWaiters) {
        // Reachability-only (forensic mark needs the edge to keep mid-wait
        // observers visible; the refcount edge runs the other way through
        // resultPinFor). Not counted until a holder audit proves a pin.
        visitHeader(reinterpret_cast<GcHeader *>(waiter), false);
      }
      // The observing side of the same pair: a parked observer pins its
      // target through resultPinFor (MnWaitForResult's GcRef). The pin is a
      // refcount edge the sweep ignores - after the target leaves every
      // queue (FinishCoro pop) the pin can be the only reachability left,
      // so the walk must traverse it or the sweep frees a frame whose
      // result is still pending observation.
      if (hf->resultPinFor != nullptr) {
        // MnWaitForResult's GcRef: a real pin held by the observer frame.
        visitHeader(reinterpret_cast<GcHeader *>(hf->resultPinFor), true);
      }
      Upvalue *uv = hf->openUpvalues;
      while (uv != nullptr) {
        if (uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
          visitSlot(uv->heapValue);
        }
        uv = uv->next;
      }
      break;
    }
    case GcType_ExceptionInfo: {
      auto *ex = reinterpret_cast<ExceptionInfo *>(obj);
      visitSlot(ex->payload);
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      if (it->container != nullptr) {
        // CreateIterator pins the container for every kind (real ref).
        visitHeader(it->container, true);
      }
      if (it->ownerObj != nullptr) {
        // Same real ref: the owner object keeps the observers payload alive
        // for as long as the iterator can still fire read events.
        visitHeader(reinterpret_cast<GcHeader *>(it->ownerObj), true);
      }
      for (auto &s : it->slots) {
        visitSlot(s);
      }
      break;
    }
    default: {
      break;
    }
  }
}

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_CHILDREN_H__
