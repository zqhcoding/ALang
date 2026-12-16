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

// gc_full.cc - the FORENSIC full mark-sweep collector (AL_GC_MODE=full).
//
// This file is strictly isolated from the production reclamation path:
//   - RC (GcRef/GcUnref, gc.h/gc.cc) is the default reclamation flow.
//   - AL_GC_MODE=rc (the default) downgrades every round to the drain-only
//     body; AL_GC_MODE=cycle adds the trial-deletion cycle collector
//     (gc_cycle.cc) over candidate objects.
// Everything here is the forensic global mark-sweep: GcMarkRoots root walk,
// transitive marking, the all-objects sweep with its grace / holder-island
// verdict machinery, and the mark-phase crash forensics. It exists for
// debugging and leak forensics (mem_suite leak verdicts, RC-bug hunts) and
// is selected at process start via AL_GC_MODE=full - the production round
// path never calls into this file.

#include "vm/vm.h"
#include "vm/gc_children.h"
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
#if !defined(_MSC_VER)
#include <execinfo.h>
#endif
#include <unordered_set>

namespace lang {
namespace vm {

// Grace-lockstep for the rc-0 data-struct children (called from SweepPhase):
// listData/dictData/setData are attached WITHOUT a GcRef (refcount 0 by
// design; the owning Object is their only lifetime), but the sweep's grace
// path protects only objects with a live refcount. An unmarked graced (or
// verdict-kept) parent therefore had its data struct swept out from under
// it; the dangling field then fed the next round's mark walk freed/reused
// memory (garbage entries buffers, misaligned child slots - the
// mark-phase SIGSEGV family). While the parent survives a sweep unmarked,
// stamp its data-struct children with the same keep verdict. The stamp
// self-clears when the child is marked again (the marked branch resets
// sweepGrace) and is dropped when the child-clearing paths orphan it, so
// the child dies within a round of its parent's real death.
void GcCollector::KeepDataChildrenAlive(GcHeader *parent) {
  if (parent->type != GcType_Object) {
    return;
  }
  auto *o = reinterpret_cast<Object *>(parent);
  GcHeader *children[3] = {
    reinterpret_cast<GcHeader *>(o->listData),
    reinterpret_cast<GcHeader *>(o->dictData),
    reinterpret_cast<GcHeader *>(o->setData),
  };
  for (GcHeader *child : children) {
    if (child == nullptr || child->marked.load(std::memory_order_relaxed)) {
      continue;
    }
    // Self-linked = already collected into this round's toFree set; the free
    // loop does not re-check grace, and touching late-walk members is
    // pointless (they are about to die regardless of any stamp).
    if (child->prev == child || child->next == child) {
      continue;
    }
    // Flag-preserving stamp (kSweepKeepFlag sits above every other flag): a
    // pending data-child release entry on the child must survive - the old
    // counter-value stamp synthesised kPendingPinFlag and its release entry
    // was eaten by the defer dedup, wedging the child's rc at 1 forever.
    child->sweepGrace.fetch_or(kSweepKeepFlag, std::memory_order_relaxed);
  }
}

// Same-round orphan collection: a parent joining toFree this round takes its
// stamped rc-0 data children with it NOW. With real data-struct refs this is
// a no-op (children carry the parent's pin), kept for FULL-mode ordering
// parity with the pre-cycle design.
//
// A data child carrying borrow pins (rc > 0: iterator holds, queued deferred
// releases) cannot join toFree - it must survive for its borrow windows. Its
// entry slots still own references into the dying island, though: the
// deferred release (the same round's drain, or a later round while further
// pins drain) unrefs those entries AFTER the island members were freed -
// GcUnref on freed memory (the stale-slot creator behind the FULL-mode
// sweep crash family: release builds cascade it through the RC path into
// the SlabAllocator::Free SEGV, ASan catches it as the next verdict walk's
// use-after-poison). Recorded in `survivingDataChildren`; SweepPhase releases
// their entries right after the pin pass, while every condemned target is
// pinned (the unref is absorbed - the member's own toFree processing owns
// the free) and entries into live objects relinquish their container unit.
static void CollectDataChildrenNow(GcHeader *parent, std::vector<GcHeader *> &toFree,
                                   std::vector<GcHeader *> &survivingDataChildren) {
  if (parent->type != GcType_Object) {
    return;
  }
  auto *o = reinterpret_cast<Object *>(parent);
  GcHeader *children[3] = {
    reinterpret_cast<GcHeader *>(o->listData),
    reinterpret_cast<GcHeader *>(o->dictData),
    reinterpret_cast<GcHeader *>(o->setData),
  };
  for (GcHeader *child : children) {
    if (child == nullptr || child->marked.load(std::memory_order_relaxed)) {
      continue;
    }
    if (child->prev == child || child->next == child) {
      continue;
    }
    if (child->refcount.load(std::memory_order_relaxed) != 0) {
      survivingDataChildren.push_back(child);
      continue;
    }
    // Clear the keep stamp + grace counter, PRESERVING the flag bits (a
    // pending-pin release entry must stay recognisable for the drain).
    child->sweepGrace.fetch_and(~(kSweepGraceCounterMask | kSweepKeepFlag), std::memory_order_relaxed);
    child->prev->next = child->next;
    child->next->prev = child->prev;
    child->prev = child;
    child->next = child;
    toFree.push_back(child);
  }
}

void GcCollector::SweepPhase() {
  // Collect unmarked objects, unlink them, then clear+free.
  // Must unlink before free because malloc releases memory immediately,
  // so accessing obj->prev/next after free would be use-after-free.
  // Must also clear ALL child slots before freeing ANY object, because
  // destructors call ~Slot which may GcUnref other objects being swept.
  //
  // GcStrings/GcBytes cannot form reference cycles, so refcount > 0 means
  // alive even when unmarked (e.g., held by C++ local variables invisible to
  // GcMarkRoots). Safely skip them.
  //
  // Use the reusable sweepBuffer_ member instead of a local std::vector
  // to avoid malloc/free churn on every sweep. Under ASan, freed buffers
  // go to the quarantine, inflating RSS linearly with sweep count.
  auto &toFree = sweepBuffer_;
  // Borrow-pinned data children of dying parents (see CollectDataChildrenNow):
  // they survive the round and must have their entry slots released after the
  // pin pass, while every condemned target is still pinned.
  std::vector<GcHeader *> survivingDataChildren;
  toFree.clear();
  sweepVerdictBuffer_.clear();
  // Grace-lockstep PRE-PASS: stamp the rc-0 data-struct children
  // (listData/dictData/setData) of every unmarked Object with a live
  // refcount BEFORE the collection walk. The walk frees unmarked rc==0
  // objects immediately, and a data child often sits EARLIER in the
  // all-objects list than its parent - without this pre-pass the child was
  // collected before the parent's grace/verdict branch could protect it,
  // leaving the surviving parent with a dangling field that the next mark
  // round walked into freed/reused memory (the mark-phase SIGSEGV family).
  // Order-independent by construction: every parent stamps before ANY child
  // is collected. The stamps self-clear on marking or orphaning.
  {
    GcHeader *cur = sentinel_.next;
    while (cur != &sentinel_) {
      if (!cur->marked.load(std::memory_order_relaxed) && cur->refcount.load(std::memory_order_relaxed) > 0) {
        KeepDataChildrenAlive(cur);
      }
      cur = cur->next;
    }
  }
  // Per-sweep budgets. The grace-expired island verdict no longer spends
  // full-heap scans from a fixed budget (the batch verdict below decides the
  // whole cohort from one reverse-edge pass) - the old 64-pass budget
  // exhausted after the first few victims of a large cohort and the
  // budget-exhausted victims were cached KeepAlive forever. Only the
  // rc-free-held probe budget remains.
  rcFreeHeldBudget_ = 32;
  // Forensic probe: sweep-live frees. An unmarked non-string object whose
  // refcount is still positive is either a reference cycle (legitimate -
  // mark-sweep exists to collect those) or a live holder invisible to the
  // mark roots (the stale-slot bug class: the sweep frees the object, the
  // holder's later slot op unrefs freed memory). Record every occurrence in
  // the memdbg sweep-live ring (replayed by dead-object busts) and echo the
  // first few of each round to stderr; classes that show up here right
  // before a [SLABDEAD] identify the premature sweep as the free path.
  // Echo cap: silent by default (capture sessions raise it via
  // AL_SWEEPLIVE_ECHO); the full per-round picture stays in the ring and
  // every dead-object bust replays it. The default-on echo flooded stderr
  // on debug/ASan builds for every rc>0 graced object under churn.
  static const int sweepLiveEchoCap = [] {
    const char *v = std::getenv("AL_SWEEPLIVE_ECHO");
    if (v == nullptr || *v == '\0') {
      return 0;
    }
    char *endp = nullptr;
    const long parsed = std::strtol(v, &endp, 10);
    if (endp == v || parsed < 0) {
      return 0;
    }
    return static_cast<int>(parsed);
  }();
  // Holder-island scan gate: the forensic holder walk (VM::SweepLiveScanIsland)
  // runs for the first few sweep-live victims of each round - it names the
  // exact untraced field or the C++-side holder that keeps a "dead" object
  // alive. Default follows the build type: on in ASan and debug builds
  // (bounded by sweepLiveScanCap per round and only while sweep-live victims
  // appear), off in release. AL_SWEEPLIVE_SCAN=0/1 overrides.
  static const bool sweepLiveScanOn = [] {
    const char *v = std::getenv("AL_SWEEPLIVE_SCAN");
    if (v != nullptr && v[0] != '\0') {
      return v[0] != '0';
    }
    return memdbg::MemDebugOn();
  }();
  static const int sweepLiveScanCap = 8;
  int sweepLiveLogged = 0;
  // Process-lifetime scan budget on top of the per-round cap: a
  // non-converging keep verdict re-enters this sweep every round, and the
  // forensic island scan (a whole-heap walk per node) re-ran for every
  // round's first victims - hundreds of scans plus a stderr flood dominated
  // the round's wall clock. The first scans carry the attribution value;
  // later rounds re-scan the same islands, so the budget is lifetime.
  static int sweepLiveScanTotal = 0;
  // Verdict-collect emit budget: same capture-session knob as the sweep-live
  // echo (AL_SWEEPLIVE_ECHO); silent by default, ring always keeps entries.
  uint64_t verdictEmitBudget = static_cast<uint64_t>(sweepLiveEchoCap);
  int verdictScanCount = 0;
  // Independent budget for the per-victim ref-history stderr emit (see the
  // emit site below): decremented per emission so the emit closes after the
  // cap regardless of the echo counter's own gating.
  uint64_t victimEmitBudget = static_cast<uint64_t>(sweepLiveEchoCap);
  // Per-branch walk census (AL_GC_STATS token "sweep"): where the unmarked
  // walk's population goes each round. This surface isolated the sweep-grace
  // accumulation leak (verdict queue growth with all counted outcomes at
  // zero pointed straight at the silent cached-keep skip), and it is the
  // standing observation window for the deferred-destroy drain family.
  static const bool sweepDebugOn = memdbg::GcStatsConfig().sweep;
  uint64_t dbgClaimedSkips = 0;
  uint64_t dbgGrace01 = 0;
  uint64_t dbgGrace12 = 0;
  uint64_t dbgVerdictParked = 0;
  uint64_t dbgMarked = 0;
  uint64_t dbgOrphanKeep = 0;
  uint64_t dbgCollected = 0;
  uint64_t dbgOutRc0 = 0;
  uint64_t dbgOutCached = 0;
  uint64_t dbgOutAmbig = 0;
  uint64_t dbgOutDeferred = 0;
  uint64_t dbgOutKeep = 0;
  uint64_t dbgOutCollect = 0;
  sweepScanExtra_ = &toFree;
  GcHeader *cur = sentinel_.next;
  // Watchdog progress tick: the sweep's C++ region has no slice cadence
  // checks, so the sysmon heartbeat goes stale for the whole collect. Tick
  // the collector progress counter every 1024 walked objects (and in the
  // free loop / mark drain below) - movement separates a healthy long
  // collect from a wedged one (see sysmon's collect budget).
  uint64_t walkTicks = 0;
  while (cur != &sentinel_) {
    ++walkTicks;
    if ((walkTicks & 1023) == 0) {
      collectProgress_.fetch_add(1, std::memory_order_relaxed);
    }
    GcHeader *next = cur->next;
    if (!cur->marked.load(std::memory_order_relaxed)) {
      if (IsInterned(cur) || (cur->type == GcType_String && cur->refcount.load(std::memory_order_relaxed) > 0) ||
          (cur->type == GcType_Bytes && cur->refcount.load(std::memory_order_relaxed) > 0)) {
        cur->marked.store(false, std::memory_order_relaxed);
      } else {
        // Acquire load: a rc==0 read synchronizes with the claiming
        // fetch_sub (acq_rel) of a cross-thread destroy, so the claim flag
        // it published before the sub is visible here.
        const uint64_t rc = cur->refcount.load(std::memory_order_acquire);
        if (rc == 0 && (cur->sweepGrace.load(std::memory_order_acquire) & kDestroyDeferredFlag) != 0) {
          // A cross-thread destroy already claimed this object (GcUnref
          // deferred it into EndSweep). Leave it linked; EndSweep runs the
          // cascade and the unlink/free. Collecting it here would double-
          // destroy it.
          ++dbgClaimedSkips;
          cur = next;
          continue;
        }
        // Sweep-live census on the FIRST grace entry only: a graced object
        // re-arrives here for up to two more rounds, and re-echoing it every
        // round would flood the capture without new information. The counter
        // mask plus the keep flag: a keep-stamped object has a zero counter
        // but must not re-enter the first-grace census every round.
        const bool firstSweepLive =
          rc > 0 && (cur->sweepGrace.load(std::memory_order_relaxed) & (kSweepGraceCounterMask | kSweepKeepFlag)) == 0;
        if (memdbg::MemDebugOn() && firstSweepLive) {
          // Bounded per round: the ordinal counts every first-grace victim
          // whether or not the echo budget lets it print, so the island scan
          // below engages its sweepLiveScanCap even when AL_SWEEPLIVE_ECHO is
          // unset (an unbounded scan per victim made MemDebug churn runs take
          // minutes inside the forensic scans alone).
          const bool echoVisible = sweepLiveLogged < sweepLiveEchoCap;
          const char *cls = "?";
          if (cur->type == GcType_Object) {
            cls = reinterpret_cast<Object *>(cur)->className.c_str();
          } else if (cur->type == GcType_HeapFrame) {
            cls = "HeapFrame";
          } else if (cur->type == GcType_Iterator) {
            cls = "Iterator";
          } else if (cur->type == GcType_List) {
            cls = "List";
          } else if (cur->type == GcType_Dict) {
            cls = "Dict";
          } else if (cur->type == GcType_Set) {
            cls = "Set";
          }
          memdbg::RecordSweepLive(reinterpret_cast<uint64_t>(cur), rc, cls);
          ++sweepLiveLogged;
          if (echoVisible) {
            if (sweepLiveLogged == 1) {
#if defined(__APPLE__)
              // Slide once per echo batch: the echoed ref histories carry
              // runtime caller addresses that nm/atos need it to resolve.
              std::fprintf(stderr, "[SWEEPLIVE] image slide: 0x%llx\n",
                           (unsigned long long)_dyld_get_image_vmaddr_slide(0));
#endif
              std::fprintf(stderr, "[SWEEPLIVE] echo batch start (cap=%llu)\n", (unsigned long long)sweepLiveEchoCap);
            }
            std::fprintf(stderr, "[SWEEPLIVE] obj=%p type=%d cls=%s count=%llu\n", reinterpret_cast<void *>(cur),
                         static_cast<int>(cur->type), cls, (unsigned long long)rc);
          }
          if (sweepLiveScanOn && sweepLiveLogged <= sweepLiveScanCap && sweepLiveScanTotal < sweepLiveScanCap &&
              vm_ != nullptr) {
            sweepLiveScanTotal += 1;
            // Memory is still intact (frees happen below); the scan is
            // read-only and the heap is quiesced at the safepoint barrier.
            // 1-based victim ordinal (sweepLiveLogged counts every first-grace
            // victim; the first passes 1) - the raw C++-memory attribution
            // gate inside the island scan keys on the ordinal being 1.
            vm_->sweepLiveLogged_ = sweepLiveLogged;
            vm_->SweepLiveScanIsland(cur);
          }
          // Acquisition stamp: the ref ring tail for this node shows WHO
          // took the surviving reference (native handout vs VM frame) - the
          // holder the mark walk could not see. Ref-rec gated, and capped to
          // the echo budget: objects oscillating between marked and
          // unmarked across rounds re-enter first grace every round, so an
          // uncapped emit floods stderr (~30K lines/s through the pty on
          // long-lived apps) and dominates the sweep. The ring keeps every
          // entry regardless - a dead-object bust replays the full history
          // from the ring, not from this echo. Capture sessions that need
          // the live emit raise AL_SWEEPLIVE_ECHO.
          if (memdbg::RefRecOn() && victimEmitBudget > 0) {
            --victimEmitBudget;
            memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(cur));
          }
        }
        // Sweep grace: keep an unmarked object with a live refcount for two
        // more rounds before collecting it. The roots-invisible holder seen
        // in the field churn is transient (released within a round or two);
        // true RC cycles keep failing the grace and are collected on the
        // third unmarked round. Collecting immediately freed objects under
        // live C++ holders - the premature-sweep UAF family.
        if (rc > 0 && (cur->sweepGrace.load(std::memory_order_relaxed) & kSweepGraceCounterMask) < 2) {
          if ((cur->sweepGrace.load(std::memory_order_relaxed) & kSweepGraceCounterMask) == 0) {
            ++dbgGrace01;
          } else {
            ++dbgGrace12;
          }
          cur->sweepGrace.fetch_add(1, std::memory_order_relaxed);
          KeepDataChildrenAlive(cur);
          ++roundAcc_.gracedCount;
          cur = next;
          continue;
        }
        if (rc > 0) {
          // Grace expired with the refcount still positive. Two shapes share
          // this state: a true RC cycle (every holder sits inside the unmarked
          // island - collectable) and a live holder invisible to the mark
          // roots (C++ memory - freeing here is the premature-sweep UAF
          // family). Park the object; the holder-island verdict after the
          // walk decides. It stays heap-linked and rc-managed until then.
          sweepVerdictBuffer_.push_back(cur);
          ++dbgVerdictParked;
          cur = next;
          continue;
        }
        // Orphaned-keep check: a data struct stamped by a still-kept parent
        // (KeepDataChildrenAlive) survives here. The stamp clears when the
        // child is marked again or when the parent's child-clearing paths
        // orphan it, so an unmarked rc==0 object WITHOUT the stamp is a true
        // orphan/cycle and still collects.
        if ((cur->sweepGrace.load(std::memory_order_relaxed) & kSweepKeepFlag) != 0) {
          ++dbgOrphanKeep;
          cur = next;
          continue;
        }
        cur->prev->next = cur->next;
        cur->next->prev = cur->prev;
        cur->prev = cur;
        cur->next = cur;
        toFree.push_back(cur);
        ++roundAcc_.freedRcZero;
        ++dbgCollected;
        CollectDataChildrenNow(cur, toFree, survivingDataChildren);
      }
    } else {
      // Marks stay set after this walk: the grace-expired verdict pass below
      // needs the round's mark state to distinguish a mark-edge holder from a
      // cycle partner. The next mark round clears them first thing
      // (ClearAllMarks).
      // Flag-preserving reset: clear the grace counter and the keep stamp
      // only. The old store(0) also wiped kPendingPinFlag /
      // kPendingRegFlag / kModuleNsFlag - a marked object carrying a pending
      // data-child release lost its drain ticket (the release entry then
      // skipped forever) and a module namespace lost its structural-anchor
      // flag for the next unmarked window.
      cur->sweepGrace.fetch_and(~(kSweepGraceCounterMask | kSweepKeepFlag), std::memory_order_relaxed);
      ++dbgMarked;
    }
    cur = next;
  }
  // Grace-expired verdict pass: decide the whole parked cohort with the
  // round's marks intact and the full toFree set visible (sweepScanExtra_).
  // One reverse-edge pass decides every victim (SweepBatchIslandVerdicts):
  //   - CycleCollectable: the island closes entirely under unmarked GC
  //     holders that all expired grace this round - a true RC cycle whose
  //     members die together, joins toFree;
  //   - KeepAlive (PROVEN: a marked holder, or a holder-less node whose
  //     reference lives in C++ memory): stays heap-linked, cached with
  //     kSweepGraceKeep - the proof does not expire, only the rc path frees
  //     the object the round its real holder releases it;
  //   - Ambiguous (the reverse-edge build overflowed) and Deferred (the
  //     island's closure still reaches a member that has not expired grace):
  //     stay heap-linked and NOT cached - the verdict retries next round.
  //     The old budget exhaustion also kept victims but CACHED them, so
  //     every cohort larger than the budget leaked permanently; an uncached
  //     retry makes a missed round recoverable instead.
  std::vector<VM::SweepVerdict> verdicts;
  if (!sweepVerdictBuffer_.empty()) {
    if (vm_ != nullptr) {
      vm_->SweepBatchIslandVerdicts(sweepVerdictBuffer_, verdicts);
    } else {
      verdicts.assign(sweepVerdictBuffer_.size(), VM::SweepVerdict::Ambiguous);
    }
  }
  size_t vi = 0;
  for (auto *v : sweepVerdictBuffer_) {
    if (v->refcount.load(std::memory_order_relaxed) == 0) {
      v->prev->next = v->next;
      v->next->prev = v->prev;
      v->prev = v;
      v->next = v;
      toFree.push_back(v);
      ++roundAcc_.freedRcZero;
      ++dbgOutRc0;
      ++vi;
      continue;
    }
    if ((v->sweepGrace.load(std::memory_order_relaxed) & kSweepKeepFlag) != 0) {
      ++dbgOutCached;
      ++vi;
      continue;  // cached KeepAlive verdict from an earlier round
    }
    const VM::SweepVerdict verdict = verdicts[vi++];
    if (verdict == VM::SweepVerdict::Ambiguous || verdict == VM::SweepVerdict::Deferred) {
      // Not proven, not cached: the same victim re-enters the verdict pass
      // next round (grace stays >= 2), where the batch retries. Deferred
      // additionally marks a grace-cohort split (the island's closure still
      // reaches a member that has not expired grace) - condemning now would
      // strand the surviving member with a slot into freed memory, so the
      // component waits for its cohorts to park or mark.
      if (verdict == VM::SweepVerdict::Deferred) {
        ++dbgOutDeferred;
      } else {
        ++dbgOutAmbig;
      }
      ++roundAcc_.verdictAmbiguous;
      continue;
    }
    if (verdict == VM::SweepVerdict::KeepAlive) {
      // Flag-preserving stamp: a pending data-child release entry queued on
      // this object must survive so the drain can release the deferred pin
      // (the old counter-value stamp ate the entry and wedged rc at 1).
      v->sweepGrace.fetch_or(kSweepKeepFlag, std::memory_order_relaxed);
      KeepDataChildrenAlive(v);
      ++roundAcc_.keptAliveCount;
      ++dbgOutKeep;
      if (memdbg::MemDebugOn()) {
        const char *cls = "?";
        if (v->type == GcType_Object) {
          cls = reinterpret_cast<Object *>(v)->className.c_str();
        }
        std::fprintf(stderr,
                     "[SWEEPKEEP] obj=%p type=%d cls=%s rc=%llu kept: holder island rooted outside the mark roots\n",
                     reinterpret_cast<void *>(v), static_cast<int>(v->type), cls,
                     (unsigned long long)v->refcount.load(std::memory_order_relaxed));
      }
      continue;
    }
    // Verdict-collect forensics: an rc>0 object the island verdict condemns
    // had a holder the mark roots never reached - exactly the premature-free
    // family. Emit its ref-history ring BEFORE the free: the ring tail names
    // the last holder (a frame slot the mark missed, or an undeclared native
    // handout), and the registered-stamp byte at header offset 9 says whether
    // that holder declared itself to the collector.
    if (memdbg::RefRecOn() && verdictEmitBudget > 0) {
      --verdictEmitBudget;
      const char *cls = "?";
      if (v->type == GcType_Object) {
        cls = reinterpret_cast<Object *>(v)->className.c_str();
      } else if (v->type == GcType_HeapFrame) {
        cls = "HeapFrame";
      } else if (v->type == GcType_Iterator) {
        cls = "Iterator";
      } else if (v->type == GcType_List) {
        cls = "List";
      } else if (v->type == GcType_Dict) {
        cls = "Dict";
      } else if (v->type == GcType_Set) {
        cls = "Set";
      }
      const uint8_t *vbytes = reinterpret_cast<const uint8_t *>(v);
      std::fprintf(stderr, "[VERDICT-COLLECT] obj=%p type=%d cls=%s rc=%llu stamp=0x%02x grace=%llu\n",
                   reinterpret_cast<void *>(v), static_cast<int>(v->type), cls,
                   (unsigned long long)v->refcount.load(std::memory_order_relaxed), vbytes[9],
                   (unsigned long long)(v->sweepGrace.load(std::memory_order_relaxed) & kSweepGraceCounterMask));
      memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(v));
      // Holder-island scan at the verdict moment: the condemned object had a
      // live holder the mark roots never reached. The scan names it (exec
      // frame + slot index, upvalue, or the GC-object holder chain with
      // marked flags) - the exact gap to close.
      if (sweepLiveScanOn && verdictScanCount < sweepLiveScanCap && vm_ != nullptr) {
        ++verdictScanCount;
        // sweepLiveLogged_ stays 0: the raw C++-memory pass (allowRawScan)
        // reads malloc regions ASan may have poisoned - it belongs to the
        // first-grace capture path. The verdict scan only needs the traced
        // surfaces (exec frames, upvalues, GC-object frontier).
        vm_->SweepLiveScanIsland(v);
      }
    }
    v->prev->next = v->next;
    v->next->prev = v->prev;
    v->prev = v;
    v->next = v;
    toFree.push_back(v);
    ++roundAcc_.freedRcPositive;
    ++dbgOutCollect;
    CollectDataChildrenNow(v, toFree, survivingDataChildren);
  }
  sweepVerdictBuffer_.clear();
  sweepScanExtra_ = nullptr;
  if (sweepDebugOn) {
    std::fprintf(
      stderr,
      "[SWEEPDBG] claimed=%llu grace01=%llu grace12=%llu verdictQ=%llu marked=%llu orphanKeep=%llu "
      "collected=%llu | verdictOut rc0=%llu cachedKeep=%llu ambig=%llu deferred=%llu keep=%llu collect=%llu\n",
      (unsigned long long)dbgClaimedSkips, (unsigned long long)dbgGrace01, (unsigned long long)dbgGrace12,
      (unsigned long long)dbgVerdictParked, (unsigned long long)dbgMarked, (unsigned long long)dbgOrphanKeep,
      (unsigned long long)dbgCollected, (unsigned long long)dbgOutRc0, (unsigned long long)dbgOutCached,
      (unsigned long long)dbgOutAmbig, (unsigned long long)dbgOutDeferred, (unsigned long long)dbgOutKeep,
      (unsigned long long)dbgOutCollect);
  }
  // Third pass: collect strings/bytes whose refcount dropped to 0 above.
  // GcStrings/GcBytes hold no GC-managed children, so a single extra pass
  // suffices (no cascading re-collection is required). A claimed object
  // (cross-thread destroy deferred into EndSweep) is left to that drain.
  cur = sentinel_.next;
  while (cur != &sentinel_) {
    GcHeader *next = cur->next;
    if ((cur->type == GcType_String || cur->type == GcType_Bytes) && !IsInterned(cur) &&
        cur->refcount.load(std::memory_order_acquire) == 0 &&
        (cur->sweepGrace.load(std::memory_order_acquire) & kDestroyDeferredFlag) == 0) {
      cur->prev->next = cur->next;
      cur->next->prev = cur->prev;
      cur->prev = cur;
      cur->next = cur;
      toFree.push_back(cur);
      ++roundAcc_.freedRcZero;
    }
    cur = next;
  }
  // Objects already parked in the finalize queue are owned by that queue's
  // retained unit. They can still be named as sweep candidates in cycle
  // mode (the automatic trial-deletion round does not consult the mark
  // roots); freeing one here would leave the queue holding a dead slot.
  // Pull them out before the pin pass and leave their refcount untouched.
  std::vector<GcHeader *> alreadyQueued;
  for (auto it = toFree.begin(); it != toFree.end();) {
    GcHeader *h = *it;
    if (h->type == GcType_Object && (h->sweepGrace.load(std::memory_order_relaxed) & kPendingFinalizeFlag) != 0) {
      alreadyQueued.push_back(h);
      it = toFree.erase(it);
      continue;
    }
    ++it;
  }
  // Pin all objects' refcounts before calling finalizers. A finalizer may modify
  // attributes, dropping the last RC reference to another object already in toFree.
  // Without pinning, GcUnref would recursively FreeObject that object, and the
  // subsequent UnrefChildSlots/FreeObject passes would operate on freed memory.
  for (auto *obj : toFree) {
    obj->refcount.store(0x7FFFFFFF, std::memory_order_relaxed);
  }
  // Method-form __finalize members cannot run their ALang method inside the
  // barrier round: extract them from the pass and park the whole cascade
  // behind the finalize queue's retained unit. The extraction runs AFTER the
  // pin pass: the members carry the sweep pin while their dead partner slots
  // are cleared below, so no GcUnref can drive a partner to zero and free it
  // ahead of the toFree pass. Their remaining attribute slots keep the live
  // children alive through the ordinary slot units; the drain runs the method
  // at the next mutator safe point.
  std::vector<GcHeader *> finalizeMembers;
  if (vm_ != nullptr) {
    const uint32_t finalizeKey = vm_->InternName("__finalize");
    for (auto it = toFree.begin(); it != toFree.end();) {
      GcHeader *h = *it;
      if (h->type == GcType_Object && (h->sweepGrace.load(std::memory_order_relaxed) & kPendingFinalizeFlag) == 0) {
        ssize_t codeIndex = -1;
        Object *module = nullptr;
        Upvalue **upvalues = nullptr;
        if (vm_->ResolveFinalizer(reinterpret_cast<Object *>(h), finalizeKey, codeIndex, module, upvalues) == 2) {
          finalizeMembers.push_back(h);
          it = toFree.erase(it);
          continue;
        }
      }
      ++it;
    }
  }
  // A member's slots may name partners this round condemns even though the
  // partner's refcount stayed positive: the sweep verdict overrides the slot
  // units. Clear exactly those slots before queueing. Leaving them would let
  // the drained method read a freed object and let the completion cascade
  // unref a freed slot (the dead-object bust). The EndSweep queue face
  // applies the same rule through DeferSweepFinalize.
  if (!finalizeMembers.empty() || !alreadyQueued.empty()) {
    std::unordered_set<GcHeader *> deadPartners(toFree.begin(), toFree.end());
    for (GcHeader *h : finalizeMembers) {
      ClearDeadPartnerSlots(h, deadPartners);
    }
    for (GcHeader *h : alreadyQueued) {
      ClearDeadPartnerSlots(h, deadPartners);
    }
  }
  // Release the borrow-pinned data children's entry slots NOW, while every
  // toFree member carries its sweep pin: entries into condemned members unref
  // against the pin (absorbed - the member's own toFree processing owns the
  // free), entries into live objects relinquish their container unit. The
  // surviving child keeps its buffer for the borrow windows; its later death
  // (the deferred-release drain or the rc path) walks void slots instead of
  // unreffing freed island members (the stale-slot creator - see
  // CollectDataChildrenNow). The release runs here rather than at discovery
  // time (the main walk / verdict consumption) because before the pin pass a
  // GcUnref could drive a toFree member to rc 0 and free it through the rc
  // path ahead of its own toFree processing.
  for (auto *child : survivingDataChildren) {
    UnrefChildSlots(child);
  }
  survivingDataChildren.clear();
  // Call __finalize on objects with native C heap resources before clearing slots.
  // This frees native resources (e.g., FsContext for file objects) while the Object's
  // attrs are still intact so the finalizer can read __ctx pointers.
  for (auto *obj : toFree) {
    CallFinalizer(obj);
  }

  // Release every swept object's child pins (the same ReleaseChildSlot walk
  // the rc destroy path uses: GcUnref each GC child, then clear the slot).
  // The sweep was ref-neutral here (ClearChildSlots) on the assumption that
  // swept children are swept independently - but a child that is NOT in
  // toFree (graced, verdict-kept, or marked) keeps the dead parent's pin
  // forever: its refcount never reaches zero, the rc path never destroys it,
  // its native resources (FsContext etc.) leak and its finalizer never runs.
  // With the pins released, such a child dies through the normal rc path the
  // round its last real holder goes away. Cross-thread destroys racing this
  // pass defer into EndSweep (the round-active claim), and toFree members
  // absorb the unrefs through their pinned refcounts.
  for (auto *obj : toFree) {
    UnrefChildSlots(obj);
  }
  // Reap upvalues whose refcount reached 0 during the slot-clearing cascade
  // ABOVE (a condemned member's slots released closures; ~CallableExt
  // released their upvalues). A dead upvalue's heapValue still holds a real
  // unit on an island member about to be freed - releasing it here, while
  // every member carries its sweep pin, absorbs the unref and empties the
  // slot BEFORE FreeObject; left to a later reap it would GcUnref freed
  // memory. No new dead upvalues can appear mid-loop: the barrier parks all
  // mutators and the release cascades defer destroys to EndSweep.
  if (vm_ != nullptr) {
    vm_->ReapDeadUpvalues();
  }
  // Now safely free all objects (destructors won't call GcUnref on already-freed objects).
  // The free-path tag attributes these frees to the sweep in the memdbg
  // recent-frees ring, so a dead-object bust can tell a sweep-driven free
  // (mark-roots gap) from a refcount-driven one (arithmetic bug).
  memdbg::SetRecordFreePath(1);
  // Clear the destroying-frame stamp: sweep frees have no single mutator
  // frame, and a stamp left by an earlier rc destroy on this thread would
  // mislabel them.
  memdbg::SetRecordFreeFrame(0, 0, false);
  uint64_t freeTicks = 0;
  for (auto *obj : toFree) {
    ++freeTicks;
    if ((freeTicks & 1023) == 0) {
      collectProgress_.fetch_add(1, std::memory_order_relaxed);
    }
    FreeObject(obj);
  }
  memdbg::SetRecordFreePath(0);
  // Park the extracted method-finalize members: normalize the absorbed sweep
  // pin down to the queue's own retained unit, then enqueue. All mutators
  // are parked inside the barrier, so the transient zero between the store
  // and the enqueue's increment has no observers. The verdict bookkeeping
  // the round consumed (grace cohorts, cached keep stamps) resets too - the
  // member is alive again under the queue's unit, and a stale grace debt
  // would re-enter the next round's verdict pass as a permanent Ambiguous.
  for (GcHeader *h : finalizeMembers) {
    h->refcount.store(0, std::memory_order_relaxed);
    // Also clear a residual deferred-destroy ticket: the queue now owns the
    // member's one unit, and GcRef's dead-reference probe treats
    // (rc==0 && kDestroyDeferredFlag) as a resurrect attempt. The birth pin
    // is cleared for the same ownership reason: cycle-mode newborns carry a
    // registry entry whose prune would otherwise release a pin unit that the
    // normalization above already discarded, driving the queued member to
    // zero and freeing it under the finalize queue.
    h->sweepGrace.fetch_and(
      ~(kSweepGraceCounterMask | kSweepKeepFlag | kDestroyDeferredFlag | kBirthPinFlag | kCandidateFlag),
      std::memory_order_relaxed);
    EnqueueFinalizeEntry(h);
  }
  lastSweepFreed_ = toFree.size();
  roundAcc_.freedTotal = toFree.size();
}
// Forensic scanner: deliberately reads freed (poison-sealed) slab slots to
// find raw pointer copies of a sweep-live victim, so the ASan shadow must

}  // namespace vm
}  // namespace lang
