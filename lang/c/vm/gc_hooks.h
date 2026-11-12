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

#ifndef __VM_GC_HOOKS_H__
#define __VM_GC_HOOKS_H__

#include "vm/gc_types.h"

namespace lang {
namespace vm {

// Collector-less build gate (ALANG_NO_COLLECTORS, build.sh -N): the cycle
// and full collectors, the root walk and the forensic sweep are stripped
// from the binary. RC stays the only reclamation path and AL_GC_MODE=cycle
// or full aborts at startup (see GcCollectorMode). Kept-code call sites of
// stripped symbols guard themselves with this constant (if constexpr), so
// the discarded branches never odr-use the stripped definitions.
#ifdef ALANG_NO_COLLECTORS
inline constexpr bool kGcCollectorsBuilt = false;
#else
inline constexpr bool kGcCollectorsBuilt = true;
#endif

// Collector-mode hook seam on the RC hot path. The newborn net belongs to
// the RC reclamation path (an abandoned newborn would otherwise never die),
// so this seam is part of the RC contract, not collector machinery: it stays
// active in every non-full mode including collector-less builds. The body is
// the former inline block in GcRef, moved verbatim; GcRef calls it at the
// same point, so codegen is unchanged. The collector-side seams (candidate
// capture, destroy claim, candidate-pin floor) are named beside their only
// consumer in gc_unref.h.

inline void GcHookNewbornFirstRef(GcHeader *h, uint64_t after) {
  // Newborn-net first-reference signal (rc and cycle modes): every object
  // is born
  // holding ONE collector-owned pin (the birth pin, part of its refcount)
  // and a registry entry. The registry entry keeps a raw pointer, so it
  // MUST NOT outlive the object - and it would, if the entry stayed after
  // the object's death (the prune then dereferences a freed header: the
  // ASan-proven use-after-poison in PruneNewborns, and worse, a prune
  // running against a REUSED slot drops a random live object's refcount -
  // the premature-free family). The pin's refcount unit is exclusively the
  // prune's: the mutator never unrefs it. Instead the first real reference
  // records the pointer in a released-batch, and the prune (a) drops
  // batch-named entries WITHOUT dereferencing them, (b) releases the pin's
  // unit for referenced entries so normal RC reclamation resumes. Between
  // the first ref and the next prune the object carries the extra pin
  // unit; garbage from that window is reclaimed by the prune itself
  // (release drops rc to its real count, freeing unreferenced objects).
  // Gated on kBirthPinFlag: the flag is set exactly while the pin unit is
  // outstanding, so an after==2 bump on a pin-free object (any second
  // reference created on a live single-ref object - operand-stack pushes,
  // argument passing) skips the registry mutex + erase probe entirely.
  // A cleared flag on a registered ABANDONED newborn (the prune's leak-until-
  // teardown branch clears the flag but keeps the entry) delays that late
  // first reference's pin release to the next prune's referenced-newborn
  // branch - over-retention only, never a missed release: the prune's
  // erase+release consumes the pin exactly once.
  if (after == 2 && GcCollectorMode() != GcMode::kFull &&
      (h->sweepGrace.load(std::memory_order_relaxed) & kBirthPinFlag) != 0) {
    GcReleaseNewbornPin(h);
  }
}

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_HOOKS_H__
