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

// Weak-reference surfaces: the WeakRef builtin methods plus the shared
// upgrade/wrap/unwrap helpers behind the `weak` attribute protocol. See
// gc_weak.h for the registry contract.

#include "vm/vm.h"
#include "builtin_internal.h"

namespace lang {
namespace vm {

Slot VM::WeakUpgradeToSlot(GcHeader *target) {
  if (target == nullptr) {
    return Slot::Void();
  }
  // The upgrade handed us one unit; the slot constructors below each take
  // their own, so the constructor's unit is released back immediately and
  // the slot owns exactly one.
  if (target->type == GcType_String) {
    auto *gs = reinterpret_cast<GcString *>(target);
    if (IsInterned(target)) {
      return Slot::InternedString(gs);
    }
    Slot s = Slot::String(gs);
    GcUnref(target);
    return s;
  }
  if (target->type == GcType_Bytes) {
    Slot s = Slot::Bytes(reinterpret_cast<GcBytes *>(target));
    GcUnref(target);
    return s;
  }
  if (target->type == GcType_HeapFrame) {
    // A coroutine handle: the frame header is the referent the registry
    // attached to, and the slot constructor takes its own unit.
    Slot s = Slot::Coro(reinterpret_cast<HeapFrame *>(target));
    GcUnref(target);
    return s;
  }
  if (target->type == GcType_Iterator) {
    Slot s = Slot::MakeIterator(reinterpret_cast<Iterator *>(target));
    GcUnref(target);
    return s;
  }
  Slot s = Slot::MakeObject(reinterpret_cast<Object *>(target));
  GcUnref(target);
  return s;
}

Slot VM::MakeWeakRefHolder(GcHeader *target) {
  GcGuard _g;
  Object *wrObj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(wrObj));
  wrObj->className = "weakref";
  wrObj->classCodeIndex = 0;
  wrObj->weakData = new WeakRefData();
  wrObj->weakData->referent.store(target, std::memory_order_release);
  WeakRegistry::Attach(target, wrObj->weakData);
  Slot s = Slot::MakeObject(wrObj);
  GcUnref(reinterpret_cast<GcHeader *>(wrObj));
  return s;
}

Slot VM::MakeWeakCallableHolder(CallableExt *target, uint8_t slotKind) {
  GcGuard _g;
  Object *wrObj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(wrObj));
  wrObj->className = "weakref";
  wrObj->classCodeIndex = 0;
  wrObj->weakData = new WeakRefData();
  wrObj->weakData->referent.store(reinterpret_cast<GcHeader *>(target), std::memory_order_release);
  wrObj->weakData->callableTarget = true;
  wrObj->weakData->callableSlotKind = slotKind;
  WeakRegistry::AttachCallable(target, wrObj->weakData, slotKind);
  Slot s = Slot::MakeObject(wrObj);
  GcUnref(reinterpret_cast<GcHeader *>(wrObj));
  return s;
}

// The upgrade entry every weak reader uses: routes by node kind and
// reconstructs the slot form (header-managed kinds by GcType, callables by
// the recorded slot kind). A dead or dying target yields void.
Slot VM::UpgradeWeakToSlot(WeakRefData *wr) {
  if (wr != nullptr && wr->callableTarget) {
    CallableExt *c = WeakRegistry::UpgradeCallable(wr);
    if (c == nullptr) {
      return Slot::Void();
    }
    // The upgrade's unit IS the slot's own: the callable slot constructors
    // transfer ownership without adding a unit.
    switch (static_cast<SlotType>(wr->callableSlotKind)) {
      case SlotGraph:
        return Slot::Graph(c);
      case SlotClass:
        return Slot::Class(c);
      default:
        return Slot::Function(c);
    }
  }
  return WeakUpgradeToSlot(WeakRegistry::Upgrade(wr));
}

Slot VM::WeakAttrWrap(const Slot &value) {
  switch (value.Type()) {
    case SlotObject:
    case SlotString:
    case SlotBytes:
    case SlotCoro:
    case SlotIterator: {
      // GcHeader-managed heap values: the registry can attach to their
      // headers, so a weak attribute holds them weakly.
      auto *target = reinterpret_cast<GcHeader *>(value.GcPtr());
      if (target == nullptr) {
        return value;  // null object slot - nothing to hold
      }
      return MakeWeakRefHolder(target);
    }
    case SlotFunction:
    case SlotGraph:
    case SlotClass: {
      // Callable values: manually refcounted, weakly held through the
      // callable side of the registry.
      return MakeWeakCallableHolder(value.GetCallable(), static_cast<uint8_t>(value.Type()));
    }
    default:
      // Scalars and void carry no heap lifetime: storing them as-is keeps
      // the read side a faithful round trip.
      return value;
  }
}

Slot VM::WeakAttrUnwrap(Slot s) {
  if (s.Type() == SlotObject) {
    auto *o = static_cast<Object *>(s.GetPtr());
    if (o != nullptr && o->weakData != nullptr) {
      GcGuard _g;
      // Routes by node kind: header-managed targets reconstruct per GcType,
      // callable values through the callable upgrade (the old header-only
      // path declines callable nodes by design).
      return UpgradeWeakToSlot(o->weakData);
    }
  }
  return s;
}

Slot VM::HandleWeakRefMethod(Object *wrObj, const std::string &method, const SlotArgsView &args) {
  GcGuard _g;
  if (method == "get") {
    if (args.size() != 0) {
      throw TypeError("weakref.get() takes no arguments", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    return UpgradeWeakToSlot(wrObj->weakData);
  }
  throw RuntimeError("unknown weakref method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
}

}  // namespace vm
}  // namespace lang
