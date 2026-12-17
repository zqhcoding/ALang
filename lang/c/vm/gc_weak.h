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

#ifndef __VM_GC_WEAK_H__
#define __VM_GC_WEAK_H__

#include <cstddef>
#include <cstdint>

namespace lang {
namespace vm {

struct GcHeader;
struct WeakRefData;
struct CallableExt;

// Weak-reference registry: maps a referent header to the intrusive list of
// WeakRefData nodes pointing at it. All structure mutations (attach / detach
// / clear) and the upgrade's validation run under the target's shard lock,
// which is what makes the zero-unit payload safe: the clearing side and the
// upgrading side serialize on the same mutex, and the upgrade's rc==0 check
// under that mutex closes the last window (a get() that finds the target at
// refcount zero declines; a get() that finds it alive adds its unit while
// the destroying thread's decrement has either not happened yet - and then
// reads as a surviving decrement - or already happened, in which case the
// dying flag or the rc==0 check rejects the upgrade before any unit lands).
//
// The registry holds RAW pointers in both directions (target keys, node
// values). Lifetime is maintained by the two death paths: a referent's
// destroy clears and unlinks every node pointing at it (kWeakDyingFlag goes
// up first, so no upgrade can land a unit past the clear), and a WeakRef
// object's destroy unlinks its own node before its memory is recycled.
class WeakRegistry {
 public:
  // Attach wr to target. The caller must hold a real reference on target
  // (the WeakRef() argument slot does), so the target cannot die mid-attach.
  // Interned targets are skipped: they are immortal, and get() hands them
  // out without an upgrade.
  static void Attach(GcHeader *target, WeakRefData *wr);
  // The callable twin: function/graph/class values are refcounted outside
  // the GC header world, so their death path (CallableExt::release) clears
  // through this entry point instead of GcUnref.
  static void AttachCallable(CallableExt *target, WeakRefData *wr, uint8_t slotKind);
  // Unlink wr from whatever target list it sits on (the WeakRef object is
  // dying). No-op for interned targets (never attached).
  static void Detach(WeakRefData *wr);
  // Null every node pointing at target and drop the map entry (the target
  // is dying; kWeakDyingFlag must already be set on it). After the clear,
  // every get() on those nodes yields void.
  static void ClearTarget(GcHeader *target);
  // The callable twin of ClearTarget; runs from CallableExt::release when
  // the refered bit says somebody ever attached.
  static void ClearCallable(CallableExt *target);
  // The upgrade: returns the target with ONE refcount unit added, or null
  // when the target is dead, dying, or was never attached. The caller owns
  // the returned unit and must release it through a Slot or GcUnref.
  // Header-managed targets only; callable nodes go through UpgradeCallable.
  static GcHeader *Upgrade(WeakRefData *wr);
  // The callable upgrade: same contract, with the sub/add window closed by
  // construction (the fetch_add's previous value re-validated under the
  // shard lock).
  static CallableExt *UpgradeCallable(WeakRefData *wr);
};

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_WEAK_H__
