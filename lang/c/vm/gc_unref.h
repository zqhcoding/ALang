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

#ifndef __VM_GC_UNREF_H__
#define __VM_GC_UNREF_H__

#include "vm/gc_collector.h"

namespace lang {
namespace vm {

// ========== GcUnref (after GcCollector is fully defined) ==========

inline void GcRefDeadProbe(GcHeader *h) {
  if (memdbg::MemDebugOn() &&
      GcCollector::instance().slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
    GcCollector::instance().slab().BustDeadRefPublic(h, h->refcount.load(std::memory_order_relaxed));
  }
  // Canary variant (AL_DEAD_REF, release builds): the same bust keyed on the
  // free-site canary instead of ASan poisoning.
  if (memdbg::DeadRefOn()) {
    uint64_t loaded = 0;
    if (GcCollector::instance().slab().DeadRefCanaryHitFast(h, &loaded)) {
      GcCollector::instance().slab().BustDeadRefPublic(h, loaded);
    }
  }
  // Deferred-destroy guard (unconditional - correctness, not forensics): a
  // reference reaching an object whose rc hit zero inside a sweep window
  // (destroy parked for the EndSweep drain, kDestroyDeferredFlag set) is a
  // dead ref. Honoring it resurrects the object; the next unref defers the
  // destroy a SECOND time and the drain frees the slot twice - the second
  // entry then reads poisoned memory (the EndSweep use-after-poison family).
  // The slot is still intact here (not yet freed), so the freed-slot probes
  // above stay silent; bust on the flag pair instead. The birth-pin term
  // excludes the newborn window (full-sweep-mode objects are born at rc==0;
  // cycle-mode newborns carry the pin until their first real reference).
  if (h->refcount.load(std::memory_order_relaxed) == 0) {
    const uint32_t grace = h->sweepGrace.load(std::memory_order_relaxed);
    if ((grace & kDestroyDeferredFlag) != 0 && (grace & kBirthPinFlag) == 0) {
      GcCollector::instance().slab().BustDeadRefPublic(h, 0);
    }
  }
}

inline void GcUnref(GcHeader *h);

// GcUnref variant that skips cycle-candidate buffering: used for pin
// releases performed by the collector itself (birth-pin drops, temp-root
// releases, prune drops) - the released pin is bookkeeping, not a mutator
// decrement, and must not manufacture candidates.
inline void GcUnrefNoCandidate(GcHeader *h);

// Collector-mode hook seams beside their only consumer (GcUnrefImpl): the
// candidate capture, the round-active destroy claim set/clear pair, and the
// candidate-pin floor claim. Each body is the former inline block, moved
// verbatim; GcUnrefImpl calls them at the same points, so codegen is
// unchanged. The newborn-net seam (RC-side, needed before the collector
// definition) lives in gc_hooks.h.

// Round-active destroy claim: while a barrier GC round runs (mark + sweep,
// BeginSweep..EndSweep), the round's walks traverse the all-objects list
// raw and its toFree passes clear/free victims. A destroy racing the walk
// unlinks a node the walk may be holding. Flag the header BEFORE the
// owning fetch_sub so the walk (which acquires rc) sees the claim and
// leaves the object to EndSweep; the destroy itself defers into the
// EndSweep drain below.
inline bool GcHookDestroyClaimSet(GcHeader *h, GcCollector &gc) {
  bool destroyClaimSet = false;
  if (gc.SweepInProgress()) {
    h->sweepGrace.fetch_or(kDestroyDeferredFlag, std::memory_order_relaxed);
    destroyClaimSet = true;
  }
  return destroyClaimSet;
}

// Candidate capture moved BEFORE the decrement: the shape screen, the flag
// RMW, the collector pin and the enqueue all touch the header while THIS
// unref still holds its reference, so a concurrent last-reference release
// can run neither the destroy cascade nor the slab free under them (the
// worker-frame teardown x module-mirror race read CanBeCycleMember and
// fetch_add'ed the flag on freed memory when the capture ran after the
// sub). The pre-read is informational only - the real safety comes from
// the pin itself: a concurrent sub that lands between the load and the
// pin finds a pinned (alive) object, and its floor claim consumes the pin
// exactly as for any other buffered candidate. A skipped capture (the
// load said 1) is re-evaluated by the next purple decrement - a skip is
// never sticky. Entries pushed before the sub are conservative for the
// round's snapshots (the not-yet-subtracted real reference reads as an
// extra external ref) and retired generation-checked as always.
inline void GcHookPurpleDecrement(GcHeader *h, GcCollector &gc, bool trackCandidate) {
  if (trackCandidate && GcCollectorMode() == GcMode::kCycle && !gc.EmbedTeardown() && !IsInterned(h) &&
      h->type != GcType_String && h->type != GcType_Bytes &&
      (h->sweepGrace.load(std::memory_order_relaxed) & (kBirthPinFlag | kModuleNsFlag)) == 0) {
    const uint64_t rcBefore = h->refcount.load(std::memory_order_relaxed);
    if (rcBefore > 1 && rcBefore < 0x000FFFFF) {
      gc.BufferCandidate(h);
    }
  }
}

// The speculative claim only matters when the decrement actually defers the
// destroy (rc reaching zero inside the round); a surviving decrement must
// clear it again or the flag persists forever and poisons every later
// cycle-round safety check (an island with a claimed member is abandoned for
// the round, so one poisoned survivor turns every later round into a
// permanent leak). Gated on the LOCAL set marker, not on a SweepInProgress
// re-check: the marker is true whenever THIS decrement set the flag, so the
// clear still happens when the round ENDED between the speculative set and
// this point (the original stuck-flag race - the set happens under a live
// sweep, the sub lands after EndSweep). A decrement that never set the flag
// owes no clear: every setter pairs its own set with a clear-or-consume
// (prevRc==1 defers into EndSweep's drain, which frees the header), so no
// foreign claim is left stuck by skipping the clear. The flag's only
// consumer is the walk's rc==0 skip; even when two racing decrementers share
// the bit, a surviving clearer's fetch_and erases both sets exactly as the
// unconditional version did, and the EndSweep drain absorbs a lost
// deferred-destroy claim via the swept-set pointer match. Outside rounds the
// surviving path now costs zero RMWs instead of one per unref.
inline void GcHookDestroyClaimClear(GcHeader *h, bool destroyClaimSet, uint64_t prevRc) {
  if (prevRc != 1 && destroyClaimSet) {
    h->sweepGrace.fetch_and(~kDestroyDeferredFlag, std::memory_order_relaxed);
  }
}

// Acyclic eager death at the candidate-pin floor: the decrement removed
// the last REAL reference and the sole surviving unit is the collector's
// candidate pin (candidate flag set, no other pin bits live). Such an
// object is provably acyclic garbage - a cycle member would still carry
// internal references beyond the pin. Un-pin and destroy NOW: deferring
// to the next round would make every formerly-buffered object's
// reclamation round-dependent (the destroy-callback starvation family -
// the native-iterator churn leaked 210/210 iterators until teardown). The
// candidate flag is the pin's ownership token: whoever clears it owns
// exactly one unit to release. The buffered entry is retired generation-
// checked at round time (FreeObject bumped the slot's generation).
// Returns true when the floor path consumed the decrement (the caller must
// return); false falls through to the function tail.
inline bool GcHookClaimCandidateFloor(GcHeader *h, GcCollector &gc, uint64_t prevRc) {
  if (GcCollectorMode() == GcMode::kCycle && prevRc == 2) {
    const uint32_t pins = h->sweepGrace.load(std::memory_order_relaxed);
    if ((pins & kCandidateFlag) != 0 && (pins & (kBirthPinFlag | kTempRootPinFlag | kPendingPinFlag)) == 0) {
      // The CAS decides the claim WITHOUT touching the flag first: clearing
      // the flag before the CAS opened a window in which a concurrent
      // decrement saw no candidacy and buffered a SECOND entry (with its
      // own pin) while the failed claim restored the flag - two entries on
      // one object, the round's snapshot subtracted both pins, the
      // cross-check mismatched and whole islands were dropped every round
      // while the tail leaked the surplus pins onto live refcounts (the
      // island-discard family). With the flag left set through the claim,
      // BufferCandidate's fetch_or dedup holds from buffering until the
      // round's tail - one entry, one pin, exact math.
      int expect = 1;
      if (h->refcount.compare_exchange_strong(expect, 0, std::memory_order_acq_rel)) {
        // Claim won: the remaining unit is the pin's own (the decrement
        // above consumed the last real reference). Clear the flag: this
        // context owned exactly the one unit the pin held, and the queued
        // entry is retired by the round's flag check.
        h->sweepGrace.fetch_and(~kCandidateFlag, std::memory_order_acq_rel);
        gc.NoteRcDeath();
        if (gc.SweepInProgress()) {
          // The claim marks the destroy; EndSweep's barrier-quiesced drain
          // runs the cascade (memory stays intact for the round's snapshot
          // walks).
          gc.DeferFree(h);
        } else if (!gc.FinalizeOrDefer(h)) {
          // Method-form __finalize: the cascade parked behind the finalize
          // queue's retained unit; the drain completes the destruction at
          // the next mutator safe point.
        } else {
          gc.NoteRcDestroyFrame();
          gc.UnrefChildSlots(h);
          gc.FreeObject(h);
        }
      }
      // CAS lost: a reference arrived mid-claim and the object is alive
      // with its real refs plus the still-standing pin - the flag stays
      // set, no unit changed hands beyond the decrement above, and the
      // next decrement to the floor retries the claim.
      return true;
    }
  }
  return false;
}

inline void GcUnrefImpl(GcHeader *h, bool trackCandidate) {
  if (h == nullptr) {
    return;
  }
  // Dead-object guard (forensic builds): a freed slab slot carries the
  // free-path poison over [8..size) and its offset-0 qword IS the freelist
  // linkage - an unref reaching a freed object silently fetch_sub's the
  // freelist pointer (freelist corruption, the refill wild-AV class) or
  // runs a finalizer on dead memory (the use-after-poison capture). Probe
  // before any access; on a hit the bust either aborts (AL_DEAD_REF_ACTION=
  // abort) or returns in skip mode - either way the decrement is withheld
  // (the phantom refcount unit leaks on the already-freed object instead of
  // corrupting the allocator).
  if (memdbg::MemDebugOn() &&
      GcCollector::instance().slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
    GcCollector::instance().slab().BustDeadUnrefPublic(h, h->refcount.load(std::memory_order_relaxed));
    return;
  }
  // Canary variant (AL_DEAD_REF, release builds): see GcRefDeadProbe.
  if (memdbg::DeadRefOn()) {
    uint64_t loaded = 0;
    if (GcCollector::instance().slab().DeadRefCanaryHitFast(h, &loaded)) {
      GcCollector::instance().slab().BustDeadUnrefPublic(h, loaded);
      return;
    }
  }
  // Guarded release: a count <= 0 owns nothing (protects against unbalanced
  // unrefs exactly as the pre-atomic code did). The fetch_sub itself is the
  // ownership transfer; acq_rel pairs with the ref in GcRef and orders the
  // finalizer/free path below against concurrent observers.
  if (h->refcount.load(std::memory_order_relaxed) <= 0) {
    // Honest over-release signal (the ledger-skew capture is biased by
    // unrecorded birth pins - this fires only on a real unbalanced destroy
    // attempt, the premature-free family's precursor).
    if (memdbg::RefRecOn()) {
      memdbg::RecordRealOverUnref(reinterpret_cast<uint64_t>(h));
    }
    return;
  }
  // Per-ref history hook (AL_REF_REC): recorded after the dead-object guard,
  // immediately before the fetch_sub, so the bust replay's last unref entry
  // is the release attempt that preceded the bust.
  if (memdbg::RefRecOn()) {
    memdbg::RecordRefOp(true, reinterpret_cast<uint64_t>(h));
  }
  auto &gc = GcCollector::instance();
  const bool destroyClaimSet = GcHookDestroyClaimSet(h, gc);
  GcHookPurpleDecrement(h, gc, trackCandidate);
  const uint64_t prevRc = h->refcount.fetch_sub(1, std::memory_order_acq_rel);
  GcHookDestroyClaimClear(h, destroyClaimSet, prevRc);
  if (memdbg::RefRecOn()) {
    memdbg::RecordRefRc(prevRc - 1);
  }
  if (prevRc == 1) {
    if (gc.SweepInProgress()) {
      // The round started (or was already running): park the whole destroy
      // cascade (finalizer + child unrefs + unlink/free) for the EndSweep
      // drain, which runs barrier-quiesced. A late claim whose object the
      // sweep already collected is absorbed: the sweep pinned toFree
      // refcounts, and EndSweep skips entries whose object joined toFree.
      gc.NoteRcDeath();
      // Weak-clear before the deferred destroy: the drain frees later, and
      // the dying flag stops any upgrade from landing a unit in between.
      h->sweepGrace.fetch_or(kWeakDyingFlag, std::memory_order_acq_rel);
      WeakRegistry::ClearTarget(h);
      gc.DeferFree(h);
      return;
    }
    // Capture the destroying frame before the cascade: the free ring is tiny
    // and the ref ring rolls over under churn, so the dead-object bust must
    // always be able to name the frame that drove this rc to zero.
    gc.NoteRcDeath();
    gc.NoteRcDestroyFrame();
    // Weak-clear before the cascade: the dying flag plus the cleared nodes
    // make every concurrent upgrade decline under the shard lock, and the
    // upgrade's rc==0 check closes the pre-flag window (a get() holding the
    // shard lock either sees the flag, sees rc zero, or adds its unit while
    // this decrement still reads as a surviving one - all three orderings
    // leave the object either dead-and-unreferenced or alive-with-a-unit).
    h->sweepGrace.fetch_or(kWeakDyingFlag, std::memory_order_acq_rel);
    WeakRegistry::ClearTarget(h);
    if (!gc.FinalizeOrDefer(h)) {
      // Method-form __finalize: the whole cascade parks behind the finalize
      // queue's retained unit (running the ALang method inline here
      // dead-locked the frame-release ordering - the cascade frees the
      // object while a caller frame slot still holds it). The drain runs
      // the method and drops the queue's unit at the next mutator safe
      // point, and the ordinary cascade completes the destruction there.
      return;
    }
    gc.UnrefChildSlots(h);
    // No manual unlink here: FreeObject unlinks under the register mutex.
    // The old unlink-then-FreeObject pair double-unlinked - harmless
    // single-threaded (the second pass touched only the node's own stale
    // pointers) but corrupting once workers freed concurrently.
    gc.FreeObject(h);
    return;
  }
  if (GcHookClaimCandidateFloor(h, gc, prevRc)) {
    return;
  }
  // No post-decrement capture here: the candidate capture moved above the
  // fetch_sub (see the pre-decrement block), so no header touch survives on
  // a decrement this thread no longer owns a reference across. The
  // prevRc==2 floor above covers the buffered case exactly as before: the
  // candidate flag implies a live collector pin, so prevRc==2 with the flag
  // set always means "our reference plus the pin" - no concurrent
  // destroyer can exist, and the claim CAS consumes the pin's unit.
}

inline void GcUnref(GcHeader *h) { GcUnrefImpl(h, true); }

inline void GcUnrefNoCandidate(GcHeader *h) { GcUnrefImpl(h, false); }

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_UNREF_H__
