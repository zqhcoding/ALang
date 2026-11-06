/**
 * Copyright 2025 Zhang Qinghua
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

// Builtin WeakRef methods (HandleWeakRefMethod): the only surface over the
// weak registry's upgrade protocol. See gc_weak.h for the contract.

#include "vm/vm.h"
#include "builtin_internal.h"

namespace lang {
namespace vm {

Slot VM::HandleWeakRefMethod(Object *wrObj, const std::string &method, const SlotArgsView &args) {
  GcGuard _g;
  if (method == "get") {
    if (args.size() != 0) {
      throw TypeError("weakref.get() takes no arguments", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    GcHeader *t = WeakRegistry::Upgrade(wrObj->weakData);
    if (t == nullptr) {
      return Slot::Void();
    }
    // The upgrade handed us one unit; the slot constructors below each take
    // their own, so the constructor's unit is released back immediately and
    // the slot owns exactly one.
    if (t->type == GcType_String) {
      auto *gs = reinterpret_cast<GcString *>(t);
      if (IsInterned(t)) {
        return Slot::InternedString(gs);
      }
      Slot s = Slot::String(gs);
      GcUnref(t);
      return s;
    }
    if (t->type == GcType_Bytes) {
      Slot s = Slot::Bytes(reinterpret_cast<GcBytes *>(t));
      GcUnref(t);
      return s;
    }
    Slot s = Slot::MakeObject(reinterpret_cast<Object *>(t));
    GcUnref(t);
    return s;
  }
  throw RuntimeError("unknown weakref method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
}

}  // namespace vm
}  // namespace lang
