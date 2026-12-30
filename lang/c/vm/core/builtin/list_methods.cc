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

// Builtin list methods (VM::HandleListMethod, the shared sort/min/max
// ordering and the accumulator root guard), extracted verbatim from
// vm.cc.

#include "vm/vm.h"

#include "common/spell.h"
#include "vm/core/builtin/method_names.h"
#include "vm/core/builtin/slot_order.h"
#include "common/logger.h"
#include "builtin_internal.h"

#include <algorithm>

namespace lang {
namespace vm {

// Handle list method dispatch
// Shared cross-type ordering for list sort()/sorted()/min()/max() lives in
// slot_order.h (int < float < string < bool by type rank, then same-type
// value comparison) so every consumer agrees rank-for-rank.

// Temp-root RAII for a Slot that lives in a C++ local across nested
// CallFunctionAndReturn invocations (each invocation can trigger a
// collection - inline on an allocating thread or at the safepoint barrier,
// where the collector runs on another thread): without the root, the
// previous callback's result is reachable only from this stack slot and
// gets swept mid-reduction. Re-rooting on every assignment keeps exactly
// one registry entry live; the destructor covers the exception paths
// (same contract as the sorted() key-root release).

Slot VM::HandleListMethod(Object *arr, const std::string &method, const SlotArgsView &args) {
  GcGuard _g;
  ContainerGuard containerGuard(*this);
  auto &data = *arr->listData;
  ssize_t listLen = static_cast<ssize_t>(data.Len());
  Slot result;

  if (method == "observeWrite") {
    if (args.size() != 1) {
      throw TypeError("observeWrite(fn) takes exactly one function (or void to clear)", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    AttachContainerObservers(arr, true, args[0]);
    result = Slot::MakeObject(arr);
    return result;
  }
  if (method == "observeRead") {
    if (args.size() != 1) {
      throw TypeError("observeRead(fn) takes exactly one function (or void to clear)", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    AttachContainerObservers(arr, false, args[0]);
    result = Slot::MakeObject(arr);
    return result;
  }
  if (method == "append" || method == "push") {
    if (args.empty()) {
      throw TypeError("list.append() requires an argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    // ins-check (AL_GC_STATS token, no-op unless set): the appended value
    // becomes a child of this list; storing a value that already reaches the
    // list closes a cycle.
    CycleInsertionCheck(reinterpret_cast<GcHeader *>(arr), args[0]);
    if (data.intMode) {
      if (args[0].IsInt()) {
        data.intElements.push_back(args[0].GetInt());
      } else {
        data.FlushIntElements();
        data.elements.emplace_back(args[0]);
      }
    } else {
      data.elements.emplace_back(args[0]);
    }
    result = Slot::MakeObject(arr);
    NotifyContainerWrite(arr, "append", Slot::Int(data.Len() - 1), args[0], Slot::Void());
    return result;
  } else if (method == "pop") {
    if (listLen == 0) {
      throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }
    // The removal write names the index the element occupied and carries the
    // removed element as its value.
    ssize_t popIndex = listLen - 1;
    if (data.intMode) {
      if (args.empty()) {
        result = Slot::Int(data.intElements.back());
        data.intElements.pop_back();
      } else if (args[0].Type() == SlotInt) {
        ssize_t index = args[0].GetInt();
        if (index < 0) {
          index += listLen;
        }
        if (index < 0 || index >= listLen) {
          throw IndexError("list.pop() index out of bounds: " + std::to_string(index), GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        popIndex = index;
        result = Slot::Int(data.intElements[static_cast<size_t>(index)]);
        data.intElements.erase(data.intElements.begin() + static_cast<ptrdiff_t>(index));
      } else {
        throw TypeError("list.pop() requires integer index argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
    } else {
      if (args.empty()) {
        result = std::move(data.elements.back());
        data.elements.pop_back();
      } else if (args[0].Type() == SlotInt) {
        ssize_t index = args[0].GetInt();
        if (index < 0) {
          index += listLen;
        }
        if (index < 0 || index >= listLen) {
          throw IndexError("list.pop() index out of bounds: " + std::to_string(index), GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        popIndex = index;
        result = std::move(data.elements[static_cast<size_t>(index)]);
        data.elements.erase(data.elements.begin() + static_cast<ptrdiff_t>(index));
      } else {
        throw TypeError("list.pop() requires integer index argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
    }
    NotifyContainerWrite(arr, "pop", Slot::Int(popIndex), result, Slot::Void(), true);
    return result;
  }
  // For all remaining methods, flush intElements and operate on elements.
  data.FlushIntElements();
  auto &elements = data.elements;
  if (method == "insert") {
    if (args.size() < 2 || args[0].Type() != SlotInt) {
      throw TypeError("list.insert() requires index and element arguments", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t index = args[0].GetInt();
    if (index < 0) {
      index += listLen;
    }
    if (index < 0) {
      index = 0;
    }
    if (index > listLen) {
      index = listLen;
    }
    // ins-check: same contract as append (the element becomes a child).
    CycleInsertionCheck(reinterpret_cast<GcHeader *>(arr), args[1]);
    elements.insert(elements.begin() + static_cast<ptrdiff_t>(index), args[1]);
    result = Slot::MakeObject(arr);
    NotifyContainerWrite(arr, "insert", args.size() >= 1 ? args[0] : Slot::Void(),
                         args.size() >= 2 ? args[1] : Slot::Void(), Slot::Void());
  } else if (method == "remove") {
    if (args.empty()) {
      throw TypeError("list.remove() requires an argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    bool found = false;
    Slot removed;
    for (size_t i = 0; i < elements.size(); ++i) {
      if (elements[i].Type() == args[0].Type()) {
        bool match = false;
        switch (elements[i].Type()) {
          case SlotInt:
            match = elements[i].GetInt() == args[0].GetInt();
            break;
          case SlotFloat:
            match = elements[i].GetFloat() == args[0].GetFloat();
            break;
          case SlotBool:
            match = elements[i].GetBool() == args[0].GetBool();
            break;
          case SlotString:
            match = (elements[i].GetString()->c_str() == args[0].GetString()->c_str() ||
                     (elements[i].GetString()->c_str() && args[0].GetString()->c_str() &&
                      elements[i].GetString()->data == args[0].GetString()->data));
            break;
          case SlotObject:
            match = ValuesEqual(elements[i], args[0]);
            break;
          default:
            break;
        }
        if (match) {
          removed = elements[i];
          elements.erase(elements.begin() + static_cast<ptrdiff_t>(i));
          found = true;
          break;
        }
      }
    }
    if (!found) {
      throw ValueError("list.remove() element not found", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    result = Slot::MakeObject(arr);
    // The removal write carries the removed element as its value.
    NotifyContainerWrite(arr, "remove", args[0], removed, Slot::Void(), true);
  } else if (method == "contains") {
    if (args.empty()) {
      throw TypeError("list.contains() requires an argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    bool found = false;
    for (size_t scanIdx = 0; scanIdx < elements.size(); ++scanIdx) {
      const Slot &elem = elements[scanIdx];
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(scanIdx)));
      if (elem.Type() == args[0].Type()) {
        switch (elem.Type()) {
          case SlotInt:
            found = elem.GetInt() == args[0].GetInt();
            break;
          case SlotFloat:
            found = elem.GetFloat() == args[0].GetFloat();
            break;
          case SlotBool:
            found = elem.GetBool() == args[0].GetBool();
            break;
          case SlotString:
            found = (elem.GetString()->c_str() == args[0].GetString()->c_str() ||
                     (elem.GetString()->c_str() && args[0].GetString()->c_str() &&
                      elem.GetString()->data == args[0].GetString()->data));
            break;
          case SlotObject:
            found = ValuesEqual(elem, args[0]);
            break;
          default:
            break;
        }
        if (found) {
          break;
        }
      }
    }
    result = Slot::Bool(found);
    result = Slot::Bool(found);
  } else if (method == "index") {
    if (args.empty()) {
      throw TypeError("list.index() requires an argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t foundIndex = -1;
    for (size_t i = 0; i < elements.size(); ++i) {
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(i)));
      if (elements[i].Type() == args[0].Type()) {
        bool match = false;
        switch (elements[i].Type()) {
          case SlotInt:
            match = elements[i].GetInt() == args[0].GetInt();
            break;
          case SlotFloat:
            match = elements[i].GetFloat() == args[0].GetFloat();
            break;
          case SlotBool:
            match = elements[i].GetBool() == args[0].GetBool();
            break;
          case SlotString:
            match = (elements[i].GetString()->c_str() == args[0].GetString()->c_str() ||
                     (elements[i].GetString()->c_str() && args[0].GetString()->c_str() &&
                      elements[i].GetString()->data == args[0].GetString()->data));
            break;
          case SlotObject:
            match = ValuesEqual(elements[i], args[0]);
            break;
          default:
            break;
        }
        if (match) {
          foundIndex = static_cast<ssize_t>(i);
          break;
        }
      }
    }
    result = Slot::Int(foundIndex);
    result = Slot::Int(foundIndex);
  } else if (method == "count") {
    if (args.empty()) {
      throw TypeError("list.count() requires an argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t cnt = 0;
    for (size_t scanIdx = 0; scanIdx < elements.size(); ++scanIdx) {
      const Slot &elem = elements[scanIdx];
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(scanIdx)));
      if (elem.Type() == args[0].Type()) {
        bool match = false;
        switch (elem.Type()) {
          case SlotInt:
            match = elem.GetInt() == args[0].GetInt();
            break;
          case SlotFloat:
            match = elem.GetFloat() == args[0].GetFloat();
            break;
          case SlotBool:
            match = elem.GetBool() == args[0].GetBool();
            break;
          case SlotString:
            match = (elem.GetString()->c_str() == args[0].GetString()->c_str() ||
                     (elem.GetString()->c_str() && args[0].GetString()->c_str() &&
                      elem.GetString()->data == args[0].GetString()->data));
            break;
          case SlotObject:
            match = ValuesEqual(elem, args[0]);
            break;
          default:
            break;
        }
        if (match) {
          ++cnt;
        }
      }
    }
    result = Slot::Int(cnt);
    result = Slot::Int(cnt);
  } else if (method == "sort") {
    if (!args.empty()) {
      throw TypeError("list.sort() takes no arguments; the sort order is fixed by the builtin ranking",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    std::stable_sort(elements.begin(), elements.end(), SlotSortLess);
    result = Slot::MakeObject(arr);
    NotifyContainerWrite(arr, "sort", Slot::Void(), Slot::Void(), Slot::Void());
  } else if (method == "reverse") {
    std::reverse(elements.begin(), elements.end());
    result = Slot::MakeObject(arr);
    NotifyContainerWrite(arr, "reverse", Slot::Void(), Slot::Void(), Slot::Void());
  } else if (method == "clear") {
    // clear hands every element out at once: the observers a child inherited
    // from this container detach with the hand-out, exactly like pop and
    // remove.
    for (auto &elem : elements) {
      if (elem.Type() == SlotObject) {
        DetachObserversFromChild(arr, static_cast<Object *>(elem.GetPtr()));
      }
    }
    elements.clear();
    result = Slot::MakeObject(arr);
    NotifyContainerWrite(arr, "clear", Slot::Void(), Slot::Void(), Slot::Void());
  } else if (method == "first") {
    if (elements.empty()) {
      throw IndexError("list.first() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }
    result = elements.front();
    NotifyContainerElementRead(arr, Slot::Int(0), result);
  } else if (method == "last") {
    if (elements.empty()) {
      throw IndexError("list.last() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }
    result = elements.back();
    NotifyContainerElementRead(arr, Slot::Int(static_cast<ssize_t>(elements.size()) - 1), result);
  } else if (method == "empty") {
    result = Slot::Bool(elements.empty());
    NotifyContainerLen(arr);
  } else if (method == "min") {
    if (!args.empty()) {
      throw TypeError("list.min() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    if (elements.empty()) {
      throw ValueError("list.min() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }
    // Same ranking as sort(): min/max agree with the sort order. The scan
    // reads every element, so each one fires a read event.
    for (size_t scanIdx = 0; scanIdx < elements.size(); ++scanIdx) {
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(scanIdx)));
    }
    auto it = std::min_element(elements.begin(), elements.end(), SlotSortLess);
    result = *it;
  } else if (method == "max") {
    if (!args.empty()) {
      throw TypeError("list.max() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    if (elements.empty()) {
      throw ValueError("list.max() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }
    for (size_t scanIdx = 0; scanIdx < elements.size(); ++scanIdx) {
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(scanIdx)));
    }
    auto it = std::max_element(elements.begin(), elements.end(), SlotSortLess);
    result = *it;
  } else if (method == "sum") {
    // Exact int64 accumulation (mirrors the global sum() intrinsic): ints
    // are summed without precision loss - a double accumulator silently
    // loses precision past 2^53 and its final double->int cast was UB past
    // 2^63. Floats switch to a double accumulator; the ints accumulated so
    // far are converted once at the end.
    bool hasFloat = false;
    int64_t intSum = 0;
    double floatSum = 0.0;
    for (size_t sumIdx = 0; sumIdx < elements.size(); ++sumIdx) {
      const Slot &elem = elements[sumIdx];
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(sumIdx)));
      if (elem.Type() == SlotInt) {
        intSum = AddWrap64(intSum, elem.GetInt());
      } else if (elem.Type() == SlotFloat) {
        hasFloat = true;
        floatSum += elem.GetFloat();
      } else {
        throw TypeError("list.sum() elements must be numbers", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
    }
    if (hasFloat) {
      result = Slot::Float(floatSum + static_cast<double>(intSum));
    } else {
      result = Slot::Int(intSum);
    }
  } else if (method == "join") {
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("list.join() requires a string separator argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const GcStrData &sepData = args[0].GetString()->data;
    const std::string sep(sepData.data(), sepData.size());
    std::string joined;
    for (size_t i = 0; i < elements.size(); ++i) {
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(i)));
      if (i > 0) {
        joined += sep;
      }
      AppendSlotStr(elements[i], joined);
    }
    result = Slot::String(stringPool_.StoreUnique(std::move(joined)));
  } else if (method == "slice") {
    // arr.slice(start[, end[, step]]) - functional alternative to arr[start:end:step]
    ssize_t step = 1;
    if (args.size() >= 3) {
      if (args[2].Type() != SlotInt) {
        throw TypeError("slice step must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      step = args[2].GetInt();
    }
    if (step == 0) {
      throw ValueError("slice step cannot be zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }

    ssize_t start;
    if (args.size() >= 1) {
      if (args[0].Type() != SlotInt) {
        throw TypeError("slice start must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      start = args[0].GetInt();
      if (start < 0) {
        start += listLen;
      }
    } else {
      start = step > 0 ? 0 : listLen - 1;
    }
    if (step > 0) {
      if (start < 0) {
        start = 0;
      }
      if (start > listLen) {
        start = listLen;
      }
    } else {
      if (start < -1) {
        start = -1;
      }
      if (start >= listLen) {
        start = listLen - 1;
      }
    }

    ssize_t end;
    if (args.size() >= 2 && args[1].Type() == SlotInt) {
      end = args[1].GetInt();
      if (end < 0) {
        end += listLen;
      }
    } else if (args.size() >= 2 && args[1].Type() == SlotVoid) {
      // SlotVoid means explicitly omitted end
      end = step > 0 ? listLen : -1;
    } else if (args.size() >= 2) {
      throw TypeError("slice end must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    } else {
      // No end argument provided: default based on step direction
      end = step > 0 ? listLen : -1;
    }
    // Clamp for positive step
    if (step > 0) {
      if (end < 0) {
        end = 0;
      }
      if (end > listLen) {
        end = listLen;
      }
    } else {
      // Clamp for negative step
      if (end < -1) {
        end = -1;
      }
      if (end > listLen) {
        end = listLen;
      }
    }

    // Clamp |step| to the span width: an extreme step wraps i past the
    // range on the first increment (signed overflow) and then indexes far
    // outside the storage. Stepping by at most the span width yields the
    // same element sequence with no overflow.
    if (step > 0 && start < end && step > end - start) {
      step = end - start;
    } else if (step < 0 && start > end && step < end - start) {
      step = end - start;
    }

    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard17(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "list";
    newObj->classCodeIndex = 0;
    List *newData = GcNew<List>();
    newObj->SetListData(newData);
    newData->intMode = false;

    if (step > 0 && start < end) {
      for (ssize_t i = start; i < end; i += step) {
        NotifyContainerRead(arr, Slot::Int(i));
        newData->elements.emplace_back(elements[static_cast<size_t>(i)]);
      }
    } else if (step < 0 && start > end) {
      for (ssize_t i = start; i > end; i += step) {
        NotifyContainerRead(arr, Slot::Int(i));
        newData->elements.emplace_back(elements[static_cast<size_t>(i)]);
      }
    }

    Slot lenSlot;
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    newObj->attrs.Insert(LenNameId(), lenSlot);

    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
  } else if (method == "flatten") {
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard16(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "list";
    newObj->classCodeIndex = 0;
    List *newData = GcNew<List>();
    newObj->SetListData(newData);
    newData->intMode = false;

    for (size_t flatIdx = 0; flatIdx < elements.size(); ++flatIdx) {
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(flatIdx)));
      auto &elem = elements[flatIdx];
      if (elem.Type() == SlotObject) {
        Object *subObj = static_cast<Object *>(elem.GetPtr());
        if (subObj->listData != nullptr) {
          List *subList = subObj->listData;
          // The child list's elements are read directly here; firing the
          // child's read events mid-walk would let a child observer mutate
          // the parent list under the live index iteration, so nested
          // child reads stay unnotified (documented residual).
          if (subList->intMode) {
            for (auto &subVal : subList->intElements) {
              newData->elements.emplace_back(Slot::Int(subVal));
            }
          } else {
            for (auto &subElem : subList->elements) {
              newData->elements.emplace_back(subElem);
            }
          }
        } else {
          newData->elements.emplace_back(elem);
        }
      } else {
        newData->elements.emplace_back(elem);
      }
    }

    Slot lenSlot;
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    newObj->attrs.Insert(LenNameId(), lenSlot);

    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
  } else if (method == "unique") {
    // Deduplicate while preserving order under the interpreter's ==: the free
    // operator promotes int to double for mixed comparison, so 1 and 1.0 merge
    // (the first-seen spelling survives), while cross-tag comparisons (2 vs
    // "2") stay false and object elements keep identity equality. The hash
    // must be consistent with that equality: ints hash as their double value
    // (the promotion the equality uses), everything else keeps the identity
    // hash of its tagged bits. Note set.add keeps the type-distinct membership
    // semantics - unique deliberately follows == instead.
    struct UniqueElemHash {
      size_t operator()(const Slot &s) const {
        if (s.Type() == SlotFloat) {
          return std::hash<double>{}(s.GetFloat());
        }
        if (s.Type() == SlotInt) {
          return std::hash<double>{}(static_cast<double>(s.GetInt()));
        }
        return SlotHash{}(s);
      }
    };
    struct UniqueElemEqual {
      bool operator()(const Slot &a, const Slot &b) const { return a == b; }
    };
    FlatHashSet<Slot, UniqueElemHash, UniqueElemEqual, SlabAlloc> seen;
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard15(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "list";
    newObj->classCodeIndex = 0;
    List *newData = GcNew<List>();
    newObj->SetListData(newData);
    newData->intMode = false;

    // An element whose class declares __equals compares through it, and a
    // hash cannot stand in for a user-defined equality: such lists dedupe
    // by comparing each element with the ones kept so far.
    bool usesEquals = false;
    for (const auto &elem : elements) {
      if (elem.Type() == SlotObject && ObjectHasEquals(static_cast<Object *>(elem.GetPtr()))) {
        usesEquals = true;
        break;
      }
    }
    for (size_t uniqIdx = 0; uniqIdx < elements.size(); ++uniqIdx) {
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(uniqIdx)));
      auto &elem = elements[uniqIdx];
      if (!IsLegalContainerKey(elem)) {
        throw TypeError(
          "list.unique() element must be a hashable value type (int, float, bool, str, bytes) or a class "
          "instance, not a container, got: " +
            std::string(GetSlotTypeStr(elem)),
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      if (usesEquals) {
        bool duplicate = false;
        for (const auto &kept : newData->elements) {
          if (ValuesEqual(elem, kept)) {
            duplicate = true;
            break;
          }
        }
        if (!duplicate) {
          newData->elements.emplace_back(elem);
        }
      } else if (!seen.Contains(elem)) {
        seen.Insert(elem);
        newData->elements.emplace_back(elem);
      }
    }

    Slot lenSlot;
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    newObj->attrs.Insert(LenNameId(), lenSlot);

    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
  } else if (method == "map") {
    if (args.empty() || args[0].Type() != SlotFunction) {
      throw TypeError("list.map() requires a function argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    size_t funcCodeIndex = args[0].GetCallable()->codeIndex;
    Object *funcModule = static_cast<Object *>(args[0].GetCallable()->module);
    Upvalue **funcUpvalues = args[0].GetCallable()->upvalues;

    // Snapshot the source before the first callback invocation: the walk
    // covers exactly the elements captured here, so a callback that appends
    // / clears / pops the source cannot reallocate or shrink the storage
    // under the range-for (which would dereference freed or moved-from
    // slots). The snapshot is a rooted VM list, so GC tracing keeps every
    // copied element alive even when the callback drops the element's last
    // other reference (pop-and-drop).
    List *snapList = GcNew<List>();
    GcRef(reinterpret_cast<GcHeader *>(snapList));
    GcCollector::TempRootGuard snapListGuard(reinterpret_cast<GcHeader *>(snapList));
    snapList->intMode = false;
    snapList->elements = elements;

    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard14(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "list";
    newObj->classCodeIndex = 0;
    List *newData = GcNew<List>();
    newObj->SetListData(newData);
    newData->intMode = false;
    // newObj is rooted by the TempRootGuard above for the whole handler; do
    // NOT park it on the eval stack - the push can relocate the buffer the
    // caller's SlotArgsView points into, and a callback exception would skip
    // the paired PopBack and desync the stack.

    for (size_t mapIdx = 0; mapIdx < snapList->elements.size(); ++mapIdx) {
      auto &elem = snapList->elements[mapIdx];
      NotifyContainerElementRead(arr, Slot::Int(static_cast<ssize_t>(mapIdx)), elem);
      std::vector<Slot> callArgs = {elem};
      Slot mapped = CallFunctionAndReturn(funcCodeIndex, funcModule, funcUpvalues, callArgs, args[0]);
      newData->elements.emplace_back(std::move(mapped));
    }

    Slot lenSlot;
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    newObj->attrs.Insert(LenNameId(), lenSlot);

    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    GcUnref(reinterpret_cast<GcHeader *>(snapList));
  } else if (method == "filter") {
    if (args.empty() || args[0].Type() != SlotFunction) {
      throw TypeError("list.filter() requires a function argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    size_t funcCodeIndex = args[0].GetCallable()->codeIndex;
    Object *funcModule = static_cast<Object *>(args[0].GetCallable()->module);
    Upvalue **funcUpvalues = args[0].GetCallable()->upvalues;

    // Same callback-mutation snapshot as map: the predicate walks the
    // elements captured here, immune to callback-driven append / clear / pop.
    List *snapList = GcNew<List>();
    GcRef(reinterpret_cast<GcHeader *>(snapList));
    GcCollector::TempRootGuard snapListGuard(reinterpret_cast<GcHeader *>(snapList));
    snapList->intMode = false;
    snapList->elements = elements;

    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard13(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "list";
    newObj->classCodeIndex = 0;
    List *newData = GcNew<List>();
    newObj->SetListData(newData);
    newData->intMode = false;

    for (size_t filterIdx = 0; filterIdx < snapList->elements.size(); ++filterIdx) {
      auto &elem = snapList->elements[filterIdx];
      NotifyContainerElementRead(arr, Slot::Int(static_cast<ssize_t>(filterIdx)), elem);
      std::vector<Slot> callArgs = {elem};
      Slot filtered = CallFunctionAndReturn(funcCodeIndex, funcModule, funcUpvalues, callArgs, args[0]);
      // The predicate's result follows the condition truth table (the
      // rule of if/while and not): a container or a class instance is not
      // usable as a boolean and raises TypeError instead of counting as true.
      bool keep = false;
      if (!SlotConditionTruth(filtered, keep)) {
        throw TypeError("the filter predicate result is not usable as boolean: '" + ToString(filtered) + "'.",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      if (keep) {
        newData->elements.emplace_back(elem);
      }
    }

    Slot lenSlot;
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    lenSlot = Slot::Int(static_cast<ssize_t>(newData->elements.size()));
    newObj->attrs.Insert(LenNameId(), lenSlot);

    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    GcUnref(reinterpret_cast<GcHeader *>(snapList));
  } else if (method == "reduce") {
    if (args.empty() || args[0].Type() != SlotFunction) {
      throw TypeError("list.reduce() requires a function argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    size_t funcCodeIndex = args[0].GetCallable()->codeIndex;
    Object *funcModule = static_cast<Object *>(args[0].GetCallable()->module);
    Upvalue **funcUpvalues = args[0].GetCallable()->upvalues;

    if (elements.empty()) {
      // Return initial value if provided, or error
      if (args.size() >= 2) {
        result = args[1];
      } else {
        throw TypeError("list.reduce() on empty list with no initial value", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
    } else {
      // Same callback-mutation snapshot as map: the fold walks the elements
      // captured here, immune to callback-driven append / clear / pop.
      List *snapList = GcNew<List>();
      GcRef(reinterpret_cast<GcHeader *>(snapList));
      GcCollector::TempRootGuard snapListGuard(reinterpret_cast<GcHeader *>(snapList));
      snapList->intMode = false;
      snapList->elements = elements;

      Slot accumulator;
      // Root the accumulator across callback invocations: each call can
      // trigger a collection, and the intermediate result is otherwise
      // reachable only from this C++ local.
      AccRootGuard accRoot;
      if (args.size() >= 2) {
        accumulator = args[1];
        accRoot.Set(accumulator);
        for (size_t redIdx = 0; redIdx < snapList->elements.size(); ++redIdx) {
          auto &elem = snapList->elements[redIdx];
          NotifyContainerElementRead(arr, Slot::Int(static_cast<ssize_t>(redIdx)), elem);
          std::vector<Slot> callArgs = {accumulator, elem};
          accumulator = CallFunctionAndReturn(funcCodeIndex, funcModule, funcUpvalues, callArgs, args[0]);
          accRoot.Set(accumulator);
        }
      } else {
        NotifyContainerElementRead(arr, Slot::Int(0), snapList->elements[0]);
        accumulator = snapList->elements[0];
        accRoot.Set(accumulator);
        for (size_t i = 1; i < snapList->elements.size(); ++i) {
          NotifyContainerElementRead(arr, Slot::Int(static_cast<ssize_t>(i)), snapList->elements[i]);
          std::vector<Slot> callArgs = {accumulator, snapList->elements[i]};
          accumulator = CallFunctionAndReturn(funcCodeIndex, funcModule, funcUpvalues, callArgs, args[0]);
          accRoot.Set(accumulator);
        }
      }
      result = std::move(accumulator);
      GcUnref(reinterpret_cast<GcHeader *>(snapList));
    }
  } else if (method == "toString") {
    // The formatter reads every element; fire the read events for them.
    for (size_t tsIdx = 0; tsIdx < elements.size(); ++tsIdx) {
      NotifyContainerRead(arr, Slot::Int(static_cast<ssize_t>(tsIdx)));
    }
    std::string arrStr = ToString(Slot::MakeObject(arr));
    result = Slot::String(MakeDataString(std::move(arrStr)));
  } else if (method == "to_string") {
    throw AttributeError("'to_string' is incorrect, use 'toString'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  } else if (method == "len" || method == "length") {
    throw AttributeError("'" + method + "' is a property, not a method -- use '." + method + "' without parentheses",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  } else {
    throw AttributeError(al::AppendSuggestion("unknown list method '" + method + "'",
                                              al::SuggestName(method, al::CandidatesFrom(lang::vm::kListMethods))),
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  return result;
}

}  // namespace vm
}  // namespace lang
