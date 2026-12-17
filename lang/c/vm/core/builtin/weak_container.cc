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

// Builtin weak-container methods (HandleWeakContainerMethod) and the
// snapshot helper behind iter(). The storage contract lives in
// value_types.h (WeakContainerData): the container delegates to an inner
// plain dict/set whose weak sides are WeakRef wrappers - a wrapper holds
// its referent without a unit, so nothing inside the inner container keeps
// a weak referent alive. The registry nulls a wrapper's referent when the
// target dies; this file prunes the dead entries lazily on access.

#include "vm/vm.h"
#include "builtin_internal.h"

#include <vector>

namespace lang {
namespace vm {

namespace {

// A weak-side value must be a registry-attachable heap value: GcHeader-
// managed kinds (objects, strings, bytes, coroutine handles, iterators) or
// callable values (functions, graphs, class values). Scalars and raw-pointer
// slots have nothing to attach to. WeakSet/WeakDict keys and WeakKeyDict
// keys are identity-matched, so anything outside the list is a TypeError;
// WeakValueDict values and WeakSet members accept the remaining slots as
// permanently-strong entries.
bool WeakSideIsHeapValue(const Slot &s) {
  switch (s.Type()) {
    case SlotObject:
    case SlotString:
    case SlotBytes:
    case SlotCoro:
    case SlotIterator:
    case SlotFunction:
    case SlotGraph:
    case SlotClass:
      return s.GetPtr() != nullptr;
    default:
      return false;
  }
}

bool WeakSideIsCallable(const Slot &s) {
  switch (s.Type()) {
    case SlotFunction:
    case SlotGraph:
    case SlotClass:
      return s.GetCallable() != nullptr;
    default:
      return false;
  }
}

// Fresh WeakRef-style wrapper over target (the caller holds a real
// reference on target, so it cannot die mid-construction). The kind flag
// routes the registry entry: callable values are refcounted outside the
// GC header world and their death path clears through ClearCallable.
Object *WeakMakeWrapper(const Slot &targetSlot) {
  Object *wr = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(wr));
  wr->className = "weakref";
  wr->classCodeIndex = 0;
  wr->weakData = new WeakRefData();
  wr->weakData->callableTarget = WeakSideIsCallable(targetSlot);
  if (wr->weakData->callableTarget) {
    wr->weakData->referent.store(reinterpret_cast<GcHeader *>(targetSlot.GetCallable()), std::memory_order_release);
    wr->weakData->callableSlotKind = static_cast<uint8_t>(targetSlot.Type());
    WeakRegistry::AttachCallable(targetSlot.GetCallable(), wr->weakData, wr->weakData->callableSlotKind);
  } else {
    wr->weakData->referent.store(reinterpret_cast<GcHeader *>(targetSlot.GetPtr()), std::memory_order_release);
    WeakRegistry::Attach(reinterpret_cast<GcHeader *>(targetSlot.GetPtr()), wr->weakData);
  }
  // The wrapper is born with the construction bracket's unit outstanding;
  // the caller transfers it into the inner container's entry (or releases
  // it on the error path).
  return wr;
}

bool WeakWrapperDead(Object *w) {
  return w == nullptr || w->weakData == nullptr || w->weakData->referent.load(std::memory_order_relaxed) == nullptr;
}

// One wrapper per live weak-side object (identity reuse). A stale map hit
// (referent nulled by the previous target's death, address reused by a new
// object) is replaced with a fresh wrapper; the stale wrapper still lives
// inside the inner container until the next prune. Returns the wrapper with
// ONE unit outstanding - a fresh construction bracket or an explicit hold
// on the reused wrapper - which the caller transfers with MakeObject and
// releases with GcUnref. The identity key is the target's raw address, so
// the map covers header and callable targets uniformly.
Object *WeakWrapperFor(WeakContainerData *data, const Slot &targetSlot) {
  void *target = targetSlot.GetPtr();
  auto it = data->wrapperFor.find(target);
  if (it != data->wrapperFor.end()) {
    Object *existing = it->second;
    if (!WeakWrapperDead(existing) && (void *)existing->weakData->referent.load(std::memory_order_relaxed) == target) {
      GcRef(reinterpret_cast<GcHeader *>(existing));
      return existing;
    }
  }
  Object *wr = WeakMakeWrapper(targetSlot);
  data->wrapperFor[target] = wr;
  GcRef(reinterpret_cast<GcHeader *>(wr));  // the map's own unit (see WeakContainerData)
  return wr;
}

}  // namespace
// Remove every entry whose weak side died, and drop the wrapper map's
// entries for dead wrappers (the inner container still owns those wrappers
// here, so the raw borrows stay valid until the removal below).
void VM::WeakContainerPrune(VM *vm, Object *self) {
  WeakContainerData *data = self->weakContainerData;
  Slot *innerSlot = self->attrs.Find(data->innerAttrId);
  if (innerSlot == nullptr || innerSlot->Type() != SlotObject || innerSlot->GetPtr() == nullptr) {
    return;  // unreachable for a constructed container; stay safe anyway
  }
  GcHeader *innerHeader = reinterpret_cast<GcHeader *>(innerSlot->GetPtr());
  Object *inner = reinterpret_cast<Object *>(innerHeader);
  if (inner->dictData != nullptr) {
    Dict *d = inner->dictData;
    std::vector<Slot> dead;
    d->entries.ForEach([&](const Slot &key, Slot &value) {
      bool keyDead = key.Type() == SlotObject && WeakWrapperDead(key.GetObject());
      bool valueDead = data->mode != WeakContainer_WeakKey && value.Type() == SlotObject &&
                       value.GetObject()->weakData != nullptr && WeakWrapperDead(value.GetObject());
      if (keyDead || valueDead) {
        dead.push_back(key);
      }
    });
    for (Slot &k : dead) {
      Slot buf[1];
      buf[0] = k;
      VM::SlotArgsView view(buf, 1);
      (void)vm->HandleDictMethod(inner, "remove", view);
      // The key slot may name a dead wrapper: dropping the entry releases
      // the wrapper, whose own death detaches its registry node.
    }
  } else if (inner->setData != nullptr) {
    Set *s = inner->setData;
    std::vector<Slot> dead;
    for (const Slot &m : s->members) {
      if (m.Type() == SlotObject && WeakWrapperDead(m.GetObject())) {
        dead.push_back(m);
      }
    }
    for (Slot &m : dead) {
      Slot buf[1];
      buf[0] = m;
      VM::SlotArgsView view(buf, 1);
      (void)vm->HandleSetMethod(inner, "remove", view);
    }
  }
  // The wrapper map holds raw borrows into the inner container: entries
  // whose wrapper is now dead (already pruned above or removed directly)
  // must not outlive the borrow.
  // The map owns its wrappers (see WeakContainerData): the dead-check is a
  // safe dereference, and the erase releases the map's unit - the last one
  // for a wrapper whose inner-container entries the prune just removed.
  for (auto it = data->wrapperFor.begin(); it != data->wrapperFor.end();) {
    if (WeakWrapperDead(it->second)) {
      GcUnref(reinterpret_cast<GcHeader *>(it->second));
      it = data->wrapperFor.erase(it);
    } else {
      ++it;
    }
  }
}

// len()'s hook: the public prune entry (the helper stays file-local).
void VM::WeakPruneContainer(Object *self) { WeakContainerPrune(this, self); }

// The live-side lookup wrapper: returns the inner container's stored slot
// for a weak-keyed lookup (upgrading the wrapper identity), or void.
Slot VM::WeakContainerInnerGet(VM *vm, Object *self, const Slot &key) {
  WeakContainerData *data = self->weakContainerData;
  Slot *innerSlot = self->attrs.Find(data->innerAttrId);
  if (innerSlot == nullptr || innerSlot->Type() != SlotObject || innerSlot->GetPtr() == nullptr) {
    return Slot::Void();
  }
  Object *inner = innerSlot->GetObject();
  Slot buf[1];
  buf[0] = key;
  VM::SlotArgsView view(buf, 1);
  Slot stored = data->mode == WeakContainer_WeakSet ? vm->HandleSetMethod(inner, "contains", view)
                                                    : vm->HandleDictMethod(inner, "get", view);
  if (data->mode == WeakContainer_WeakSet) {
    return stored;  // contains(): bool
  }
  if (stored.Type() == SlotObject && stored.GetObject() != nullptr && stored.GetObject()->weakData != nullptr) {
    // A wrapper slot: the value side of a WeakValueDict/WeakDict (or the
    // storage of a WeakKeyDict's strong value is NOT a wrapper - only
    // wrapped values land here). Resolve through the upgrade protocol;
    // a dead referent prunes the entry lazily.
    // Resolve through the upgrade protocol; a dead referent prunes the
    // entry lazily. WeakUpgradeToSlot reconstructs the right slot kind for
    // every GcHeader-managed referent (object, string, bytes, coroutine,
    // iterator) and consumes the upgrade's unit.
    Object *w = stored.GetObject();
    if (WeakWrapperDead(w)) {
      Slot rm[1];
      rm[0] = key;
      VM::SlotArgsView rmView(rm, 1);
      (void)vm->HandleDictMethod(inner, "remove", rmView);
      for (auto it = data->wrapperFor.begin(); it != data->wrapperFor.end();) {
        if (it->second == w) {
          GcUnref(reinterpret_cast<GcHeader *>(it->second));
          it = data->wrapperFor.erase(it);
        } else {
          ++it;
        }
      }
      return Slot::Void();
    }
    return UpgradeWeakToSlot(w->weakData);
  }
  return stored;
}

Slot VM::HandleWeakContainerMethod(Object *self, const std::string &method, const SlotArgsView &args) {
  GcGuard _g;
  WeakContainerData *data = self->weakContainerData;
  Slot *innerSlot = self->attrs.Find(data->innerAttrId);
  if (innerSlot == nullptr || innerSlot->Type() != SlotObject || innerSlot->GetPtr() == nullptr) {
    throw RuntimeError("weak container lost its inner storage", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Object *inner = innerSlot->GetObject();
  const bool isSet = data->mode == WeakContainer_WeakSet;

  if (isSet) {
    if (method == "add") {
      if (args.size() != 1) {
        throw TypeError("weakset.add() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const Slot &v = args[0];
      Slot member;
      if (WeakSideIsHeapValue(v)) {
        Object *w = WeakWrapperFor(data, v);
        member = Slot::MakeObject(reinterpret_cast<Object *>(w));
        GcUnref(reinterpret_cast<GcHeader *>(w));
      } else {
        member = v;  // scalars are permanently-strong members (documented)
      }
      Slot buf[1];
      buf[0] = member;
      SlotArgsView view(buf, 1);
      Slot r = HandleSetMethod(inner, "add", view);
      return r;
    }
    if (method == "has" || method == "contains") {
      if (args.size() != 1) {
        throw TypeError("weakset.has() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const Slot &v = args[0];
      Slot member;
      if (WeakSideIsHeapValue(v)) {
        Object *w = WeakWrapperFor(data, v);
        member = Slot::MakeObject(w);
        GcUnref(reinterpret_cast<GcHeader *>(w));
      } else {
        member = v;
      }
      Slot buf[1];
      buf[0] = member;
      SlotArgsView view(buf, 1);
      Slot r = HandleSetMethod(inner, "contains", view);
      return r;
    }
    if (method == "remove") {
      if (args.size() != 1) {
        throw TypeError("weakset.remove() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const Slot &v = args[0];
      Slot member;
      if (WeakSideIsHeapValue(v)) {
        auto it = data->wrapperFor.find(v.GetPtr());
        if (it == data->wrapperFor.end() || WeakWrapperDead(it->second)) {
          return Slot::Void();  // nothing live under this identity
        }
        member = Slot::MakeObject(it->second);
      } else {
        member = v;
      }
      Slot buf[1];
      buf[0] = member;
      SlotArgsView view(buf, 1);
      Slot r = HandleSetMethod(inner, "remove", view);
      return r;
    }
    if (method == "clear") {
      return HandleSetMethod(inner, "clear", SlotArgsView(nullptr, 0));
    }
    if (method == "empty") {
      WeakContainerPrune(this, self);
      Set *s = inner->setData;
      return Slot::Bool(s->members.Size() == 0);
    }
    throw RuntimeError("unknown weakset method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  // Dict-shaped weak containers.
  if (method == "put" || method == "insert") {
    if (args.size() != 2) {
      throw TypeError("weakdict.put() requires exactly 2 arguments, got " + std::to_string(args.size()),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    const Slot &k = args[0];
    const Slot &v = args[1];
    Slot keySlot;
    Slot valSlot;
    if (data->mode == WeakContainer_WeakValue) {
      keySlot = k;  // strong key: the inner dict's own key rules apply
      if (WeakSideIsHeapValue(v)) {
        Object *w = WeakMakeWrapper(v);
        valSlot = Slot::MakeObject(w);
        GcUnref(reinterpret_cast<GcHeader *>(w));  // the slot owns the bracket's unit
      } else {
        valSlot = v;  // scalar value: permanently strong (documented)
      }
    } else {
      // WeakKeyDict / WeakDict: the key side is identity-matched, so it
      // must be an object.
      if (!WeakSideIsHeapValue(k)) {
        throw TypeError("weak container keys must be GC-managed values (weak keys match by identity)",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      Object *kw = WeakWrapperFor(data, k);
      keySlot = Slot::MakeObject(kw);
      GcUnref(reinterpret_cast<GcHeader *>(kw));
      if (data->mode == WeakContainer_WeakBoth) {
        if (WeakSideIsHeapValue(v)) {
          Object *w = WeakMakeWrapper(v);
          valSlot = Slot::MakeObject(w);
          GcUnref(reinterpret_cast<GcHeader *>(w));
        } else {
          valSlot = v;
        }
      } else {
        valSlot = v;  // WeakKeyDict: strong value, stored plainly
      }
    }
    Slot buf[2];
    buf[0] = keySlot;
    buf[1] = valSlot;
    VM::SlotArgsView view(buf, 2);
    Slot r = HandleDictMethod(inner, "put", view);
    return r;
  }
  if (method == "get" || method == "has" || method == "contains") {
    if (args.size() != 1) {
      throw TypeError("weakdict lookup requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const Slot &k = args[0];
    Slot keySlot;
    if (data->mode == WeakContainer_WeakValue) {
      keySlot = k;
    } else {
      if (!WeakSideIsHeapValue(k)) {
        if (method == "get") {
          return Slot::Void();
        }
        return Slot::Bool(false);
      }
      auto it = data->wrapperFor.find(k.GetPtr());
      if (it == data->wrapperFor.end() || WeakWrapperDead(it->second)) {
        // No live identity for this key object.
        if (method == "get") {
          return Slot::Void();
        }
        return Slot::Bool(false);
      }
      Object *kw = it->second;
      // A raw borrow from the map: MakeObject's unit is the slot's own; no
      // bracket transfer here (WeakWrapperFor's hold applies only to put).
      keySlot = Slot::MakeObject(kw);
    }
    if (method == "get") {
      return WeakContainerInnerGet(this, self, keySlot);
    }
    // has/contains: present AND the weak value (if any) still alive.
    Slot got = WeakContainerInnerGet(this, self, keySlot);
    return Slot::Bool(!got.IsVoid());
  }
  if (method == "remove") {
    if (args.size() != 1) {
      throw TypeError("weakdict.remove() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const Slot &k = args[0];
    Slot keySlot;
    if (data->mode == WeakContainer_WeakValue) {
      keySlot = k;
    } else {
      if (!WeakSideIsHeapValue(k)) {
        return Slot::Void();
      }
      auto it = data->wrapperFor.find(k.GetPtr());
      if (it == data->wrapperFor.end() || WeakWrapperDead(it->second)) {
        return Slot::Void();
      }
      Object *kw = it->second;
      // Raw borrow: the slot owns MakeObject's unit (no bracket to transfer).
      keySlot = Slot::MakeObject(kw);
    }
    Slot buf[1];
    buf[0] = keySlot;
    SlotArgsView view(buf, 1);
    Slot r = HandleDictMethod(inner, "remove", view);
    return r;
  }
  if (method == "clear") {
    return HandleDictMethod(inner, "clear", SlotArgsView(nullptr, 0));
  }
  if (method == "empty") {
    WeakContainerPrune(this, self);
    Dict *d = inner->dictData;
    return Slot::Bool(d->entries.Size() == 0);
  }
  throw RuntimeError("unknown weak container method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
}

// Snapshot for iter(): prune, then collect the live keys (dicts) or
// elements (set) into a fresh list the iterator owns. A referent that dies
// mid-iteration stays visible - the snapshot holds its unit - which matches
// the iterator-owns-its-container lifetime model.
List *VM::WeakContainerSnapshot(Object *self) {
  WeakContainerPrune(this, self);
  WeakContainerData *data = self->weakContainerData;
  Slot *innerSlot = self->attrs.Find(data->innerAttrId);
  if (innerSlot == nullptr || innerSlot->Type() != SlotObject || innerSlot->GetPtr() == nullptr) {
    List *empty = GcNew<List>();
    GcRef(reinterpret_cast<GcHeader *>(empty));
    return empty;
  }
  Object *inner = reinterpret_cast<Object *>(innerSlot->GetPtr());
  List *out = GcNew<List>();
  GcRef(reinterpret_cast<GcHeader *>(out));
  if (inner->dictData != nullptr) {
    Dict *d = inner->dictData;
    d->entries.ForEach([&](const Slot &key, Slot &value) {
      (void)value;
      if (data->mode != WeakContainer_WeakValue && key.Type() == SlotObject && key.GetObject()->weakData != nullptr) {
        // A wrapper key: yield the LIVE referent (the whole point of
        // iterating a weak-keyed container). UpgradeWeakToSlot handles the
        // interned-string exemption, the per-GcType slot reconstruction and
        // the callable slot kinds.
        out->elements.push_back(UpgradeWeakToSlot(key.GetObject()->weakData));
      } else {
        out->elements.push_back(key);
      }
    });
  } else if (inner->setData != nullptr) {
    Set *s = inner->setData;
    for (const Slot &m : s->members) {
      if (m.Type() == SlotObject && m.GetObject()->weakData != nullptr) {
        out->elements.push_back(UpgradeWeakToSlot(m.GetObject()->weakData));
      } else {
        out->elements.push_back(m);
      }
    }
  }
  return out;
}

}  // namespace vm
}  // namespace lang
