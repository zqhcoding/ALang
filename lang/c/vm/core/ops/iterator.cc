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

// Iterator protocol: the factory, the advance engine and slot source
// resolution backing iter()/next()/for-in, extracted verbatim from
// vm.cc.

#include "vm/vm.h"
#include "common/logger.h"

#include <vector>

namespace lang {
namespace vm {

// Allocate a GC-managed Iterator over `container` (a List/Dict/Set/GcString/
// GcBytes/HeapFrame). The iterator OWNS its container for its lifetime: every
// kind takes a refcount hold here, released when the iterator's container is
// cleared (UnrefChildSlots / ClearChildSlots / Iterator::Reset). GC tracing
// alone cannot keep a List/Dict/Set source alive - the sweep frees unmarked
// objects regardless of refcount, so once the last real holder releases its
// pin the refcount path frees a list whose iterator is still mid-loop and the
// next advance unrefs freed memory. Interned containers are exempt: their
// lifetime is not refcount-managed and the release paths skip them the same
// way. The caller must immediately GcRef the returned iterator (matching the
// listObj pattern in the list()/set()/dict() intrinsics).
Iterator *CreateIterator(IteratorKind kind, GcHeader *container, Object *ownerObj) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::IteratorCreate);
  auto *it = GcNew<Iterator>();
  it->kind = kind;
  it->container = container;
  it->ownerObj = ownerObj;
  it->index = 0;
  // Snapshot the source's live entry count as the yield cap: loop-body
  // mutations that grow the source (append / put) must not extend the walk.
  switch (kind) {
    case IteratorList:
    case IteratorReversed: {
      List *lst = reinterpret_cast<List *>(container);
      if (lst != nullptr) {
        it->bound = static_cast<int64_t>(lst->Len());
      }
      break;
    }
    case IteratorDict: {
      Dict *dict = reinterpret_cast<Dict *>(container);
      if (dict != nullptr) {
        it->bound = static_cast<int64_t>(dict->entries.Size());
      }
      break;
    }
    case IteratorSet: {
      Set *set = reinterpret_cast<Set *>(container);
      if (set != nullptr) {
        it->bound = static_cast<int64_t>(set->members.Size());
      }
      break;
    }
    default:
      break;
  }
  if (container != nullptr && !IsInterned(container)) {
    GcRef(container);
  }
  if (ownerObj != nullptr) {
    GcRef(reinterpret_cast<GcHeader *>(ownerObj));
  }
  return it;
}

// Advance an iterator one step, storing the yielded value in valueSlot.
// Throws StopIteration when exhausted.
void VM::AdvanceIterator(Iterator *it, Slot &valueSlot, LangSlot *producedHandout) {
  bool hasValue = false;
  if (producedHandout != nullptr) {
    *producedHandout = LangSlot{};
  }
  // Container-backed kinds read the source's storage: a concurrent append
  // (vector realloc) would hand this advance a freed buffer (wild deref in
  // the faulting slice). The lock covers exactly one advance. Composite kinds
  // recurse into guarded advances below (the mutex is recursive); generator
  // and native kinds execute user code that may park - the lock must not be
  // held across a park.
  const bool guarded = it->kind == IteratorList || it->kind == IteratorDict || it->kind == IteratorSet ||
                       it->kind == IteratorReversed || it->kind == IteratorEnumerate || it->kind == IteratorZip ||
                       it->kind == IteratorMap || it->kind == IteratorFilter;
  ContainerGuard containerGuard(*this, guarded);
  switch (it->kind) {
    case IteratorList: {
      List *lst = reinterpret_cast<List *>(it->container);
      if (lst == nullptr) {
        break;
      }
      lst->FlushIntElements();
      size_t len = lst->Len();
      // `index < bound` freezes the visit count at the creation-time size:
      // body-driven appends grow `len` but cannot extend the loop; body
      // removals shrink `len` and end it early.
      if (it->index >= 0 && it->index < it->bound && static_cast<size_t>(it->index) < len) {
        // The element is copied before the read event: the observer callback
        // is user code, and the yielded value is the one that receives the
        // observers.
        Slot elem = lst->elements[static_cast<size_t>(it->index)];
        if (it->ownerObj != nullptr && ContainerTracked(reinterpret_cast<GcHeader *>(it->ownerObj))) {
          NotifyContainerElementRead(it->ownerObj, Slot::Int(static_cast<ssize_t>(it->index)), elem);
        }
        valueSlot = std::move(elem);
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorReversed: {
      List *lst = reinterpret_cast<List *>(it->container);
      if (lst == nullptr) {
        break;
      }
      lst->FlushIntElements();
      size_t len = lst->Len();
      if (it->index >= 0 && it->index < it->bound && static_cast<size_t>(it->index) < len) {
        Slot elem = lst->elements[len - 1 - static_cast<size_t>(it->index)];
        if (it->ownerObj != nullptr && ContainerTracked(reinterpret_cast<GcHeader *>(it->ownerObj))) {
          NotifyContainerElementRead(it->ownerObj,
                                     Slot::Int(static_cast<ssize_t>(len - 1 - static_cast<size_t>(it->index))), elem);
        }
        valueSlot = std::move(elem);
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorDict: {
      Dict *dict = reinterpret_cast<Dict *>(it->container);
      if (dict == nullptr) {
        break;
      }
      // The cursor is a live-entry ordinal (OrdinalAt counts live entries
      // from the start), stable across tombstones and compaction rebuilds.
      // The bound is the live count at creation: body-driven inserts append
      // entries but cannot extend the walk; removals end it early.
      auto iter = dict->entries.OrdinalAt(static_cast<size_t>(it->index));
      if (it->index < it->bound && iter != dict->entries.end()) {
        if (it->ownerObj != nullptr && ContainerTracked(reinterpret_cast<GcHeader *>(it->ownerObj))) {
          NotifyContainerRead(it->ownerObj, iter.Key());
        }
        valueSlot = iter.Key();
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorSet: {
      Set *set = reinterpret_cast<Set *>(it->container);
      if (set == nullptr) {
        break;
      }
      auto iter = set->members.OrdinalAt(static_cast<size_t>(it->index));
      if (it->index < it->bound && iter != set->members.end()) {
        if (it->ownerObj != nullptr && ContainerTracked(reinterpret_cast<GcHeader *>(it->ownerObj))) {
          NotifyContainerRead(it->ownerObj, *iter);
        }
        valueSlot = *iter;
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorStr: {
      GcString *gs = reinterpret_cast<GcString *>(it->container);
      if (gs == nullptr) {
        break;
      }
      size_t cpCount = gs->CodepointCount();
      if (it->index >= 0 && static_cast<size_t>(it->index) < cpCount) {
        // Sequential anchor (same mechanism as the subscript path): the
        // iterator advances one codepoint per step, so resuming from the
        // last position keeps iter()/for-in linear.
        const GcString::SubAnchor anchor = gs->subAnchor.load(std::memory_order_relaxed);
        size_t bytePos;
        if (anchor.idx > 0 && anchor.idx <= static_cast<size_t>(it->index) && anchor.off <= gs->data.size()) {
          bytePos = CodepointToByteIndex(std::string_view(gs->data.data() + anchor.off, gs->data.size() - anchor.off),
                                         static_cast<size_t>(it->index) - anchor.idx) +
                    anchor.off;
        } else {
          bytePos = CodepointToByteIndex(gs->data, static_cast<size_t>(it->index));
        }
        gs->subAnchor.store(GcString::SubAnchor{static_cast<size_t>(it->index), bytePos}, std::memory_order_relaxed);
        size_t clen = ValidSeqLenAt(gs->data, bytePos);
        if (clen == 0) {
          clen = 1;
        }
        if (bytePos + clen > gs->data.size()) {
          clen = gs->data.size() - bytePos;
        }
        valueSlot = Slot::String(stringPool_.StoreUnique(gs->data.substr(bytePos, clen)));
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorBytes: {
      GcBytes *gb = reinterpret_cast<GcBytes *>(it->container);
      if (gb == nullptr) {
        break;
      }
      size_t byteLen = gb->ByteLen();
      if (it->index >= 0 && static_cast<size_t>(it->index) < byteLen) {
        uint8_t byteVal = static_cast<uint8_t>(static_cast<unsigned char>(gb->data[static_cast<size_t>(it->index)]));
        valueSlot = Slot::Int(static_cast<int64_t>(byteVal));
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorGenerator: {
      // container = the generator HeapFrame (GcRef'd at creation). Step it
      // until the next `yield expr` (the yielded value) or completion
      // (StopIteration, matching the iterator protocol's exhaustion signal).
      auto *hf = reinterpret_cast<HeapFrame *>(it->container);
      if (hf == nullptr) {
        throw StopIteration("generator exhausted", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                            GetCurrentColLen());
      }
      valueSlot = DriveGeneratorStep(hf);
      ++it->index;
      hasValue = true;
      break;
    }
    case IteratorNative: {
      // Callback-driven generator (module_api NewIterator). The next
      // callback fills a LangSlot; convert it to a VM slot. Returning false
      // means exhausted.
      if (it->nativeNext != nullptr) {
        LangSlot out;
        out.type = LANG_SLOT_VOID;
        bool produced = false;
        {
          // The callback runs outside every native call scope, so the
          // advance opens one: the containers and strings the callback
          // builds on the way to the produced value release when the
          // advance ends. Registered in the enclosing scope, nothing ever
          // released them and every walked entry kept its intermediate
          // lists alive.
          LangSlotScopeGuard advanceScope;
          try {
            produced = it->nativeNext(it->nativeCtx, &out);
          } catch (...) {
            CleanupIteratorAdvanceHandouts(nullptr);
            throw;
          }
          if (produced) {
            valueSlot = ConvertLangSlotToVmSlot(this, out);
          }
          CleanupIteratorAdvanceHandouts(produced ? &out : nullptr);
        }
        if (produced) {
          // The produced value carries a native handout pin (its creation
          // reference). Hand it to the caller: consuming HERE would drop the
          // object's last pin while the value is still a bare C++ local -
          // under a tight collection threshold the sweep then frees it
          // before the for-in site pushes it onto the operand stack (the
          // dangling-single-member island family). The caller consumes once
          // the value is safely rooted. Without any consume every yielded
          // object kept its pin and sweep-visibility entry forever (one
          // leaked tuple/match per yielded entry).
          if (producedHandout != nullptr) {
            *producedHandout = out;
          } else {
            ConsumeIteratorProducedRef(out);
          }
          ++it->index;
          hasValue = true;
        }
      }
      break;
    }
    case IteratorEnumerate: {
      // slots[0] = source iterator, slots[1] = start index.
      if (it->slots.size() >= 2) {
        Slot &src = it->slots[0];
        if (src.Type() == SlotIterator) {
          // Recursively advance the wrapped iterator.
          Slot inner;
          LangSlot innerHandout;
          AdvanceIterator(src.GetIterator(), inner, &innerHandout);
          // If the source is exhausted, StopIteration propagates naturally
          // (matching Python's enumerate).
          int64_t startIdx = it->slots[1].Type() == SlotInt ? it->slots[1].GetInt() : 0;
          // The pairObj below is a C++ local (not yet on the operand stack)
          // between GcNew<Object> and GcNew<List>; root it as a temporary root
          // the moment it exists so a sweep firing during the List allocation
          // cannot free it (sweep ignores refcount for non-strings).
          Object *pairObj = GcNew<Object>();
          GcRef(reinterpret_cast<GcHeader *>(pairObj));
          GcCollector::TempRootGuard pairGuard(reinterpret_cast<GcHeader *>(pairObj));
          pairObj->className = "list";
          pairObj->classCodeIndex = 0;
          List *pairData = GcNew<List>();
          pairObj->SetListData(pairData);
          pairData->intMode = false;
          pairData->elements.emplace_back(Slot::Int(startIdx + it->index));
          pairData->elements.emplace_back(std::move(inner));
          // The pair now holds the value: the wrapped advance's handout pin
          // can drop.
          ConsumeIteratorProducedRef(innerHandout);
          ++it->index;
          valueSlot = Slot::MakeObject(pairObj);
          GcUnref(reinterpret_cast<GcHeader *>(pairObj));
          hasValue = true;
        }
      }
      break;
    }
    case IteratorMap: {
      // slots[0] = callable, slots[1..N] = source iterators (one per map arg).
      if (it->slots.size() >= 2) {
        size_t srcCount = it->slots.size() - 1;
        std::vector<Slot> callArgs;
        callArgs.reserve(srcCount);
        std::vector<LangSlot> argHandouts;
        bool allValid = true;
        for (size_t i = 0; i < srcCount; ++i) {
          const Slot &src = it->slots[1 + i];
          if (src.Type() != SlotIterator) {
            allValid = false;
            break;
          }
          Slot inner;
          LangSlot innerHandout;
          AdvanceIterator(src.GetIterator(), inner, &innerHandout);
          callArgs.emplace_back(std::move(inner));
          argHandouts.push_back(innerHandout);
        }
        if (allValid) {
          // StopIteration propagates naturally from any exhausted source,
          // matching Python's map().
          valueSlot = CallSlotFunction(it->slots[0], callArgs);
          // The call is done: the borrowed arguments' handout pins drop.
          for (LangSlot &h : argHandouts) {
            ConsumeIteratorProducedRef(h);
          }
          ++it->index;
          hasValue = true;
        }
      }
      break;
    }
    case IteratorZip: {
      // slots[0..N-1] = source iterators. One combined advance yields a
      // list of the N current values; StopIteration from any exhausted
      // source propagates naturally (shortest-wins). Rooting follows the
      // IteratorEnumerate pair discipline: the tuple object is a C++ local
      // while the per-source List allocations can trigger collections, so
      // it is a temp root from the moment it exists.
      if (!it->slots.empty()) {
        const size_t srcCount = it->slots.size();
        Object *tupleObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(tupleObj));
        GcCollector::TempRootGuard tupleGuard(reinterpret_cast<GcHeader *>(tupleObj));
        tupleObj->className = "list";
        tupleObj->classCodeIndex = 0;
        List *tupleData = GcNew<List>();
        tupleObj->SetListData(tupleData);
        tupleData->intMode = false;
        tupleData->elements.reserve(srcCount);
        std::vector<LangSlot> handouts;
        handouts.reserve(srcCount);
        for (size_t i = 0; i < srcCount; ++i) {
          const Slot &src = it->slots[i];
          if (src.Type() != SlotIterator) {
            StopIteration ex("StopIteration", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                             GetCurrentColLen());
            throw ex;
          }
          Slot inner;
          LangSlot innerHandout;
          AdvanceIterator(src.GetIterator(), inner, &innerHandout);
          tupleData->elements.push_back(std::move(inner));
          handouts.push_back(innerHandout);
        }
        ++it->index;
        valueSlot = Slot::MakeObject(tupleObj);
        GcUnref(reinterpret_cast<GcHeader *>(tupleObj));
        // The tuple now owns copies of every value: the per-source handout
        // pins can drop (this iterator's own produced value is the plain
        // object slot above, no handout transfer needed).
        for (LangSlot &h : handouts) {
          ConsumeIteratorProducedRef(h);
        }
        hasValue = true;
      }
      break;
    }
    case IteratorFilter: {
      // slots[0] = predicate, slots[1] = source iterator. Repeatedly advance
      // the source, yielding elements for which the predicate is truthy.
      if (it->slots.size() >= 2) {
        const Slot &pred = it->slots[0];
        const Slot &src = it->slots[1];
        if (src.Type() == SlotIterator) {
          // Loop until the predicate accepts an element or the source is
          // exhausted (StopIteration propagates).
          while (true) {
            Slot inner;
            LangSlot innerHandout;
            AdvanceIterator(src.GetIterator(), inner, &innerHandout);
            std::vector<Slot> callArgs = {inner};
            Slot verdict = CallSlotFunction(pred, callArgs);
            if (IsTruthy(verdict)) {
              // The accepted element becomes this advance's produced value:
              // pass its handout to the caller (consumed once the value is
              // rooted there).
              if (producedHandout != nullptr) {
                *producedHandout = innerHandout;
              } else {
                ConsumeIteratorProducedRef(innerHandout);
              }
              valueSlot = std::move(inner);
              ++it->index;
              hasValue = true;
              break;
            }
            // Rejected: the element dies with this iteration.
            ConsumeIteratorProducedRef(innerHandout);
          }
        }
      }
      break;
    }
    default:
      break;
  }
  if (!hasValue) {
    StopIteration ex("StopIteration", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
    throw ex;
  }
}

// Call an intrinsic.
// Returns a GcRef'd source iterator over a List or an existing iterator.
// Both shapes are accepted by the lazy pipeline builtins (map/filter/sum).
// Returns nullptr for any other shape. The caller must GcUnref the result.
Iterator *SourceIteratorFromSlot(const Slot &slot) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::IteratorCreate);
  if (slot.Type() == SlotObject && slot.GetObject() != nullptr && slot.GetObject()->listData != nullptr) {
    List *src = slot.GetObject()->listData;
    src->FlushIntElements();
    Iterator *srcIt = CreateIterator(IteratorList, reinterpret_cast<GcHeader *>(src), slot.GetObject());
    GcRef(reinterpret_cast<GcHeader *>(srcIt));
    return srcIt;
  }
  if (slot.Type() == SlotIterator) {
    Iterator *it = slot.GetIterator();
    if (it != nullptr) {
      GcRef(reinterpret_cast<GcHeader *>(it));
    }
    return it;
  }
  return nullptr;
}

void VM::InstCallOps(ssize_t offset) {
  if (CurrentStack().Size() < 1) {
    throw RuntimeError("invalid ops call. stack size: " + std::to_string(CurrentStack().Size()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const auto argsSize = static_cast<size_t>(offset);
  const auto &opsNameSlot = *(CurrentStack().crbegin() + argsSize);

  std::vector<tensor::ALTensor *> inputs;
  if (argsSize > 0) {  // Has arguments.
    // Move all arguments from caller stack into tensor inputs.
    auto argStartIndex = CurrentStack().Size() - argsSize;
    for (size_t i = 0; i < argsSize; ++i) {
      const auto &arg = CurrentStack()[argStartIndex + i];
      LOG_D << "Add input " << ToString(arg);
      inputs.emplace_back((tensor::ALTensor *)arg.GetPtr());
    }

    // Erase all arguments.
    CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());
  }
  // Erase the op self.
  CurrentStack().PopBack();

  // Call an op.
  LOG_D << "Call ops." << ops::ToStr(opsNameSlot.GetOp());
#ifdef SKIP_RUN_TENSOR
  throw RuntimeError("tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on)",
                     GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
#else
  auto tensor = graphExecutor().AddTensor(opsNameSlot.GetOp(), inputs);
  Slot tensorSlot;
  tensorSlot = Slot::Tensor(tensor);
  CurrentStack().EmplaceBack(std::move(tensorSlot));
#endif
}

// Return the top slot to previous frame.
//   offset (0): explicit return set by user.
//   offset (not 0): the compiler append it for every function implicitly, if
//   no return set by user.

}  // namespace vm
}  // namespace lang
