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

namespace {

// Data-release pipeline census (AL_GC_STATS token "sweep"): the standing
// observation window for the deferred-destroy drain - entries vs duplicate /
// swept / probe-skipped / freed outcomes. Local static copy: the drain
// census gates live in the translation units that consume them (this file
// and gc_deferred.cc).
bool DrDebugOn() {
  static const bool on = memdbg::GcStatsConfig().sweep;
  return on;
}

}  // namespace

void GcCollector::DeferFree(GcHeader *h) {
  std::lock_guard<std::mutex> lock(deferMutex_);
  deferredFrees_.push_back(DeferredFreeEntry{h, CandidateGenOf(h)});
}

bool GcCollector::HasDeferredDestroys() {
  std::lock_guard<std::mutex> lock(deferMutex_);
  return !deferredFrees_.empty();
}

// EndSweep's deferred-destroy drain sets this to the round's swept set: a
// deferred object's slot values may reference partners the sweep already
// freed this round (the value took grace/verdict and joined toFree while the
// owner's rc-destroy was claim-deferred). Unrefing freed memory is the
// dead-object bust family; the ref is moot anyway (the target's memory is
// gone), so the release degrades to clearing the slot.
// Definition for the collector-header declaration: EndSweep and the
// explicit collect's convergence passes own the drained-set lifetime.
thread_local const std::unordered_set<GcHeader *> *GcCollector::t_endSweepDeadSet = nullptr;

void GcCollector::DrainPipelinesToFixpoint() {
  // The consumed set accumulates across the passes: an entry whose shared
  // child was consumed by an earlier pass's cascade must still see it in
  // the dead-set during its own walk.
  drainConsumed_.clear();
  drainPipelineActive_ = true;
  for (int pass = 0; pass < kExplicitCollectDrainPasses; ++pass) {
    DrainPendingDataReleases();
    DrainDeferredDestroys();
    // The exit test covers the calling thread's detach batch as well: a
    // release or a destroy of this pass cascades into new data-child
    // detaches, which land in that batch and would otherwise wait for a
    // drain that never comes.
    if (!HasPendingDataReleases() && !HasDeferredDestroys()) {
      break;
    }
  }
  drainPipelineActive_ = false;
  GcCollector::t_endSweepDeadSet = nullptr;
  drainConsumed_.clear();
}

// Drain the deferred-destroy queue: entries whose refcount reached zero
// inside a sweep window. Split out of EndSweep so the explicit full collect
// can converge the pipeline within one call (a drained entry's own cascade
// defers the next link; the sweep-phase frees land here too). The caller
// sets t_endSweepDeadSet to the round's freed-member set first (EndSweep
// builds it from sweepBuffer_; Collect from its toFree buffer).
void GcCollector::DrainDeferredDestroys() {
  std::vector<DeferredFreeEntry> pending;
  {
    std::lock_guard<std::mutex> lock(deferMutex_);
    pending.swap(deferredFrees_);
  }
  // Drain deferred frees now that the sweep no longer iterates the
  // all-objects list. Each entry's refcount already reached zero; a pinned
  // entry (0x7FFFFFFF family) is skipped by the same zero-check the inline
  // path uses. An entry whose object joined THIS round's toFree is skipped
  // by pointer match before any refcount read: the sweep already ran the
  // cascade and freed it (the slot may even be reused by a published-later
  // allocation), so its memory must not be touched here. Parked all-objects
  // publications splice back after the drain, still inside the barrier
  // window - the walks are done and no mutator has woken yet.
  // O(1) membership probe for the drain's skip below: a linear find over
  // sweepBuffer_ per deferred entry burned quadratic time under threshold-1
  // churn (thousands of both) and stalled the barrier round past the
  // sysmon's safepoint budget.
  // The consumed set: absorb whatever freed-member set the caller installed
  // (EndSweep's sweep buffer, the explicit collect's toFree buffer, or the
  // fixpoint loop's accumulation from earlier passes), then keep consuming
  // into it. t_endSweepDeadSet points here for the whole drain, so
  // ReleaseChildSlot degrades to a slot clear for every member this drain
  // (or the sweep) already consumed - a later entry sharing such a child
  // would otherwise re-release consumed memory, the parallel-churn
  // double-release window.
  if (GcCollector::t_endSweepDeadSet != nullptr) {
    drainConsumed_.insert(GcCollector::t_endSweepDeadSet->begin(), GcCollector::t_endSweepDeadSet->end());
  }
  // The sweep's own freed members ride along: a caller that did not install
  // a set (or an explicit collect whose freed buffer lives elsewhere) still
  // protects its shared children through this seed.
  drainConsumed_.insert(sweepBuffer_.begin(), sweepBuffer_.end());
  GcCollector::t_endSweepDeadSet = &drainConsumed_;
  std::unordered_set<GcHeader *> &sweptSet = drainConsumed_;
  // Duplicate-defer suppression: the same header must never appear twice in
  // one drain (a resurrect-then-redefer sequence lands two entries; the first
  // frees the slot, the second would read poisoned memory). The deferred-
  // destroy ref guard in GcRefDeadProbe closes the resurrection itself; this
  // is the drain-side belt.
  std::unordered_set<GcHeader *> drainSeen;
  // Drain census (AL_GC_STATS token "sweep"): where the deferred-destroy entries
  // go. A healthy drain shows every entry landing in exactly one bucket;
  // entries skipped with rc != 0 (pinned/survived) are deferred-destroy survivors.
  const bool drainDebugOn = DrDebugOn();
  uint64_t dbgEntries = 0;
  uint64_t dbgDup = 0;
  uint64_t dbgSwept = 0;
  uint64_t dbgSweptAlive = 0;
  uint64_t dbgProbe = 0;
  uint64_t dbgRcNonZero = 0;
  uint64_t dbgFreed = 0;
  uint64_t dbgStale = 0;
  std::vector<DeferredFreeEntry> requeued;
  for (const auto &entry : pending) {
    GcHeader *h = entry.header;
    if (!drainSeen.insert(h).second) {
      ++dbgDup;
      continue;
    }
    ++dbgEntries;
    if (sweptSet.find(h) != sweptSet.end()) {
      // The set holds only the members THIS round's body freed: EndSweep
      // clears the buffer (below), and a round without a refill - drain-only,
      // diagnostic, conservatively dropped island - leaves it empty instead
      // of carrying the previous round's members. A slot freed by this
      // round's island/sweep loop carries a bumped generation, and reuse
      // preserves that bump (placement-new), so a matching generation names
      // a still-live object whose destroy must not be dropped: requeue it
      // for the next round's drain. Dropping it here used to strand the
      // object with its deferred-destroy flag forever, pinning everything it
      // referenced.
      if (memdbg::MemDebugOn() && slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
        ++dbgSwept;
        continue;
      }
      if (CandidateGenOf(h) != entry.gen) {
        ++dbgSwept;
        continue;
      }
      ++dbgSweptAlive;
      requeued.push_back(entry);
      continue;
    }
    // Stale-entry guard FIRST: an entry whose slot was already freed (poisoned
    // by whichever path ran its destroy first) must not be touched. The
    // generation read below lies in the poison-sealed [8..size) window, so
    // the shadow probe has to run before it - the same order the newborn
    // prune uses. The probe reads shadow bytes only, never the slot, so it is
    // safe on freed memory and costs nothing in release builds.
    if (memdbg::MemDebugOn() && slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
      ++dbgProbe;
      continue;
    }
    // Generation belt: the slot's generation was captured at defer time and
    // FreeObject bumps it on every free, so a mismatch means the object was
    // destroyed by another path between the defer and this drain (the slot
    // may even be reused by a later allocation) - its memory must not be
    // touched, and unlike the ASan shadow probe above this check works with
    // MemDebug off.
    if (CandidateGenOf(h) != entry.gen) {
      ++dbgStale;
      continue;
    }
    if (h->refcount.load(std::memory_order_relaxed) != 0) {
      ++dbgRcNonZero;
      continue;
    }
    // Native-handle finalizers run here exactly as before. A method-form
    // __finalize defers into the finalize queue instead: this entry's
    // attribute slots may name partners the round's sweep already freed,
    // so DeferSweepFinalize first clears exactly those slots (the same
    // degrade-to-clear discipline the UnrefChildSlots pass below gets from
    // t_endSweepDeadSet) and then parks the whole cascade behind a
    // retained unit - the drain runs the method at the next mutator safe
    // point, where user code may execute.
    if (DeferSweepFinalize(h, sweptSet)) {
      // Inline leg (native handle or no finalizer): the caller owns the
      // cascade, exactly like the pre-pipeline shape. The cascade may push
      // shared children whose rc hit zero onto the deferred queue; those
      // consumed children join the dead-set immediately, so a later entry
      // of this drain sharing the child degrades to clearing its slot.
      size_t deferredBefore = 0;
      {
        std::lock_guard<std::mutex> lock(deferMutex_);
        deferredBefore = deferredFrees_.size();
      }
      UnrefChildSlots(h);
      {
        std::lock_guard<std::mutex> lock(deferMutex_);
        for (size_t i = deferredBefore; i < deferredFrees_.size(); ++i) {
          sweptSet.insert(deferredFrees_[i].header);
        }
      }
      // No manual unlink: FreeObject unlinks under the register mutex (the
      // old unlink here double-unlinked with FreeObject's own).
      FreeObject(h);
      sweptSet.insert(h);
      ++dbgFreed;
    }
  }
  if (drainDebugOn) {
    std::fprintf(stderr,
                 "[DRAINDBG] entries=%llu dup=%llu swept=%llu sweptAlive=%llu probe=%llu rcNonZero=%llu freed=%llu "
                 "stale=%llu sweptSetSize=%zu\n",
                 (unsigned long long)dbgEntries, (unsigned long long)dbgDup, (unsigned long long)dbgSwept,
                 (unsigned long long)dbgSweptAlive, (unsigned long long)dbgProbe, (unsigned long long)dbgRcNonZero,
                 (unsigned long long)dbgFreed, (unsigned long long)dbgStale, sweptSet.size());
  }
  if (!requeued.empty()) {
    std::lock_guard<std::mutex> lock(deferMutex_);
    deferredFrees_.insert(deferredFrees_.end(), requeued.begin(), requeued.end());
  }
  // Under the fixpoint pipeline the consumed-set pointer stays installed
  // across passes; a direct drain call restores the old contract and
  // releases the set.
  if (!drainPipelineActive_) {
    GcCollector::t_endSweepDeadSet = nullptr;
    drainConsumed_.clear();
  }
}
void GcCollector::EndSweep() {
  {
    std::lock_guard<std::mutex> lock(deferMutex_);
    sweeping_.store(false, std::memory_order_release);
  }
  DrainDeferredDestroys();
  std::vector<GcHeader *> parked;
  {
    std::lock_guard<std::mutex> lock(pendingRegMutex_);
    parked.swap(pendingRegistrations_);
  }
  if (!parked.empty()) {
    std::lock_guard<std::mutex> lock(registerMutex_);
    for (auto *h : parked) {
      // Freed-entry skip WITHOUT touching the slot: an entry whose object
      // this round's drain (or the sweep) freed carries a poisoned slot -
      // the in-slot kPendingRegFlag read below would fault on it (the
      // drain UAP family; the drain's own erase only cleans the LIVE
      // pendingRegistrations_, not this pre-drain snapshot). MarkVerify-
      // LooksFreed probes the shadow first and the free-site canary second,
      // both without dereferencing live-slot semantics.
      if (slab().MarkVerifyLooksFreed(h)) {
        continue;
      }
      // A parked object whose destroy landed in this round's drain was
      // already freed (kPendingRegFlag cleared by FreeObject's skip path) -
      // splicing freed memory would poison the all-objects list.
      if ((h->sweepGrace.load(std::memory_order_relaxed) & kPendingRegFlag) == 0) {
        continue;
      }
      h->sweepGrace.fetch_and(~kPendingRegFlag, std::memory_order_relaxed);
      h->next = sentinel_.next;
      h->prev = &sentinel_;
      sentinel_.next->prev = h;
      sentinel_.next = h;
    }
  }
  // The drained-set snapshot must never outlive its round: the next round
  // rebuilds it from its own freed members only. A buffer left holding the
  // previous round's members turns every round without a refill (drain-only,
  // diagnostic, conservatively dropped island) into a wrongful permanent
  // skip for any deferred entry whose slot address matches a long-freed
  // member.
  sweepBuffer_.clear();
}

namespace {

// Release one child slot on the refcount destroy path: unref the child the
// slot owns (any GC-heap type - strings were hand-decremented here before,
// but object/iterator/coro children were silently leaked, leaving them
// reachable only at refcount>0 for the sweep to kill under their surviving
// holders) and clear the slot storage. Interned strings own no reference.
// Callable slots (function/graph/class) surface only their defining module
// through GcPtr: that back-pointer is weak - the module namespace stays
// rooted by moduleCache_ and GC tracing - so the slot owns no reference on
// it and must not unref it, or destroying any frame/attr holding a closure
// steals the module cache's pin and frees the namespace under its holders.
void ReleaseChildSlot(Slot &s) {
  const SlotType type = s.Type();
  if (type != SlotFunction && type != SlotGraph && type != SlotClass) {
    GcHeader *h = s.GcPtr();
    if (h != nullptr && !IsInterned(h) &&
        (GcCollector::t_endSweepDeadSet == nullptr ||
         GcCollector::t_endSweepDeadSet->find(h) == GcCollector::t_endSweepDeadSet->end())) {
      GcUnref(h);
    }
  }
  Slot::ReleaseAndClear(s);
}
}  // namespace

void GcCollector::NoteRcDestroyFrame() {
  // Same accessor RecordRefOp uses: the calling thread's executor top frame.
  // Threads outside a VM slice (native teardown, GC-only threads) record no
  // frame; the bust replay prints frame=native for those frees.
  VMExec *e = VM::CurrentThreadExec();
  if (e != nullptr && e->frameDepth_ > 0 && e->frame_ != nullptr) {
    memdbg::SetRecordFreeFrame(static_cast<uint32_t>(e->frame_->code), static_cast<uint32_t>(e->frame_->pc), true);
  } else {
    memdbg::SetRecordFreeFrame(0, 0, false);
  }
}

// Orphan side of the lockstep (see KeepDataChildrenAlive in gc_full.cc): the
// parent's child-clearing paths null the data-struct fields; drop the keep
// stamp so the orphaned struct collects on the next sweep instead of leaking
// forever. Self-linked children are this round's toFree members (memory
// valid, stamp irrelevant) - skip them.
void GcCollector::ResetDataChildGrace(GcHeader *child) {
  if (child == nullptr || child->prev == child || child->next == child) {
    return;
  }
  // Clear the keep stamp + grace counter, PRESERVING the flag bits: a
  // pending data-child release entry on the child must stay recognisable
  // for the drain's release ticket.
  child->sweepGrace.fetch_and(~(kSweepGraceCounterMask | kSweepKeepFlag), std::memory_order_relaxed);
}

void GcCollector::UnrefChildSlots(GcHeader *obj) {
  // Frameless callers (sweep pass, EndSweep drain, native teardown cascades)
  // stamp their entries with the collector site; frame-active callers keep
  // the frame identity (RecordRefOp prefers the frame stamp).
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::SweepRelease);
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      if (vm_ != nullptr) {
        vm_->UnregisterSyncPayload(o);
      }
      o->attrs.ForEach([](uint32_t key, Slot &val) { ReleaseChildSlot(val); });
      for (auto &v : o->flatAttrs) {
        ReleaseChildSlot(v);
      }
      // Schedule the data children's pin releases for the round drain
      // (DrainPendingDataReleases): the pins stay live until then, so
      // borrow windows over the children's buffers remain valid past the
      // parent's death - the lifetime model the orphan sweep always
      // provided. A child still pinned elsewhere (e.g. an iterator
      // container hold) outlives the release on its own refcount.
      auto &gc = GcCollector::instance();
      if (o->listData != nullptr) {
        gc.DeferDataChildRelease(reinterpret_cast<GcHeader *>(o->listData));
        o->listData = nullptr;
      }
      if (o->dictData != nullptr) {
        gc.DeferDataChildRelease(reinterpret_cast<GcHeader *>(o->dictData));
        o->dictData = nullptr;
      }
      if (o->setData != nullptr) {
        gc.DeferDataChildRelease(reinterpret_cast<GcHeader *>(o->setData));
        o->setData = nullptr;
      }
      if (o->generatorHf != nullptr) {
        GcUnref(reinterpret_cast<GcHeader *>(o->generatorHf));
        o->generatorHf = nullptr;
      }
      if (o->weakContainerData != nullptr) {
        delete o->weakContainerData;
        o->weakContainerData = nullptr;
      }
      if (o->waitData != nullptr) {
        delete o->waitData;
        o->waitData = nullptr;
      }
      if (o->mutexData != nullptr) {
        delete o->mutexData;
        o->mutexData = nullptr;
      }
      if (o->atomicData != nullptr) {
        delete o->atomicData;
        o->atomicData = nullptr;
      }
      if (o->chanData != nullptr) {
        delete o->chanData;
        o->chanData = nullptr;
      }
      if (o->scopeData != nullptr) {
        // Sweep-time release: drop the scope's child pins, then the payload.
        for (auto *hf : o->scopeData->children) {
          GcUnref(reinterpret_cast<GcHeader *>(hf));
        }
        delete o->scopeData;
        o->scopeData = nullptr;
      }
      if (o->weakData != nullptr) {
        // Unlink from the referent's registry list, then drop the payload.
        // No child release happens here: the payload holds no refcount unit
        // on the referent (that is the entire contract).
        WeakRegistry::Detach(o->weakData);
        delete o->weakData;
        o->weakData = nullptr;
      }
      break;
    }
    case GcType_List: {
      auto *list = reinterpret_cast<List *>(obj);
      if (list->observers != nullptr) {
        ReleaseChildSlot(list->observers->writeFn);
        ReleaseChildSlot(list->observers->readFn);
      }
      for (auto &e : list->elements) {
        ReleaseChildSlot(e);
      }
      break;
    }
    case GcType_Dict: {
      auto *d = reinterpret_cast<Dict *>(obj);
      if (d->observers != nullptr) {
        ReleaseChildSlot(d->observers->writeFn);
        ReleaseChildSlot(d->observers->readFn);
      }
      d->entries.ForEach([&](const Slot &key, Slot &value) {
        ReleaseChildSlot(const_cast<Slot &>(key));
        ReleaseChildSlot(value);
      });
      break;
    }
    case GcType_Set: {
      auto *st = reinterpret_cast<Set *>(obj);
      if (st->observers != nullptr) {
        ReleaseChildSlot(st->observers->writeFn);
        ReleaseChildSlot(st->observers->readFn);
      }
      for (const Slot &m : st->members) {
        ReleaseChildSlot(const_cast<Slot &>(m));
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      if (it->container != nullptr) {
        // Ownership contract (CreateIterator): the iterator pins its container
        // for every kind, so the rc destroy path releases that hold here.
        GcHeader *h = it->container;
        if (!IsInterned(h)) {
          GcUnref(h);
        }
      }
      if (it->ownerObj != nullptr) {
        // Same ownership contract for the object-level hold.
        GcHeader *oh = reinterpret_cast<GcHeader *>(it->ownerObj);
        if (!IsInterned(oh)) {
          GcUnref(oh);
        }
      }
      for (auto &s : it->slots) {
        ReleaseChildSlot(s);
      }
      it->container = nullptr;
      it->ownerObj = nullptr;
      break;
    }
    case GcType_String: {
      break;
    }
    case GcType_Bytes: {
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          ReleaseChildSlot(s);
        }
        for (auto &s : f.vars) {
          ReleaseChildSlot(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            ReleaseChildSlot(const_cast<Slot &>(s));
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            ReleaseChildSlot(sv);
          }
        }
        ReleaseChildSlot(f.traceLocalHook);
      }
      ReleaseChildSlot(hf->result);
      ReleaseChildSlot(hf->thrownValue);
      ReleaseChildSlot(hf->rawExceptionValue);
      break;
    }
    case GcType_ExceptionInfo: {
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::DecRefChildStrings(GcHeader *obj) {
  auto decRef = [](const Slot &s) {
    GcHeader *h = const_cast<Slot &>(s).GcPtr();
    if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
        h->refcount.load(std::memory_order_relaxed) > 0) {
      h->refcount.fetch_sub(1, std::memory_order_relaxed);
    }
  };
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      o->attrs.ForEach([&](uint32_t, Slot &val) { decRef(val); });
      for (auto &v : o->flatAttrs) {
        decRef(v);
      }
      // Do NOT recurse into listData/dictData/setData: those containers are
      // tracked as their own GC objects and are swept (and string-decremented)
      // independently in the same cycle when unreachable.
      break;
    }
    case GcType_List: {
      for (auto &e : reinterpret_cast<List *>(obj)->elements) {
        decRef(e);
      }
      break;
    }
    case GcType_Dict: {
      reinterpret_cast<Dict *>(obj)->entries.ForEach([&](const Slot &key, Slot &value) {
        decRef(key);
        decRef(value);
      });
      break;
    }
    case GcType_Set: {
      for (const Slot &m : reinterpret_cast<Set *>(obj)->members) {
        decRef(m);
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      if (it->container != nullptr) {
        GcHeader *h = it->container;
        if (h != nullptr && !IsInterned(h) && (h->type == GcType_String || h->type == GcType_Bytes) &&
            h->refcount.load(std::memory_order_relaxed) > 0) {
          h->refcount.fetch_sub(1, std::memory_order_relaxed);
        }
      }
      for (auto &s : it->slots) {
        decRef(s);
      }
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          decRef(s);
        }
        for (auto &s : f.vars) {
          decRef(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            decRef(s);
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            decRef(sv);
          }
        }
        decRef(f.traceLocalHook);
      }
      decRef(hf->result);
      decRef(hf->thrownValue);
      decRef(hf->rawExceptionValue);
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::ClearChildSlots(GcHeader *obj) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::SweepRelease);
  switch (obj->type) {
    case GcType_Object: {
      auto *o = reinterpret_cast<Object *>(obj);
      if (vm_ != nullptr) {
        vm_->UnregisterSyncPayload(o);
      }
      o->attrs.ForEach([](uint32_t key, Slot &val) { Slot::ReleaseAndClear(val); });
      for (auto &v : o->flatAttrs) {
        Slot::ReleaseAndClear(v);
      }
      ResetDataChildGrace(reinterpret_cast<GcHeader *>(o->listData));
      ResetDataChildGrace(reinterpret_cast<GcHeader *>(o->dictData));
      ResetDataChildGrace(reinterpret_cast<GcHeader *>(o->setData));
      o->listData = nullptr;
      o->dictData = nullptr;
      o->setData = nullptr;
      if (o->generatorHf != nullptr) {
        GcUnref(reinterpret_cast<GcHeader *>(o->generatorHf));
        o->generatorHf = nullptr;
      }
      if (o->weakContainerData != nullptr) {
        delete o->weakContainerData;
        o->weakContainerData = nullptr;
      }
      if (o->waitData != nullptr) {
        delete o->waitData;
        o->waitData = nullptr;
      }
      if (o->mutexData != nullptr) {
        delete o->mutexData;
        o->mutexData = nullptr;
      }
      if (o->atomicData != nullptr) {
        delete o->atomicData;
        o->atomicData = nullptr;
      }
      if (o->chanData != nullptr) {
        delete o->chanData;
        o->chanData = nullptr;
      }
      if (o->scopeData != nullptr) {
        // Pre-free clear: children are being swept; drop the scope's pins
        // without running child unref chains.
        for (auto *hf : o->scopeData->children) {
          GcUnref(reinterpret_cast<GcHeader *>(hf));
        }
        delete o->scopeData;
        o->scopeData = nullptr;
      }
      if (o->weakData != nullptr) {
        // Sweep-time release: unlink the registry node (no release - the
        // payload holds no unit) and drop the payload.
        WeakRegistry::Detach(o->weakData);
        delete o->weakData;
        o->weakData = nullptr;
      }
      break;
    }
    case GcType_List: {
      auto *list = reinterpret_cast<List *>(obj);
      if (list->observers != nullptr) {
        Slot::ReleaseAndClear(list->observers->writeFn);
        Slot::ReleaseAndClear(list->observers->readFn);
        delete list->observers;
        list->observers = nullptr;
      }
      for (auto &e : list->elements) {
        Slot::ReleaseAndClear(e);
      }
      break;
    }
    case GcType_Dict: {
      auto *d = reinterpret_cast<Dict *>(obj);
      if (d->observers != nullptr) {
        Slot::ReleaseAndClear(d->observers->writeFn);
        Slot::ReleaseAndClear(d->observers->readFn);
        delete d->observers;
        d->observers = nullptr;
      }
      d->entries.ForEach([](const Slot &key, Slot &value) {
        Slot::ReleaseAndClear(const_cast<Slot &>(key));
        Slot::ReleaseAndClear(value);
      });
      break;
    }
    case GcType_Set: {
      auto *st = reinterpret_cast<Set *>(obj);
      if (st->observers != nullptr) {
        Slot::ReleaseAndClear(st->observers->writeFn);
        Slot::ReleaseAndClear(st->observers->readFn);
        delete st->observers;
        st->observers = nullptr;
      }
      for (const Slot &m : st->members) {
        Slot::ReleaseAndClear(const_cast<Slot &>(m));
      }
      break;
    }
    case GcType_Iterator: {
      auto *it = reinterpret_cast<Iterator *>(obj);
      for (auto &s : it->slots) {
        Slot::ReleaseAndClear(s);
      }
      it->slots.clear();
      if (it->container != nullptr && !IsInterned(it->container)) {
        // Sweep-side release mirrors UnrefChildSlots: the iterator owned a
        // reference for every container kind, so the pre-free clear drops it
        // here. Refcounts of toFree members are pinned, so the unref cannot
        // cascade into a recursive free mid-sweep.
        GcUnref(it->container);
      }
      if (it->ownerObj != nullptr && !IsInterned(reinterpret_cast<GcHeader *>(it->ownerObj))) {
        // Sweep-side release of the object-level hold (same reason as above).
        GcUnref(reinterpret_cast<GcHeader *>(it->ownerObj));
      }
      it->container = nullptr;
      it->ownerObj = nullptr;
      break;
    }
    case GcType_String: {
      break;
    }
    case GcType_Bytes: {
      break;
    }
    case GcType_HeapFrame: {
      auto *hf = reinterpret_cast<HeapFrame *>(obj);
      for (auto &f : hf->stack) {
        for (auto &s : f.slots) {
          Slot::ReleaseAndClear(s);
        }
        for (auto &s : f.vars) {
          Slot::ReleaseAndClear(s);
        }
        if (f.names) {
          for (auto &[_, s] : *f.names) {
            Slot::ReleaseAndClear(const_cast<Slot &>(s));
          }
        }
        if (f.savedVars != nullptr) {
          for (auto &sv : *f.savedVars) {
            Slot::ReleaseAndClear(sv);
          }
        }
        Slot::ReleaseAndClear(f.traceLocalHook);
      }
      Slot::ReleaseAndClear(hf->result);
      Slot::ReleaseAndClear(hf->thrownValue);
      Slot::ReleaseAndClear(hf->rawExceptionValue);
      break;
    }
    case GcType_ExceptionInfo: {
      auto *ex = reinterpret_cast<ExceptionInfo *>(obj);
      Slot::ReleaseAndClear(ex->payload);
      break;
    }
    default: {
      break;
    }
  }
}

void GcCollector::RunNativeFinalizer(Object *o, const Slot &fnSlot) {
  auto *nf = fnSlot.GetNativeFunc();
  auto nativeFunc = reinterpret_cast<LangNativeFunc>(nf->func);
  auto *apiStruct = static_cast<LangModuleApi *>(nf->api);
  // nf->api is the module's SHARED api struct: parallel workers hold cached
  // shallow clones of it, and any thread may be entering a native call while
  // this finalizer runs. Never mutate the shared struct here - a worker's
  // next native call would observe heapFrame == nullptr or a stale
  // namespaceObj pointing at this dying object (UAF after the sweep frees
  // it). Run the finalizer on this thread's own clone and restore its
  // per-call fields afterwards so sequential finalizers stay isolated.
  auto *api = vm_->CloneApiForThread(apiStruct);
  auto *apiState = ModuleApiState::From(api);
  void *savedHeapFrame = apiState->heapFrame;
  void *savedResumeContext = apiState->resumeContext;
  void *savedNamespaceObj = apiState->receiver;
  apiState->heapFrame = nullptr;
  apiState->resumeContext = nullptr;
  apiState->receiver = o;
  LangSlot args[1];
  // GcGuard prevents a re-entrant sweep if the finalizer allocates GC
  // objects (OnAlloc fires Collect when gcDisableCount_ == 0), which
  // would corrupt the sweep iteration we are currently inside.
  GcGuard _g;
  try {
    nativeFunc(api, nf->data, args, 0);
  } catch (const Exception &ex) {
    apiState->heapFrame = savedHeapFrame;
    apiState->resumeContext = savedResumeContext;
    apiState->receiver = savedNamespaceObj;
    // SPEC: a finalizer's exception never escapes; destruction completes
    // and the script continues. Swallow with a diagnostic line, same as the
    // method-form drain - an escaping exception would skip the destroy
    // cascade's cleanup and leave the round/barrier state set (every
    // executor wedged at the barrier predicate, deferred releases never
    // drained).
    std::fprintf(stderr, "[FATAL] native finalizer failed: %s\n", ex.what());
  } catch (const std::exception &e) {
    apiState->heapFrame = savedHeapFrame;
    apiState->resumeContext = savedResumeContext;
    apiState->receiver = savedNamespaceObj;
    // A native finalizer can fire mid-sweep or during teardown, where no
    // ALang frame exists to receive an error and an escaping exception
    // would terminate the process. Report loudly and let the destroy
    // cascade continue: a failing destructor must not block reclamation.
    std::fprintf(stderr, "[FATAL] native finalizer failed: %s\n", e.what());
  } catch (...) {
    apiState->heapFrame = savedHeapFrame;
    apiState->resumeContext = savedResumeContext;
    apiState->receiver = savedNamespaceObj;
    std::fprintf(stderr, "[FATAL] native finalizer failed: unknown error\n");
  }
  apiState->heapFrame = savedHeapFrame;
  apiState->resumeContext = savedResumeContext;
  apiState->receiver = savedNamespaceObj;
}

void GcCollector::CallFinalizer(GcHeader *obj) {
  // Second net behind the GcUnref guard: a finalizer dispatch on memory the
  // slab already freed busts with the full forensics chain instead of
  // reading the dead object's attrs (the use-after-poison capture shape).
  if (memdbg::MemDebugOn() && slab_.AsanProbeRangePublic(reinterpret_cast<char *>(obj) + 8, sizeof(uint64_t))) {
    slab_.BustDeadUnrefPublic(obj, obj->refcount.load(std::memory_order_relaxed));
  }
  if (obj->type != GcType_Object) {
    return;
  }
  // Objects freed before SetVM binds the VM (a threshold trip during VM
  // construction - OnAlloc's Collect runs with vm_ == nullptr) have no name
  // interner and no native-module surface to finalize against.
  if (vm_ == nullptr) {
    return;
  }
  auto *o = reinterpret_cast<Object *>(obj);
  auto *found = o->attrs.Find(vm_->InternName("__finalize"));
  if (found != nullptr && found->Type() == SlotNativeFunc) {
    // One run per lifetime: the native finalizer may have run earlier on
    // this object (its resurrection cancelled that destroy); a later drop
    // or completion cascade destroys it without a second dispatch.
    if ((obj->sweepGrace.load(std::memory_order_relaxed) & kFinalizeRanFlag) == 0) {
      obj->sweepGrace.fetch_or(kFinalizeRanFlag, std::memory_order_acq_rel);
      RunNativeFinalizer(o, *found);
    }
  }
  // Native-data wrap bindings (the module API's Wrap entry) dispatch after
  // the object's own __finalize form. Each dispatch removes its binding, so
  // a binding runs exactly once no matter which destroy path reaches the
  // object first - this function is the one dispatch point the refcount-zero
  // path, the finalize-queue drain and VM teardown all route through.
  RunNativeWrapFinalizers(vm_, obj);
}

// ================== deferred method-finalize pipeline ==================

void GcCollector::EnqueueFinalizeEntry(GcHeader *h) {
  // Flag first, unit second: the flag is the dedup ticket (a concurrent
  // cascade cannot exist - the queue's unit is the only one left after the
  // destroying decrement - so ordering only guards the drain's own ticket
  // reads), the retained unit is what keeps the object and, through the
  // ordinary slot units, its whole attribute-reachable subgraph alive until
  // the drain runs. The unit goes through GcRef so the ref-recording
  // forensics see it exactly like every other retain (the drain's drop
  // unref is recorded too - the ledger stays balanced).
  h->sweepGrace.fetch_or(kPendingFinalizeFlag, std::memory_order_acq_rel);
  GcRef(h);
  {
    std::lock_guard<std::mutex> lock(finalizeMutex_);
    pendingFinalizes_.push_back(FinalizeEntry{h, CandidateGenOf(h)});
  }
  pendingFinalizeCount_.fetch_add(1, std::memory_order_release);
}

bool GcCollector::FinalizeOrDefer(GcHeader *obj) {
  // Only Object instances carry a user-visible __finalize slot; every other
  // type (and any pre-VM death) takes the native/no-op path unchanged.
  if (obj == nullptr || obj->type != GcType_Object || vm_ == nullptr) {
    CallFinalizer(obj);
    return true;
  }
  // Already queued (or its finalizer already ran at a drain and this is the
  // completion cascade): the flag owns the dispatch - one entry, one run,
  // and a recycled slot never inherits the ticket (FreeObject clears it).
  if ((obj->sweepGrace.load(std::memory_order_relaxed) & kPendingFinalizeFlag) != 0) {
    CallFinalizer(obj);
    if (obj->refcount.load(std::memory_order_relaxed) > 0) {
      // The completion-cascade finalizer (native form dispatched from the
      // drain's retained-unit drop) resurrected the object: cancel the
      // destroy like the inline path does - the next real drop owns the
      // full cascade and the ran flag keeps it from re-running.
      return false;
    }
    return true;
  }
  auto *o = reinterpret_cast<Object *>(obj);
  const uint32_t key = vm_->InternName("__finalize");
  // The object is exclusively owned here (the destroying decrement removed
  // the last real reference), so the lock-free resolution is safe and the
  // container lock must not be taken (cascades can run while a caller holds
  // it). One dynamic-attrs Find covers the two slot forms; the per-class
  // lazy cache keeps the no-finalizer shape at exactly that one Find (the
  // pre-pipeline CallFinalizer cost).
  const Slot *found = o->attrs.Find(key);
  if (found != nullptr && found->Type() == SlotNativeFunc) {
    if ((obj->sweepGrace.load(std::memory_order_relaxed) & kFinalizeRanFlag) != 0) {
      // Already ran once (a resurrection cancelled that destroy); the
      // object dies now without a second __finalize dispatch. Wrap bindings
      // still dispatch here - CallFinalizer is the single dispatch point.
      return RouteDestroyAfterFinalize(obj);
    }
    // Parallel runtime: a native finalizer runs module API calls (attr reads,
    // fd teardown) that take the container lock, and the destroying store
    // that dropped the last reference may hold the global-vars lock (module
    // attr writes). Running it inline inverts the fixed container-then-globals
    // order: this thread holds the global-vars lock and waits for the
    // container lock while a parallel worker holds the container lock inside
    // the method-dispatch path and waits for the global-vars lock - both
    // wedge until the watchdog aborts. Defer to the finalize drain, which
    // runs at mutator safe points with neither lock held; the drain's
    // completion cascade dispatches the native finalizer through
    // CallFinalizer below.
    if (vm_->ModuleAttrLocksEngaged()) {
      EnqueueFinalizeEntry(obj);
      return false;
    }
    obj->sweepGrace.fetch_or(kFinalizeRanFlag, std::memory_order_acq_rel);
    RunNativeFinalizer(o, *found);
    if (obj->refcount.load(std::memory_order_relaxed) > 0) {
      // The finalizer resurrected the object (Retain took a real
      // reference past zero): cancel the destroy - the next real drop owns
      // the full cascade, and the ran flag above keeps that drop from
      // re-running the finalizer. Same resurrection contract as the
      // method-form queue. The weak-dying flag was raised before the
      // finalizer ran; with the object alive again, drop it so NEW weak
      // references upgrade normally (the old ones stay cleared, matching
      // the mainstream resurrection semantics).
      obj->sweepGrace.fetch_and(~kWeakDyingFlag, std::memory_order_acq_rel);
      return false;
    }
    return RouteDestroyAfterFinalize(obj);
  }
  ssize_t codeIndex = -1;
  Object *module = nullptr;
  Upvalue **upvalues = nullptr;
  if ((found == nullptr || found->Type() != SlotFunction) &&
      vm_->ResolveFinalizer(o, key, codeIndex, module, upvalues) != 2) {
    // No finalizer anywhere: only the native-data wrap bindings may still
    // need a dispatch before the caller cascades straight through.
    return RouteDestroyAfterFinalize(obj);
  }
  // Method form: park the whole cascade (finalizer + child unrefs + free).
  // The earlier inline attempt dead-locked the frame-release ordering - the
  // cascade frees the object while a caller frame slot still holds it. The
  // drain completes the destruction at the next mutator safe point.
  EnqueueFinalizeEntry(obj);
  return false;
}

bool GcCollector::RouteDestroyAfterFinalize(GcHeader *obj) {
  if (vm_ == nullptr || (obj->sweepGrace.load(std::memory_order_relaxed) & kNativeWrapFlag) == 0) {
    // No VM surface or no wrap binding: the caller cascades straight
    // through (one relaxed load on the no-binding shape).
    return true;
  }
  if (vm_->ModuleAttrLocksEngaged()) {
    // Wrap finalizers call module API entries that take the container lock;
    // running them inline with the module attribute locks engaged inverts
    // the fixed container-then-globals lock order (the same hazard the
    // native __finalize form defers for). Park the destroy behind the
    // finalize drain: the drain's completion cascade re-enters through the
    // pending-flag branch and dispatches the bindings via CallFinalizer.
    EnqueueFinalizeEntry(obj);
    return false;
  }
  CallFinalizer(obj);
  if (obj->refcount.load(std::memory_order_relaxed) > 0) {
    // A wrap finalize resurrected the object (Retain took a real reference
    // past zero): cancel the destroy - the next real drop owns the full
    // cascade, and the dispatched bindings never run twice. The weak-dying
    // flag was raised before the destroy started; with the object alive
    // again, drop it so NEW weak references upgrade normally.
    obj->sweepGrace.fetch_and(~kWeakDyingFlag, std::memory_order_acq_rel);
    return false;
  }
  return true;
}

bool GcCollector::DeferSweepFinalize(GcHeader *obj, const std::unordered_set<GcHeader *> &dead) {
  if (obj == nullptr || obj->type != GcType_Object || vm_ == nullptr) {
    CallFinalizer(obj);
    return true;
  }
  if ((obj->sweepGrace.load(std::memory_order_relaxed) & kPendingFinalizeFlag) != 0) {
    CallFinalizer(obj);
    return true;
  }
  auto *o = reinterpret_cast<Object *>(obj);
  const uint32_t key = vm_->InternName("__finalize");
  const Slot *found = o->attrs.Find(key);
  if (found != nullptr && found->Type() == SlotNativeFunc) {
    if ((obj->sweepGrace.load(std::memory_order_relaxed) & kFinalizeRanFlag) != 0) {
      // Already ran once; wrap bindings still dispatch on this leg.
      if ((obj->sweepGrace.load(std::memory_order_relaxed) & kNativeWrapFlag) != 0) {
        CallFinalizer(obj);
        if (obj->refcount.load(std::memory_order_relaxed) > 0) {
          ClearDeadPartnerSlots(obj, dead);
          obj->sweepGrace.fetch_and(~kWeakDyingFlag, std::memory_order_acq_rel);
          return false;
        }
      }
      return true;
    }
    obj->sweepGrace.fetch_or(kFinalizeRanFlag, std::memory_order_acq_rel);
    RunNativeFinalizer(o, *found);
    if (obj->refcount.load(std::memory_order_relaxed) > 0) {
      // Resurrected during the sweep leg: clear the slots that name partners
      // this round already freed (the same rule the method-form queue
      // applies) and cancel the destroy - the next real drop owns the
      // cascade, and the ran flag prevents a second dispatch. The weak-dying
      // flag was raised before the destroy was claim-deferred; with the
      // object alive again, drop it so NEW weak references upgrade normally
      // (the old ones stay cleared, matching the mainstream resurrection
      // semantics) - the same clear the inline leg and the finalize-queue
      // drain apply on their revive paths.
      ClearDeadPartnerSlots(obj, dead);
      obj->sweepGrace.fetch_and(~kWeakDyingFlag, std::memory_order_acq_rel);
      return false;
    }
    // Wrap bindings still dispatch on this leg (CallFinalizer is the single
    // dispatch point); a binding that resurrects the object takes the same
    // revival treatment as the __finalize form above.
    CallFinalizer(obj);
    if (obj->refcount.load(std::memory_order_relaxed) > 0) {
      ClearDeadPartnerSlots(obj, dead);
      obj->sweepGrace.fetch_and(~kWeakDyingFlag, std::memory_order_acq_rel);
      return false;
    }
    return true;
  }
  ssize_t codeIndex = -1;
  Object *module = nullptr;
  Upvalue **upvalues = nullptr;
  if ((found == nullptr || found->Type() != SlotFunction) &&
      vm_->ResolveFinalizer(o, key, codeIndex, module, upvalues) != 2) {
    // No __finalize anywhere: only the native-data wrap bindings may still
    // need a dispatch before the sweep cascade frees the object. A binding
    // that resurrects the object takes the same revival treatment as the
    // __finalize form above.
    if ((obj->sweepGrace.load(std::memory_order_relaxed) & kNativeWrapFlag) != 0) {
      CallFinalizer(obj);
      if (obj->refcount.load(std::memory_order_relaxed) > 0) {
        ClearDeadPartnerSlots(obj, dead);
        obj->sweepGrace.fetch_and(~kWeakDyingFlag, std::memory_order_acq_rel);
        return false;
      }
    }
    return true;
  }
  // This entry's slots may name partners the round's sweep already freed
  // (mark-sweep condemnation overrides the slot units). Clear exactly those
  // slots before queueing so the queued method never reads a freed partner
  // and the completion cascade's UnrefChildSlots never unrefs one.
  ClearDeadPartnerSlots(obj, dead);
  EnqueueFinalizeEntry(obj);
  return false;
}

void GcCollector::ClearDeadPartnerSlots(GcHeader *obj, const std::unordered_set<GcHeader *> &dead) {
  auto *o = reinterpret_cast<Object *>(obj);
  // ReleaseChildSlot degrades to a clear for targets in the active dead set
  // and leaves live slots (and their units) untouched. The EndSweep drain
  // installs the round set for its whole loop; the full-mode extraction
  // calls this helper directly, so install the set around the walk here and
  // restore whatever was active before.
  const std::unordered_set<GcHeader *> *previous = GcCollector::t_endSweepDeadSet;
  GcCollector::t_endSweepDeadSet = &dead;
  o->attrs.ForEach([&dead, obj](uint32_t, Slot &val) {
    const SlotType t = val.Type();
    if (t == SlotFunction || t == SlotGraph || t == SlotClass) {
      return;
    }
    GcHeader *target = val.GcPtr();
    if (target != nullptr && target != obj && dead.find(target) != dead.end()) {
      ReleaseChildSlot(val);
    }
  });
  for (auto &v : o->flatAttrs) {
    const SlotType t = v.Type();
    if (t == SlotFunction || t == SlotGraph || t == SlotClass) {
      continue;
    }
    GcHeader *target = v.GcPtr();
    if (target != nullptr && target != obj && dead.find(target) != dead.end()) {
      ReleaseChildSlot(v);
    }
  }
  GcCollector::t_endSweepDeadSet = previous;
}

std::vector<GcHeader *> GcCollector::SnapshotPendingFinalizeRoots() {
  std::lock_guard<std::mutex> lock(finalizeMutex_);
  std::vector<GcHeader *> roots;
  roots.reserve(pendingFinalizes_.size() + inflightFinalizes_.size());
  for (const FinalizeEntry &e : pendingFinalizes_) {
    roots.push_back(e.header);
  }
  for (const FinalizeEntry &e : inflightFinalizes_) {
    roots.push_back(e.header);
  }
  return roots;
}

void GcCollector::DrainPendingFinalizes() {
  if (pendingFinalizeCount_.load(std::memory_order_acquire) == 0 || vm_ == nullptr || EmbedTeardown()) {
    return;
  }
  // Never run user code inside a barrier window: the round walks the heap
  // raw and a parked thread cannot receive a nested quorum join. The slice
  // entry that follows the round drains instead.
  if (SweepInProgress()) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(finalizeMutex_);
    // A finalizer body may reach a safe point that asks for another drain.
    // The active drain already owns the entries; re-entering would run user
    // code recursively over the same vector.
    if (finalizeDrainActive_) {
      return;
    }
    finalizeDrainActive_ = true;
    inflightFinalizes_.insert(inflightFinalizes_.end(), pendingFinalizes_.begin(), pendingFinalizes_.end());
    pendingFinalizes_.clear();
    pendingFinalizeCount_.store(0, std::memory_order_release);
  }
  struct DrainGuard {
    GcCollector *gc;
    ~DrainGuard() {
      std::lock_guard<std::mutex> lock(gc->finalizeMutex_);
      gc->inflightFinalizes_.clear();
      gc->finalizeDrainActive_ = false;
    }
  } drainGuard{this};

  while (true) {
    FinalizeEntry entry;
    {
      std::lock_guard<std::mutex> lock(finalizeMutex_);
      if (inflightFinalizes_.empty()) {
        break;
      }
      entry = inflightFinalizes_.back();
    }
    GcHeader *h = entry.header;
    // Stale-entry gate FIRST, before any header touch (the probes read
    // shadow/canary only, never live-slot semantics): a finalizer run
    // earlier in this same drain may have dropped the last real reference
    // of another queued object, whose cascade then freed it. Under a plain
    // release build the gate is inert and the flag ticket below carries the
    // discipline, exactly like the data-release drain.
    if (memdbg::MemDebugOn() || memdbg::DeadRefOn()) {
      uint64_t canary = 0;
      if (lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &canary) && slab().DeadRefCanaryHit(h, &canary)) {
        std::lock_guard<std::mutex> lock(finalizeMutex_);
        inflightFinalizes_.pop_back();
        continue;
      }
    }
    // ASan shadow probe before the generation read: an unreused freed slot
    // is poison-sealed from offset 8, and CandidateGenOf reads offset 10.
    if (memdbg::MemDebugOn() && slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
      std::lock_guard<std::mutex> lock(finalizeMutex_);
      inflightFinalizes_.pop_back();
      continue;
    }
    // Generation belt: the same retire rule the deferred-free drain applies.
    // A mismatch means the slot was freed (and possibly reused) after this
    // entry was queued; its retained unit was absorbed by that free.
    if (CandidateGenOf(h) != entry.gen) {
      std::lock_guard<std::mutex> lock(finalizeMutex_);
      inflightFinalizes_.pop_back();
      continue;
    }
    // Liveness ticket: FreeObject clears the flag, so a cleared flag names
    // an object that died outside this drain's ownership - skip it (the
    // unit it carried was absorbed by whatever freed it).
    if ((h->sweepGrace.load(std::memory_order_relaxed) & kPendingFinalizeFlag) == 0) {
      std::lock_guard<std::mutex> lock(finalizeMutex_);
      inflightFinalizes_.pop_back();
      continue;
    }
    auto *o = reinterpret_cast<Object *>(h);
    const uint32_t key = vm_->InternName("__finalize");
    ssize_t codeIndex = -1;
    Object *module = nullptr;
    Upvalue **upvalues = nullptr;
    if (vm_->ResolveFinalizer(o, key, codeIndex, module, upvalues) == 2) {
      // Method finalizers are user code on the finalize queue's object. A
      // collection started from inside the body (an allocation crossing the
      // threshold) would run the cycle verdict over the very object being
      // finalized; the queue's rc unit is not an external margin the trial
      // deletion honors. Defer rounds for the duration, the same discipline
      // the native-finalizer path uses.
      GcGuard finalizeGuard;
      try {
        vm_->RunMethodFinalizer(o, codeIndex, module, upvalues);
      } catch (const Exception &) {
        // SPEC: a finalizer's exception never escapes; destruction
        // completes and the script continues.
      } catch (const std::exception &e) {
        std::fprintf(stderr, "[FATAL] method finalizer failed: %s\n", e.what());
      } catch (...) {
        std::fprintf(stderr, "[FATAL] method finalizer failed: unknown error\n");
      }
    }
    // Retire the inflight root BEFORE the completion unref: a round cannot
    // run between these two operations, and the unref may free the object.
    {
      std::lock_guard<std::mutex> lock(finalizeMutex_);
      inflightFinalizes_.pop_back();
    }
    // Drop the queue's retained unit: the completion cascade runs
    // (FinalizeOrDefer sees the still-standing flag, skips the re-queue,
    // and the caller unrefs children and frees). NoCandidate - the drop is
    // collector bookkeeping, not a mutator decrement.
    GcUnrefNoCandidate(h);
    // A finalizer that resurrected the object leaves it alive past the
    // queue-unit drop: drop the weak-dying flag raised before the finalizer
    // ran, so NEW weak references upgrade again (the old ones stay cleared,
    // matching the mainstream resurrection semantics). A plain fetch_and is
    // enough: a concurrent upgrade that read the flag just before the clear
    // declines once - the object is alive, so every later upgrade lands.
    if (h->refcount.load(std::memory_order_relaxed) > 0) {
      h->sweepGrace.fetch_and(~kWeakDyingFlag, std::memory_order_acq_rel);
    }
  }
}

void GcCollector::QueueLiveMethodFinalizers() {
  if (vm_ == nullptr || EmbedTeardown()) {
    return;
  }
  const uint32_t key = vm_->InternName("__finalize");
  ForEachObject([&](GcHeader *h) {
    if (h->type != GcType_Object) {
      return;
    }
    if ((h->sweepGrace.load(std::memory_order_relaxed) & kPendingFinalizeFlag) != 0) {
      return;
    }
    ssize_t codeIndex = -1;
    Object *module = nullptr;
    Upvalue **upvalues = nullptr;
    if (vm_->ResolveFinalizer(reinterpret_cast<Object *>(h), key, codeIndex, module, upvalues) == 2) {
      EnqueueFinalizeEntry(h);
    }
  });
}

}  // namespace vm
}  // namespace lang
