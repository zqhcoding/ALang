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

// Builtin dict methods (VM::HandleDictMethod and the shared legal-key
// check), extracted verbatim from vm.cc.

#include "vm/vm.h"

#include "common/spell.h"
#include "vm/core/builtin/method_names.h"
#include "common/logger.h"
#include "builtin_internal.h"

#include <algorithm>

namespace lang {
namespace vm {

// Dict keys / set members must be value types with stable hashing (spec
// 10.1 closed key list, extended to bytes and type objects whose hash is
// content-based). Container instances (list/dict/set) hash by object
// identity, so a mutated key strands its entry and a content-equal lookup
// misses (TypeError for unsupported key/element types). Tensor
// slots and everything else without a stable hash are rejected too.
bool IsLegalContainerKey(const Slot &s) {
  switch (s.Type()) {
    case SlotInt:
    case SlotFloat:
    case SlotBool:
    case SlotString:
    case SlotBytes:
    case SlotException:
      return true;
    case SlotObject: {
      if (s.GetPtr() == nullptr) {
        return false;
      }
      const Object *o = static_cast<const Object *>(s.GetPtr());
      return o->listData == nullptr && o->dictData == nullptr && o->setData == nullptr;
    }
    case SlotTypeType:
      return true;
    default:
      return false;
  }
}

Slot VM::HandleDictMethod(Object *dictObj, const std::string &method, const SlotArgsView &args) {
  GcGuard _g;
  ContainerGuard containerGuard(*this);
  auto &entries = dictObj->dictData->entries;
  Slot result;

  // === In-place mutations (return self for chaining) ===

  if (method == "observeWrite") {
    if (args.size() != 1) {
      throw TypeError("observeWrite(fn) takes exactly one function (or void to clear)", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    AttachContainerObservers(dictObj, true, args[0]);
    result = Slot::MakeObject(dictObj);
    return result;
  }
  if (method == "observeRead") {
    if (args.size() != 1) {
      throw TypeError("observeRead(fn) takes exactly one function (or void to clear)", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    AttachContainerObservers(dictObj, false, args[0]);
    result = Slot::MakeObject(dictObj);
    return result;
  }
  if (method == "put" || method == "insert") {
    if (args.size() < 2) {
      throw TypeError("dict.put() requires key and value arguments", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    if (!IsLegalContainerKey(args[0])) {
      throw TypeError(
        "dict key must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a container, "
        "got: " +
          std::string(GetSlotTypeStr(args[0])),
        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    // ins-check (AL_GC_STATS token, no-op unless set): both sides of the
    // entry are new references INTO this dict - a key back-referencing the
    // dict (the key-member shape) cycles exactly like a value one.
    CycleInsertionCheck(reinterpret_cast<GcHeader *>(dictObj), args[0]);
    CycleInsertionCheck(reinterpret_cast<GcHeader *>(dictObj), args[1]);
    Slot *oldEntry = ContainerTracked(reinterpret_cast<GcHeader *>(dictObj)) ? entries.Find(args[0]) : nullptr;
    Slot oldValue = oldEntry != nullptr ? *oldEntry : Slot::Void();
    entries[args[0]] = args[1];
    NotifyContainerWrite(dictObj, oldEntry != nullptr ? "set" : "add", args[0], args[1], oldValue);
    result = Slot::MakeObject(dictObj);
  } else if (method == "pop") {
    if (args.empty()) {
      throw TypeError("dict.pop() requires a key argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Slot *found = entries.Find(args[0]);
    if (found == nullptr) {
      if (args.size() >= 2) {
        result = args[1];
      } else {
        throw KeyError("dict.pop() key not found: " + ToString(args[0]), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
      }
    } else {
      result = std::move(*found);
      entries.Erase(args[0]);
      // A removal write carries the removed element as its value.
      NotifyContainerWrite(dictObj, "pop", args[0], result, Slot::Void(), true);
    }
  } else if (method == "remove") {
    if (args.empty()) {
      throw TypeError("dict.remove() requires a key argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Slot *found = entries.Find(args[0]);
    if (found != nullptr) {
      Slot removed = *found;
      entries.Erase(args[0]);
      // A removal write carries the removed element as its value.
      NotifyContainerWrite(dictObj, "remove", args[0], removed, Slot::Void(), true);
    }
    result = Slot::MakeObject(dictObj);
  } else if (method == "clear") {
    // clear hands every child out at once: the observers a child inherited
    // from this container detach with the hand-out, exactly like pop and
    // remove.
    entries.ForEach([&](const Slot &key, Slot &val) {
      if (val.Type() == SlotObject) {
        DetachObserversFromChild(dictObj, static_cast<Object *>(val.GetPtr()));
      }
    });
    entries.Clear();
    // The cleared keys are unknown in bulk; a single void-key event marks
    // the clear.
    NotifyContainerWrite(dictObj, "clear", Slot::Void(), Slot::Void(), Slot::Void());
    result = Slot::MakeObject(dictObj);
  } else if (method == "merge") {
    if (args.empty() || args[0].Type() != SlotObject) {
      throw TypeError("dict.merge() requires a dict argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Object *otherObj = static_cast<Object *>(args[0].GetPtr());
    if (otherObj->dictData == nullptr) {
      throw TypeError("dict.merge() argument must be a dict", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    otherObj->dictData->entries.ForEach([&](const Slot &key, Slot &val) {
      // The merge reads every entry of the source dict: the source fires
      // read events (the target fires the write events below).
      NotifyContainerRead(otherObj, key);
      Slot *oldEntry = ContainerTracked(reinterpret_cast<GcHeader *>(dictObj)) ? entries.Find(key) : nullptr;
      Slot oldValue = oldEntry != nullptr ? *oldEntry : Slot::Void();
      entries[key] = val;
      NotifyContainerWrite(dictObj, oldEntry != nullptr ? "set" : "add", key, val, oldValue);
    });
    result = Slot::MakeObject(dictObj);

    // === Query (return value) ===

  } else if (method == "contains" || method == "has") {
    if (args.empty()) {
      throw TypeError("dict.contains() requires a key argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    result = Slot::Bool(entries.Contains(args[0]));
    NotifyContainerRead(dictObj, args[0]);
  } else if (method == "get") {
    if (args.empty()) {
      throw TypeError("dict.get() requires a key argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Slot *found = entries.Find(args[0]);
    if (found != nullptr) {
      result = *found;
      NotifyContainerElementRead(dictObj, args[0], result);
    } else if (args.size() >= 2) {
      // The default value is not an element of the dict: it gets no observers.
      result = args[1];
      NotifyContainerRead(dictObj, args[0]);
    } else {
      result = Slot::Void();
      NotifyContainerRead(dictObj, args[0]);
    }
  } else if (method == "keys") {
    Object *listObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(listObj));
    GcCollector::TempRootGuard listObjGuard4(reinterpret_cast<GcHeader *>(listObj));
    listObj->className = "list";
    listObj->classCodeIndex = 0;
    List *listData = GcNew<List>();
    GcCollector::TempRootGuard listDataGuard3(reinterpret_cast<GcHeader *>(listData));
    listObj->SetListData(listData);
    listData->intMode = false;
    listData->elements.reserve(entries.Size());
    entries.ForEach([&](const Slot &key, Slot &val) {
      listData->elements.emplace_back(key);
      NotifyContainerRead(dictObj, key);
    });
    result = Slot::MakeObject(listObj);
    GcUnref(reinterpret_cast<GcHeader *>(listObj));
  } else if (method == "values") {
    Object *listObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(listObj));
    GcCollector::TempRootGuard listObjGuard3(reinterpret_cast<GcHeader *>(listObj));
    listObj->className = "list";
    listObj->classCodeIndex = 0;
    List *listData = GcNew<List>();
    GcCollector::TempRootGuard listDataGuard2(reinterpret_cast<GcHeader *>(listData));
    listObj->SetListData(listData);
    listData->intMode = false;
    listData->elements.reserve(entries.Size());
    entries.ForEach([&](const Slot &key, Slot &val) {
      listData->elements.emplace_back(val);
      NotifyContainerElementRead(dictObj, key, val);
    });
    result = Slot::MakeObject(listObj);
    GcUnref(reinterpret_cast<GcHeader *>(listObj));
  } else if (method == "items") {
    Object *listObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(listObj));
    GcCollector::TempRootGuard listObjGuard2(reinterpret_cast<GcHeader *>(listObj));
    listObj->className = "list";
    listObj->classCodeIndex = 0;
    List *listData = GcNew<List>();
    GcCollector::TempRootGuard listDataGuard(reinterpret_cast<GcHeader *>(listData));
    listObj->SetListData(listData);
    listData->intMode = false;
    listData->elements.reserve(entries.Size());
    entries.ForEach([&](const Slot &key, Slot &val) {
      Object *pairObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(pairObj));
      GcCollector::TempRootGuard pairObjGuard2(reinterpret_cast<GcHeader *>(pairObj));
      pairObj->className = "list";
      pairObj->classCodeIndex = 0;
      List *pairList = GcNew<List>();
      pairObj->SetListData(pairList);
      pairList->intMode = false;
      pairList->elements.emplace_back(key);
      pairList->elements.emplace_back(val);
      Slot pairSlot = Slot::MakeObject(pairObj);
      GcUnref(reinterpret_cast<GcHeader *>(pairObj));
      listData->elements.emplace_back(std::move(pairSlot));
      NotifyContainerElementRead(dictObj, key, val);
    });
    result = Slot::MakeObject(listObj);
    GcUnref(reinterpret_cast<GcHeader *>(listObj));
  } else if (method == "empty") {
    result = Slot::Bool(entries.Empty());
    NotifyContainerLen(dictObj);

    // === Copy/transform (return new dict or list) ===

  } else if (method == "copy") {
    // The copy reads every entry (key and value): each fires a read event.
    entries.ForEach([&](const Slot &key, Slot &val) {
      (void)val;
      NotifyContainerRead(dictObj, key);
    });
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard12(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "dict";
    newObj->classCodeIndex = 0;
    Dict *newDict = GcNew<Dict>();
    newObj->SetDictData(newDict);
    newDict->entries = entries;
    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
  } else if (method == "map") {
    if (args.empty() || args[0].Type() != SlotFunction) {
      throw TypeError("dict.map() requires a function argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    size_t funcCodeIndex = args[0].GetCallable()->codeIndex;
    Object *funcModule = static_cast<Object *>(args[0].GetCallable()->module);
    Upvalue **funcUpvalues = args[0].GetCallable()->upvalues;

    // Snapshot the source before the first callback invocation: the walk
    // covers exactly the entries captured here, so a callback that puts /
    // pops the source cannot rehash or compact the entry storage under the
    // walk (a rebuild swaps the dense entries vector, which would leave the
    // entry walk dereferencing freed slots). New entries added by the
    // callbacks are never followed.
    Dict *snapDict = GcNew<Dict>();
    GcRef(reinterpret_cast<GcHeader *>(snapDict));
    GcCollector::TempRootGuard snapDictGuard(reinterpret_cast<GcHeader *>(snapDict));
    entries.ForEach([&](const Slot &key, Slot &val) { snapDict->entries[key] = val; });

    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard11(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "dict";
    newObj->classCodeIndex = 0;
    Dict *newDict = GcNew<Dict>();
    newObj->SetDictData(newDict);

    snapDict->entries.ForEach([&](const Slot &key, Slot &val) {
      NotifyContainerElementRead(dictObj, key, val);
      std::vector<Slot> callArgs = {key, val};
      Slot mapped = CallFunctionAndReturn(funcCodeIndex, funcModule, funcUpvalues, callArgs, args[0]);
      newDict->entries[key] = std::move(mapped);
    });

    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    GcUnref(reinterpret_cast<GcHeader *>(snapDict));
  } else if (method == "filter") {
    if (args.empty() || args[0].Type() != SlotFunction) {
      throw TypeError("dict.filter() requires a function argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    size_t funcCodeIndex = args[0].GetCallable()->codeIndex;
    Object *funcModule = static_cast<Object *>(args[0].GetCallable()->module);
    Upvalue **funcUpvalues = args[0].GetCallable()->upvalues;

    // Same callback-mutation snapshot as map: the predicate walks the
    // entries captured here, immune to callback-driven put / pop rebuilds.
    Dict *snapDict = GcNew<Dict>();
    GcRef(reinterpret_cast<GcHeader *>(snapDict));
    GcCollector::TempRootGuard snapDictGuard(reinterpret_cast<GcHeader *>(snapDict));
    entries.ForEach([&](const Slot &key, Slot &val) { snapDict->entries[key] = val; });

    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard10(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "dict";
    newObj->classCodeIndex = 0;
    Dict *newDict = GcNew<Dict>();
    newObj->SetDictData(newDict);

    snapDict->entries.ForEach([&](const Slot &key, Slot &val) {
      NotifyContainerElementRead(dictObj, key, val);
      std::vector<Slot> callArgs = {key, val};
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
        newDict->entries[key] = val;
      }
    });

    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    GcUnref(reinterpret_cast<GcHeader *>(snapDict));
  } else if (method == "reduce") {
    if (args.empty() || args[0].Type() != SlotFunction) {
      throw TypeError("dict.reduce() requires a function argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    size_t funcCodeIndex = args[0].GetCallable()->codeIndex;
    Object *funcModule = static_cast<Object *>(args[0].GetCallable()->module);
    Upvalue **funcUpvalues = args[0].GetCallable()->upvalues;

    // Callback-mutation snapshot: the fold walks the entries captured here,
    // immune to callback-driven put / pop rebuilds; nothing can reach the
    // snapshot, so its own iterators stay stable across the whole fold.
    Dict *snapDict = GcNew<Dict>();
    GcRef(reinterpret_cast<GcHeader *>(snapDict));
    GcCollector::TempRootGuard snapDictGuard(reinterpret_cast<GcHeader *>(snapDict));
    entries.ForEach([&](const Slot &key, Slot &val) { snapDict->entries[key] = val; });

    Slot accumulator;
    bool skipFirst = false;
    // Root the accumulator across callback invocations: each call can
    // trigger a collection, and the intermediate result is otherwise
    // reachable only from this C++ local.
    AccRootGuard accRoot;
    if (args.size() >= 2) {
      accumulator = args[1];
      accRoot.Set(accumulator);
    } else if (!snapDict->entries.Empty()) {
      accumulator = snapDict->entries.begin().Value();
      accRoot.Set(accumulator);
      skipFirst = true;
    } else {
      throw TypeError("dict.reduce() on empty dict with no initial value", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }

    OrderedHashMap<Slot, Slot, SlotHash, SlotEqual, SlabAlloc>::Iterator iter = snapDict->entries.begin();
    if (skipFirst) {
      // The first entry becomes the accumulator: it is read like the others.
      NotifyContainerElementRead(dictObj, iter.Key(), iter.Value());
      ++iter;
    }
    for (; iter != snapDict->entries.end(); ++iter) {
      NotifyContainerElementRead(dictObj, iter.Key(), iter.Value());
      std::vector<Slot> callArgs = {accumulator, iter.Key(), iter.Value()};
      accumulator = CallFunctionAndReturn(funcCodeIndex, funcModule, funcUpvalues, callArgs, args[0]);
      accRoot.Set(accumulator);
    }
    result = std::move(accumulator);
    GcUnref(reinterpret_cast<GcHeader *>(snapDict));
  } else if (method == "slice") {
    // dict.slice(keys_list) -- return new dict with only specified keys
    if (args.empty() || args[0].Type() != SlotObject) {
      throw TypeError("dict.slice() requires a list of keys argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    Object *keysObj = static_cast<Object *>(args[0].GetPtr());
    if (keysObj->listData == nullptr) {
      throw TypeError("dict.slice() argument must be a list", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    List *keysList = keysObj->listData;
    if (keysList->intMode) {
      keysList->FlushIntElements();
    }

    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard9(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "dict";
    newObj->classCodeIndex = 0;
    Dict *newDict = GcNew<Dict>();
    newObj->SetDictData(newDict);

    for (auto &keySlot : keysList->elements) {
      NotifyContainerRead(dictObj, keySlot);
      Slot *found = entries.Find(keySlot);
      if (found != nullptr) {
        newDict->entries[keySlot] = *found;
      }
    }
    result = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));

    // === String conversion ===

  } else if (method == "join") {
    if (args.empty() || args[0].Type() != SlotString) {
      throw TypeError("dict.join() requires a string separator argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const GcStrData &sepData = args[0].GetString()->data;
    const std::string sep(sepData.data(), sepData.size());
    std::string joined;
    size_t i = 0;
    entries.ForEach([&](const Slot &key, Slot &val) {
      (void)val;
      NotifyContainerRead(dictObj, key);
      if (i > 0) {
        joined += sep;
      }
      joined += ToString(key);
      ++i;
    });
    result = Slot::String(stringPool_.StoreUnique(std::move(joined)));
  } else if (method == "toString") {
    // The rendered string depends on every entry: tracked containers fire
    // per-entry read events before the render (the ToString formatter itself
    // is a non-member and cannot notify).
    NotifyContainerContentRead(dictObj);
    std::string dictStr = ToString(Slot::MakeObject(dictObj));
    result = Slot::String(MakeDataString(std::move(dictStr)));
  } else if (method == "to_string") {
    throw AttributeError("'to_string' is incorrect, use 'toString'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  } else {
    throw AttributeError(al::AppendSuggestion("unknown dict method '" + method + "'",
                                              al::SuggestName(method, al::CandidatesFrom(lang::vm::kDictMethods))),
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  return result;
}

}  // namespace vm
}  // namespace lang
