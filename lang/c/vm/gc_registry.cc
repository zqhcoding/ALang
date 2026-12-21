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

#include "vm/vm.h"
#include "vm/gc.h"
#include "vm/crash_dump.h"
#include "common/logger.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include <unordered_set>

namespace lang {
namespace vm {

void GcCollector::FreeObject(GcHeader *obj) {
  // Weak-clear choke point: every free path funnels here. The destroy path
  // in GcUnrefImpl already set the dying flag and cleared before its
  // cascade, but the collector-driven frees (island members, sweep victims)
  // die with rc>0 and never ran that hook - set the flag and clear their
  // weak referers here so no get() can observe freed memory. Idempotent for
  // the destroy path (the shard lookup returns an empty entry).
  if ((obj->sweepGrace.load(std::memory_order_relaxed) & kWeakDyingFlag) == 0) {
    obj->sweepGrace.fetch_or(kWeakDyingFlag, std::memory_order_acq_rel);
    WeakRegistry::ClearTarget(obj);
  }
  // Ledger reset: recs are keyed by address, so a freed node's counters must
  // not bleed into the next object allocated at the same address.
  memdbg::ClearNodeLedger(reinterpret_cast<uint64_t>(obj));
  // Double-free entry probe (AL_DEAD_REF): FreeObject's flag cleanup runs
  // BEFORE the free-site canary paint, so a second FreeObject on an already-
  // freed slot flips a canary bit and blinds the [SLABDBL] check downstream.
  // Bust HERE, on the first canary read, with both frees' attribution.
  if (memdbg::DeadRefOn()) {
    uint64_t canary = 0;
    if (GcCollector::instance().slab().DeadRefCanaryHitFast(obj, &canary)) {
      std::fprintf(stderr, "[SLABDBL2] double FreeObject: obj=%p type=%d\n", (void *)obj, (int)obj->type);
      std::fflush(stderr);
      *(volatile int *)0 = 0;
    }
  }
  // RC-free-held probe (forensic, AL_RC_FREE_HELD=1): the refcount path just
  // decided this object is dead, yet a live frame slot may still reference
  // it - the premature-free family. A hit names the exact frame and slot
  // whose holder the mark roots missed (or whose ref was consumed twice).
  // Gated on SweepInProgress: the frame-stack walk reads OTHER executors'
  // stacks, which is only safe when every thread is parked at the barrier
  // (EndSweep's deferred-destroy drain runs there; mutator-thread frees
  // skip the probe and rely on the trap/REFREC evidence instead).
  if (rcFreeHeldProbeOn_ && vm_ != nullptr && rcFreeHeldBudget_ > 0 && obj->type == GcType_Object &&
      SweepInProgress()) {
    --rcFreeHeldBudget_;
    vm_->ScanExecFramesForPtr(obj);
  }
  // Weak-registry probe (forensic, AL_RAWHOLDER_PROBE=1): a destroy the RC path
  // decided is final must not be referenced by any raw-pointer registry.
  // try_lock per registry keeps destroys fired from inside a registry
  // critical section (prune/detach paths) deadlock-free - they skip.
  if (weakHolderProbeOn_ && weakHolderProbeBudget_ > 0 && !EmbedTeardown() && vm_ != nullptr) {
    --weakHolderProbeBudget_;
    vm_->ScanWeakRegistriesForPtr(obj);
  }
  // Unlink under the register mutex: GcNew splices run on any worker, and an
  // unguarded unlink racing a splice corrupts the all-objects list (cycles
  // that hang the next mark phase's ClearAllMarks walk). The destructor may
  // cascade GcUnref->FreeObject on children - each takes the mutex for its
  // own unlink, so no recursion on this mutex occurs here.
  //
  // Parked-registration guard (kPendingRegFlag): an object allocated mid-
  // sweep is not on the all-objects list yet - its prev/next are stale slab
  // memory, and a same-round destroy (deferred into EndSweep's drain, which
  // runs BEFORE the pending splice) reached here with a null/garbage prev:
  // the unlink wrote through null+0x18 (the downstream crash family).
  // Skip the unlink; EndSweep's splice skips the dead entry by the same
  // cleared flag.
  if ((obj->sweepGrace.fetch_and(~kPendingRegFlag, std::memory_order_acq_rel) & kPendingRegFlag) != 0) {
    // Parked and freed before publication: nothing to unlink. ERASE the
    // pending entry here - EndSweep's splice loop cannot consult the in-slot
    // flag after this free (the slot returns to the slab poisoned, and the
    // flag read itself faulted on it - the use-after-poison family), so the
    // registration list must not carry the dead pointer past this point.
    std::lock_guard<std::mutex> lock(pendingRegMutex_);
    for (auto it = pendingRegistrations_.begin(); it != pendingRegistrations_.end(); ++it) {
      if (*it == obj) {
        pendingRegistrations_.erase(it);
        break;
      }
    }
  } else {
    std::lock_guard<std::mutex> lock(registerMutex_);
    obj->prev->next = obj->next;
    obj->next->prev = obj->prev;
  }
  liveCount_.fetch_sub(1, std::memory_order_relaxed);
  if (obj->type < GcType_Count) {
    liveByType_[static_cast<size_t>(obj->type)].fetch_sub(1, std::memory_order_relaxed);
  }
  // Per-class counter (see classCounterId on Object): the increment happened
  // at the instance-creation stamp site, so the pair stays symmetric. Only
  // classified objects (id != 0) participate; the read must precede the
  // destructor below.
  if (obj->type == GcType_Object) {
    const uint32_t clsId = reinterpret_cast<Object *>(obj)->classCounterId;
    if (clsId != 0) {
      ReleaseClassLive(clsId);
    }
  }
  // Allocation-site bookkeeping: the per-object map erases here so its size
  // tracks the live set (no-op in the off tier).
  EraseAllocSite(obj);
  // Candidate/pending-pin flag cleanup: a freed object's buffer entries are
  // recognized as dead at round time by these cleared flags (see
  // BufferCandidate / DeferDataChildRelease / FinalizeOrDefer - a finalize
  // drain entry whose object died in the same drain's cascades is skipped
  // by the same cleared-ticket discipline).
  if ((obj->sweepGrace.load(std::memory_order_relaxed) &
       (kCandidateFlag | kPendingPinFlag | kPendingFinalizeFlag | kFinalizeRanFlag | kNativeWrapFlag)) != 0) {
    obj->sweepGrace.fetch_and(
      ~(kCandidateFlag | kPendingPinFlag | kPendingFinalizeFlag | kFinalizeRanFlag | kNativeWrapFlag),
      std::memory_order_relaxed);
  }
  // The weak bits must not leak into the slot's next occupant: a recycled
  // header inheriting the dying flag would make every upgrade against the
  // new object decline forever.
  obj->sweepGrace.fetch_and(~(kWeakDyingFlag | kWeakReferedBit), std::memory_order_relaxed);

  size_t size = 0;
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      size = sizeof(Object);
      o->~Object();
      break;
    }
    case GcType_List: {
      auto *a = reinterpret_cast<List *>(obj);
      size = sizeof(List);
      a->~List();
      break;
    }
    case GcType_Dict: {
      auto *d = reinterpret_cast<Dict *>(obj);
      size = sizeof(Dict);
      d->~Dict();
      break;
    }
    case GcType_Set: {
      auto *s = reinterpret_cast<Set *>(obj);
      size = sizeof(Set);
      s->~Set();
      break;
    }
    case GcType_String: {
      auto *gs = reinterpret_cast<GcString *>(obj);
      size = sizeof(GcString);
      gs->~GcString();
      break;
    }
    case GcType_Bytes: {
      auto *gb = reinterpret_cast<GcBytes *>(obj);
      size = sizeof(GcBytes);
      gb->~GcBytes();
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      size = sizeof(HeapFrame);
      hf->~HeapFrame();
      break;
    }
    case GcType_ExceptionInfo: {
      auto *ex = reinterpret_cast<ExceptionInfo *>(obj);
      size = sizeof(ExceptionInfo);
      ex->~ExceptionInfo();
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      size = sizeof(Iterator);
      it->~Iterator();
      break;
    }
    default: {
      return;
    }
  }
  // Candidate-entry generation bump: a buffered entry must never be
  // confused with this slot's next occupant at round time (the round
  // compares entry generation vs header generation - see CandidateGenOf).
  // Must precede the slab return: once the slot is allocatable it may be
  // reused and re-stamped. The padding survives placement-new, so the bump
  // persists until this slot is freed again.
  {
    uint16_t gen;
    std::memcpy(&gen, reinterpret_cast<const uint8_t *>(obj) + 10, sizeof(gen));
    gen = static_cast<uint16_t>(gen + 1);
    std::memcpy(reinterpret_cast<uint8_t *>(obj) + 10, &gen, sizeof(gen));
  }
  slab_.Free(obj, size);
}

}  // namespace vm
}  // namespace lang
