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

// Builtin set methods (VM::HandleSetMethod), extracted verbatim from
// vm.cc.

#include "vm/vm.h"

#include "common/spell.h"
#include "vm/core/builtin/method_names.h"
#include "common/logger.h"
#include "builtin_internal.h"

namespace lang {
namespace vm {

Slot VM::HandleSetMethod(Object *setObj, const std::string &method, const SlotArgsView &args) {
  GcGuard _g;
  ContainerGuard containerGuard(*this);
  auto &members = setObj->setData->members;
  Slot result;

  // === In-place mutations (return self) ===

  if (method == "observeWrite") {
    if (args.size() != 1) {
      throw TypeError("observeWrite(fn) takes exactly one function (or void to clear)", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    AttachContainerObservers(setObj, true, args[0]);
    result = Slot::MakeObject(setObj);
    return result;
  }
  if (method == "observeRead") {
    if (args.size() != 1) {
      throw TypeError("observeRead(fn) takes exactly one function (or void to clear)", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    AttachContainerObservers(setObj, false, args[0]);
    result = Slot::MakeObject(setObj);
    return result;
  }
  if (method == "add") {
    if (args.empty()) {
      throw TypeError("set.add() requires an element argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    if (!IsLegalContainerKey(args[0])) {
      throw TypeError(
        "set element must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
        "container, got: " +
          std::string(GetSlotTypeStr(args[0])),
        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    // ins-check (AL_GC_STATS token, no-op unless set): the member becomes a
    // child of this set.
    CycleInsertionCheck(reinterpret_cast<GcHeader *>(setObj), args[0]);
    // A set holds each element once: an add of an element that is already a
    // member changes nothing and raises no event.
    bool inserted = members.Insert(args[0]);
    if (inserted) {
      NotifyContainerWrite(setObj, "add", args[0], args[0], Slot::Void());
    }
    result = Slot::MakeObject(setObj);
  } else if (method == "remove") {
    if (args.empty()) {
      throw TypeError("set.remove() requires an element argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    bool existed = members.Contains(args[0]);
    members.Erase(args[0]);
    if (existed) {
      // A removal write carries the removed element as its value.
      NotifyContainerWrite(setObj, "remove", args[0], args[0], Slot::Void(), true);
    }
    result = Slot::MakeObject(setObj);
  } else if (method == "pop") {
    if (members.Empty()) {
      throw IndexError("set.pop() on empty set", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }
    Slot popped;
    for (const Slot &m : members) {
      popped = m;
      break;
    }
    result = popped;
    members.Erase(popped);
    // A removal write carries the removed element as its value.
    NotifyContainerWrite(setObj, "pop", popped, popped, Slot::Void(), true);
  } else if (method == "clear") {
    members.Clear();
    NotifyContainerWrite(setObj, "clear", Slot::Void(), Slot::Void(), Slot::Void());
    result = Slot::MakeObject(setObj);

    // === Query (return value) ===

  } else if (method == "contains" || method == "has") {
    if (args.empty()) {
      throw TypeError("set.contains() requires an element argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    result = Slot::Bool(members.Contains(args[0]));
    NotifyContainerRead(setObj, args[0]);
  } else if (method == "empty") {
    result = Slot::Bool(members.Empty());
    NotifyContainerLen(setObj);

    // === Copy/transform (return new set or list) ===

  } else if (method == "copy") {
    // The copy reads every member: each fires a read event.
    members.ForEach([&](const Slot &m) { NotifyContainerRead(setObj, m); });
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard8(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "set";
    newObj->classCodeIndex = 0;
    Set *newSet = GcNew<Set>();
    newObj->SetSetData(newSet);
    newSet->members = members;
    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
  } else if (method == "union") {
    if (args.empty() || args[0].Type() != SlotObject) {
      throw TypeError("set.union() requires a set argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Object *otherObj = static_cast<Object *>(args[0].GetPtr());
    if (otherObj->setData == nullptr) {
      throw TypeError("set.union() argument must be a set", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard7(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "set";
    newObj->classCodeIndex = 0;
    Set *newSet = GcNew<Set>();
    newObj->SetSetData(newSet);
    // The union reads both sides: this set's members are copied bulk, so
    // fire their read events before the copy; the argument's members are
    // read per element below.
    members.ForEach([&](const Slot &m) { NotifyContainerRead(setObj, m); });
    newSet->members = members;
    for (const Slot &m : otherObj->setData->members) {
      NotifyContainerRead(otherObj, m);
      newSet->members.Insert(m);
    }
    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
  } else if (method == "intersection") {
    if (args.empty() || args[0].Type() != SlotObject) {
      throw TypeError("set.intersection() requires a set argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Object *otherObj = static_cast<Object *>(args[0].GetPtr());
    if (otherObj->setData == nullptr) {
      throw TypeError("set.intersection() argument must be a set", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard6(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "set";
    newObj->classCodeIndex = 0;
    Set *newSet = GcNew<Set>();
    newObj->SetSetData(newSet);
    for (const Slot &m : members) {
      NotifyContainerRead(setObj, m);
      NotifyContainerRead(otherObj, m);
      if (otherObj->setData->members.Contains(m)) {
        newSet->members.Insert(m);
      }
    }
    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
  } else if (method == "difference") {
    if (args.empty() || args[0].Type() != SlotObject) {
      throw TypeError("set.difference() requires a set argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Object *otherObj = static_cast<Object *>(args[0].GetPtr());
    if (otherObj->setData == nullptr) {
      throw TypeError("set.difference() argument must be a set", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard5(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "set";
    newObj->classCodeIndex = 0;
    Set *newSet = GcNew<Set>();
    GcCollector::TempRootGuard newSetGuard(reinterpret_cast<GcHeader *>(newSet));
    newObj->SetSetData(newSet);
    for (const Slot &m : members) {
      NotifyContainerRead(setObj, m);
      NotifyContainerRead(otherObj, m);
      if (!otherObj->setData->members.Contains(m)) {
        newSet->members.Insert(m);
      }
    }
    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
  } else if (method == "toList") {
    Object *listObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(listObj));
    GcCollector::TempRootGuard listObjGuard(reinterpret_cast<GcHeader *>(listObj));
    listObj->className = "list";
    listObj->classCodeIndex = 0;
    List *listData = GcNew<List>();
    listObj->SetListData(listData);
    listData->intMode = false;
    listData->elements.reserve(members.Size());
    for (const Slot &m : members) {
      NotifyContainerRead(setObj, m);
      listData->elements.emplace_back(m);
    }
    result = Slot::MakeObject(listObj);
    GcUnref(reinterpret_cast<GcHeader *>(listObj));
  } else if (method == "to_list") {
    throw AttributeError("'to_list' is incorrect, use 'toList'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  } else if (method == "map") {
    if (args.empty() || args[0].Type() != SlotFunction) {
      throw TypeError("set.map() requires a function argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    size_t funcCodeIndex = args[0].GetCallable()->codeIndex;
    Object *funcModule = static_cast<Object *>(args[0].GetCallable()->module);
    Upvalue **funcUpvalues = args[0].GetCallable()->upvalues;

    // Snapshot the source before the first callback invocation: the walk
    // covers exactly the members captured here, so a callback that adds /
    // removes members cannot grow or reshuffle the bucket storage under the
    // member walk (a rehash swaps the dense bucket vector, which would
    // leave the range-for dereferencing freed slots).
    Set *snapSet = GcNew<Set>();
    GcRef(reinterpret_cast<GcHeader *>(snapSet));
    GcCollector::TempRootGuard snapSetGuard(reinterpret_cast<GcHeader *>(snapSet));
    members.ForEach([&](const Slot &m) { snapSet->members.Insert(m); });

    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard4(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "set";
    newObj->classCodeIndex = 0;
    Set *newSet = GcNew<Set>();
    newObj->SetSetData(newSet);

    for (const Slot &m : snapSet->members) {
      NotifyContainerRead(setObj, m);
      std::vector<Slot> callArgs = {m};
      Slot mapped = CallFunctionAndReturn(funcCodeIndex, funcModule, funcUpvalues, callArgs, args[0]);
      newSet->members.Insert(mapped);
    }

    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    GcUnref(reinterpret_cast<GcHeader *>(snapSet));
  } else if (method == "filter") {
    if (args.empty() || args[0].Type() != SlotFunction) {
      throw TypeError("set.filter() requires a function argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    size_t funcCodeIndex = args[0].GetCallable()->codeIndex;
    Object *funcModule = static_cast<Object *>(args[0].GetCallable()->module);
    Upvalue **funcUpvalues = args[0].GetCallable()->upvalues;

    // Same callback-mutation snapshot as map: the predicate walks the
    // members captured here, immune to callback-driven add / remove rehash.
    Set *snapSet = GcNew<Set>();
    GcRef(reinterpret_cast<GcHeader *>(snapSet));
    GcCollector::TempRootGuard snapSetGuard(reinterpret_cast<GcHeader *>(snapSet));
    members.ForEach([&](const Slot &m) { snapSet->members.Insert(m); });

    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard3(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "set";
    newObj->classCodeIndex = 0;
    Set *newSet = GcNew<Set>();
    newObj->SetSetData(newSet);

    for (const Slot &m : snapSet->members) {
      NotifyContainerRead(setObj, m);
      std::vector<Slot> callArgs = {m};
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
        newSet->members.Insert(m);
      }
    }

    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    GcUnref(reinterpret_cast<GcHeader *>(snapSet));
  } else if (method == "join") {
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("set.join() requires a string separator argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const GcStrData &sepData = args[0].GetString()->data;
    const std::string sep(sepData.data(), sepData.size());
    std::string joined;
    size_t i = 0;
    for (const Slot &m : members) {
      NotifyContainerRead(setObj, m);
      if (i > 0) {
        joined += sep;
      }
      joined += ToString(m);
      ++i;
    }
    result = Slot::String(stringPool_.StoreUnique(std::move(joined)));
  } else if (method == "toString") {
    // The formatter reads every member; fire the read events for them.
    NotifyContainerContentRead(setObj);
    std::string setStr = ToString(Slot::MakeObject(setObj));
    result = Slot::String(MakeDataString(std::move(setStr)));
  } else if (method == "to_string") {
    throw AttributeError("'to_string' is incorrect, use 'toString'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  } else {
    throw AttributeError(al::AppendSuggestion("unknown set method '" + method + "'",
                                              al::SuggestName(method, al::CandidatesFrom(lang::vm::kSetMethods))),
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  return result;
}

}  // namespace vm
}  // namespace lang
