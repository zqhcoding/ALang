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

#ifndef __VM_GC_RC_H__
#define __VM_GC_RC_H__

#include "vm/gc_types.h"

namespace lang {
namespace vm {

// ========== GcRef / GcUnref ==========

// Collector mode selector, fixed at process start (AL_GC_MODE). Literal
// values are primary; the numeric aliases 0/1/2 mirror the AL_VM_WATCHDOG
// on/1 precedent.
//
//   rc (default, alias 0) - pure refcounting. Candidate capture and both
//     collectors are off; every requested round runs as a drain-only round
//     (newborn prune + allocator drains). RC is the reclamation main path
//     and the newborn net (birth pin + prune) still saves abandoned
//     half-built temporaries. A refcount-positive island is retained until
//     exit - the AL_GC_STATS report/preserve/strict diagnostics surface it
//     instead of reclaiming it.
//   cycle (alias 1) - production cycle collector. RC stays the main path;
//     the collector runs candidate capture + trial deletion and reclaims
//     refcount-positive islands only (gc_cycle.cc).
//   full (alias 2) - the forensic global mark-sweep (gc_full.cc). The
//     mem_suite leak verdicts pin this mode: everything reachable from the
//     roots survives and everything else is reclaimed, so the RSS-slope /
//     live-floor verdicts measure true application retention.
//
// The newborn net and the temp-root pins gate on "not full" rather than
// "cycle": they belong to the RC reclamation path (an abandoned newborn
// would otherwise never die), while the candidate buffer and the trial
// deletion are collector machinery. Unknown values fail fast - a silently
// mis-selected collector invalidates every memory verdict a session
// produces.
enum class GcMode { kRc, kCycle, kFull };

inline GcMode GcCollectorMode() {
  static const GcMode mode = [] {
    const char *v = std::getenv("AL_GC_MODE");
    if (v == nullptr || v[0] == '\0') {
      return GcMode::kRc;
    }
    if (std::strcmp(v, "rc") == 0 || std::strcmp(v, "0") == 0) {
      return GcMode::kRc;
    }
    if (std::strcmp(v, "cycle") == 0 || std::strcmp(v, "1") == 0) {
      return GcMode::kCycle;
    }
    if (std::strcmp(v, "full") == 0 || std::strcmp(v, "2") == 0) {
      return GcMode::kFull;
    }
    std::fprintf(stderr, "alang: AL_GC_MODE='%s' is not one of rc|cycle|full (aliases 0|1|2)\n", v);
    std::abort();
  }();
  return mode;
}

// Dead-object ref probe: defined after GcCollector (needs the slab). The
// early-declared inline keeps the GcRef hot path a single cached-bool branch
// in forensics builds and nothing in release.
inline void GcRefDeadProbe(GcHeader *h);
// Implemented after GcCollector (needs the singleton for the destroy path);
// forward-declared so the collector's own pin helpers can call it.
inline void GcUnrefImpl(GcHeader *h, bool trackCandidate);
inline void GcUnrefNoCandidate(GcHeader *h);
// Newborn-net first-reference release (see GcRef): out-of-line in gc.cc
// (GcRef sits before the GcCollector definition). Erases the registry entry
// and releases the birth pin's refcount unit under the registry mutex.
void GcReleaseNewbornPin(GcHeader *h);

inline void GcRef(GcHeader *h) {
  if (h != nullptr) {
    // Dead-object guard (forensic builds): mirrors the unref-side probe. A
    // Slot copy/retain reaching a freed slot fetch_adds the freelist linkage
    // at offset 0 - the allocator chain corrupts silently and every later
    // allocation from that chain faults in unrelated code. Bust immediately
    // with the full attribution chain instead: the ref ring already recorded
    // this op (slot stamp + rc trajectory), the live backtrace names the
    // copying site.
    GcRefDeadProbe(h);
    // Per-ref history hook (AL_REF_REC): recorded immediately before the
    // fetch_add so the bust replay's timestamps order the ref with the
    // count change it produced. The resulting count is stored in the entry
    // (rcAfter) so the replay shows the refcount trajectory directly.
    if (memdbg::RefRecOn()) {
      memdbg::RecordRefOp(false, reinterpret_cast<uint64_t>(h));
    }
    const uint64_t after = h->refcount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (memdbg::RefRecOn()) {
      memdbg::RecordRefRc(after);
    }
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
}

inline void GcUnref(GcHeader *h);

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_RC_H__
