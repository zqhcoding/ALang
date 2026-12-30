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

// gc_cycle.cc - the PRODUCTION cycle collector (trial deletion over the
// candidate buffer).
//
// Division of labor (the restored design):
//   - RC (GcRef/GcUnref, gc.h) is the reclamation main path: every acyclic
//     garbage object dies eagerly at its last unref, cascading through
//     UnrefChildSlots.
//   - This collector ONLY reclaims refcount-positive islands: objects whose
//     remaining references all sit inside a dead cycle. Candidates are the
//     objects whose refcount was decremented WITHOUT reaching zero (the
//     classic purple condition - a cycle member always experiences such a
//     decrement when its last external reference dies). It NEVER frees an
//     object whose refcount is positive at scan time, so the mark-sweep
//     premature-free defense machinery (grace, holder-island verdict,
//     KeepAlive caches) has no role here: a missed cycle is a recoverable
//     leak retried next round, never a use-after-free.
//
// Algorithm (per round, barrier-quiesced inside BeginSweep..EndSweep):
//   1. Prune newborns (see PruneNewborns in gc.cc).
//   2. Snapshot the candidate buffer, dropping entries whose object died
//      (kCandidateFlag cleared by FreeObject) or predates a teardown epoch.
//   3. BFS from the candidates over the SHARED per-type child traversal
//      (gc_children.h - the same enumeration the forensic mark uses), with
//      one edge classification: an edge is counted into the child's
//      "internal" refcount only when the parent holds a real GcRef AND the
//      reference is owned by graph memory. Edges held by C++ owners (open
//      upvalues, shared callables, weak module back-pointers) are traversed
//      but never counted - under-counting keeps a doubtful island alive,
//      over-counting would free a live object.
//   4. Liveness fixpoint: a node is externally alive when
//      rc - internalEdges > 0; aliveness propagates along edges (an alive
//      node's outgoing edges stop counting as internal for their targets).
//   5. The island is the non-alive remainder. Its members are re-pinned,
//      finalizers run, child slots are released, dead upvalues are reaped
//      (their captured-Slot unrefs land on pinned members harmlessly), and
//      the members are freed. The island set is published into sweepBuffer_
//      so EndSweep's deferred-destroy drain skips it.
//
// Concurrency: every non-GcGuard thread is parked at the quorum. A
// GcGuard-region mutator (native call) may still ref/unref - the island is
// freed only after an rc-snapshot recheck, and any mismatch drops the whole
// island for the round (a leak retried later, never a premature free).

#include "vm/vm.h"
#include "vm/gc.h"
#include "vm/gc_children.h"
#include "vm/gc_root_walk.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <unordered_set>
#include <vector>

namespace lang {
namespace vm {

namespace {

int64_t SteadyNowMsCycle() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
    .count();
}

// Per-round scan state lives in GcCollector's round-local flat table
// (CycleSlot: rc snapshot, internal edge count, alive verdict) plus the
// child arena (per-node counted-edge lists for the propagation fixpoint).
// The previous design materialized an unordered_map node plus a children
// vector per visited object - two heap allocations per node dominated the
// round's cost (the profile's operator[]/rehash/operator-new frames). The
// scan algorithm is unchanged; only the containers are round-local and
// reused.

// Root-anchor census sink: direct root naming. Every root Slot/Header whose
// target can appear in the visited set (not interned, not a module
// namespace) enters the pointer set; the fixpoint overrides the arithmetic
// for named nodes. Callable slots are skipped: a closure is C++ memory whose
// upvalue captures hold real refcount units the math already sees as
// external margin. Runs barrier-quiesced (same window as the FULL mark's
// GcMarkRoots - the scheduler lock is released around the round body).
//
// HeapFrame exception - one bounded hop into the frame's own slot surfaces:
// in the parallel runtime ALang locals live in HeapFrame slots (the entry
// coroutine, parked coroutines and suspended generators execute as
// HeapFrames; the C++ frame stacks hold only native re-entry state), so a
// C++-root-named HeapFrame's slots ARE the root's contents - the locals the
// mark walk covers through the frame's transitive marking. Deeper objects
// keep the rc-math + propagation coverage (an edge between two GC objects
// always carries a real unit).
struct CensusRootSink {
  using RootSlot = lang::vm::Slot;  // the member named Slot shadows the type
  std::unordered_set<GcHeader *> &roots;
  VM *vm;
  bool Name(GcHeader *h) {
    if (h == nullptr || IsInterned(h) || (h->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
      return false;
    }
    roots.insert(h);
    return true;
  }
  void Slot(const RootSlot &s) {
    const SlotType st = s.Type();
    if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
      return;
    }
    Name(s.GcPtr());
  }
  void Header(GcHeader *h) {
    if (!Name(h)) {
      return;
    }
    if (h->type == GcType_HeapFrame && vm != nullptr) {
      ForEachGcChild(vm, h, [this](const RootSlot &s) { Slot(s); }, [this](GcHeader *ch, bool) { Name(ch); });
    }
  }
  // Closure root rule: captured values are not roots by themselves. An
  // upvalue's unit shows up in the target's rc as external margin while the
  // owning structure lives, so the arithmetic cannot kill it while the
  // holder exists; when the holder dies (closure released, upvalue reaped)
  // the unit disappears with it. The census therefore ignores all three
  // closure hooks - naming captured values here would pin unreachable
  // closures' captures forever and hide the closure-cycle residuals the
  // island verdict must see.
  void Upvalue(struct Upvalue *uv) {}
  void Cell(struct Upvalue *uv) {}
  void Callable(CallableExt *ext) {}
};

}  // namespace

size_t GcCollector::CycleHash(GcHeader *h) {
  uint64_t v = reinterpret_cast<uintptr_t>(h) >> 3;
  v *= 0x9E3779B97F4A7C15ull;
  return static_cast<size_t>(v >> 32);
}

// Drop all round state: reset the occupied buckets (or grow the table when
// wantEntries exceeds the previous high-water mark) and clear the arena.
void GcCollector::CycleTableReset(size_t wantEntries) {
  cycleChildren_.clear();
  size_t want = wantEntries * 2 + 64;
  size_t cap = 64;
  while (cap < want) {
    cap <<= 1;
  }
  if (cycleTable_.size() < cap) {
    cycleTable_.assign(cap, CycleSlot{});
    cycleUsed_.clear();
    return;
  }
  for (uint32_t idx : cycleUsed_) {
    cycleTable_[idx] = CycleSlot{};
  }
  cycleUsed_.clear();
}

void GcCollector::GrowCycleTable() {
  std::vector<CycleSlot> old;
  old.swap(cycleTable_);
  std::vector<uint32_t> oldUsed;
  oldUsed.swap(cycleUsed_);
  cycleTable_.assign(old.size() * 2, CycleSlot{});
  const size_t mask = cycleTable_.size() - 1;
  // Rehash in cycleUsed_ insertion order: every slot's usedPos ordinal
  // (its position in that vector) must survive the growth unchanged, since
  // arena entries and pending entries name nodes through it.
  for (uint32_t oldIdx : oldUsed) {
    CycleSlot s = old[oldIdx];
    size_t idx = CycleHash(s.h) & mask;
    while (cycleTable_[idx].h != nullptr) {
      idx = (idx + 1) & mask;
    }
    s.usedPos = static_cast<uint32_t>(cycleUsed_.size());
    cycleTable_[idx] = s;
    cycleUsed_.push_back(static_cast<uint32_t>(idx));
  }
}

// Probe-and-insert; grows (rehash) when the 0.7 load factor is exceeded.
// Any CycleSlot reference held by the caller is invalidated across an
// emplace (the table vector moves on growth) - call sites that must touch
// a slot after more visits go through the stable usedPos handle
// {cycleUsed_[usedPos]} instead of holding the reference.
GcCollector::CycleSlot &GcCollector::CycleSlotEmplace(GcHeader *h, bool *fresh) {
  const size_t mask = cycleTable_.size() - 1;
  size_t idx = CycleHash(h) & mask;
  while (cycleTable_[idx].h != nullptr) {
    if (cycleTable_[idx].h == h) {
      if (fresh != nullptr) {
        *fresh = false;
      }
      return cycleTable_[idx];
    }
    idx = (idx + 1) & mask;
  }
  if ((cycleUsed_.size() + 1) * 10 > cycleTable_.size() * 7) {
    GrowCycleTable();
    return CycleSlotEmplace(h, fresh);
  }
  if (fresh != nullptr) {
    *fresh = true;
  }
  CycleSlot &s = cycleTable_[idx];
  s.h = h;
  s.usedPos = static_cast<uint32_t>(cycleUsed_.size());
  cycleUsed_.push_back(static_cast<uint32_t>(idx));
  return s;
}

// Shared cycle-round plumbing (head): accounting reset + the deferred
// data-child drain + trapped-page release + newborn prune. Both the automatic
// round (candidate-buffer seeds) and the explicit round (root-mark seeds) run
// this before their seed walk; the trial-deletion ALGORITHM itself lives in
// RunTrialDeletion - this is only the round preamble. The prune is skipped in
// the full mode (no newborn net: objects are born at rc==0), which matters
// only for an explicit cycle collect under a full-mode process.
void GcCollector::CycleRoundHead() {
  roundAcc_ = memdbg::GcRoundAccounting{};
  roundAcc_.kind = 0;
  roundAcc_.rootsMs = pendingRootsMs_.exchange(0, std::memory_order_relaxed);
  const int64_t pruneStart = SteadyNowMsCycle();
  // Retired container buffers return to the slab here - the FULL-mode Collect
  // always drained this list, and the production round must too: without it
  // the deferred list grows without bound under churn, every retired buffer's
  // slots stay off the freelists, and the allocator carves fresh slab pages
  // for allocations the freelist could have served (the fs_finalize 89k-page
  // burst). Same quiesced-heap contract as Collect's drain.
  slab_.DrainDeferredFrees();
  DrainPendingDataReleases();
  // ASan builds run the slab in trap mode (TrapOn: quarantine instead of
  // thread-cache return), so EVERY free between rounds parks its slot in the
  // quarantine and every allocation carves a fresh page - the pages return
  // to circulation ONLY in ReleaseTrappedPages, which Collect and
  // DrainOnlyRound call every round. Without it here the cycle gate's ASan
  // runs grow slab pages without bound (fs_finalize: 53k pages for a 24-slot
  // live set). Same quiesced-heap contract as the drain above.
  slab_.ReleaseTrappedPages();
  if (Mode() != GcMode::kFull) {
    PruneNewborns();
  }
  roundAcc_.pruneMs = SteadyNowMsCycle() - pruneStart;
}

// Shared cycle-round plumbing (tail): total time, the crash-dump round ring
// push, and the stats sample.
void GcCollector::CycleRoundTail(int64_t roundStart) {
  roundAcc_.totalMs = SteadyNowMsCycle() - roundStart;
  memdbg::RecordGcRound(roundAcc_, 0, slab_.PageCount());
  if (GcStatsOn()) {
    EmitStatsTrace();
  }
  EmitClassWatch();
  EmitGrowthAlarm();
}

void GcCollector::CycleRound() {
  const int64_t roundStart = SteadyNowMsCycle();
  CycleRoundHead();

  // ---- 2. Candidate snapshot ----
  std::vector<CandidateEntry> snapshot;
  {
    std::lock_guard<std::mutex> lock(candidateMutex_);
    // Slice the buffer: this round walks at most kCycleCandidateSlicePerRound
    // candidates; the rest stay queued (pins held, flags set) and the
    // scheduler requests paced continuation rounds for them. One ordinary
    // container drop can purple tens of thousands of adopted members at
    // once - an unbounded snapshot turned that into a single unbounded
    // stop-the-world closure walk.
    size_t take = candidateDeque_.size();
    if (take > kCycleCandidateSlicePerRound) {
      take = kCycleCandidateSlicePerRound;
    }
    snapshot.assign(candidateDeque_.begin(), candidateDeque_.begin() + static_cast<std::ptrdiff_t>(take));
    candidateDeque_.erase(candidateDeque_.begin(), candidateDeque_.begin() + static_cast<std::ptrdiff_t>(take));
    candidatePending_.store(candidateDeque_.size(), std::memory_order_relaxed);
  }
  const uint64_t epoch = newbornEpoch_.load(std::memory_order_relaxed);

  // ---- 3. Trial deletion over the slice ----
  // The core (seed validation + BFS closure + census/fixpoint + island verdict +
  // reclamation + snapshot-pin release) lives in RunTrialDeletion and is shared
  // with the explicit collect's root-mark seed path.
  RunTrialDeletion(snapshot, epoch, roundStart);

  CycleRoundTail(roundStart);
}

// The explicit collect's cycle round (gc.collect("cycle") in any process
// mode): the same plumbing, but the seed set comes from a root-mark walk -
// GcMarkRoots (which clears the marks itself, traces the interned pool and
// drains the deferred mark stack) - and every UNMARKED heap object becomes a
// trial seed. Newborn-pinned objects stay out (the newborn net's jurisdiction:
// their C++ creator may hold them without a refcount edge, the prune keeps
// them until teardown). An unmarked object that carries the candidate flag
// holds one collector pin on top of its real references, so it enters as a
// PINNED seed with its candidate generation: the pin is left out of the
// liveness arithmetic, the island cross-check expects it, and the tail
// releases it. Reading the pin as an external margin kept every candidate
// island alive for a paced automatic round, and an explicit collect reported
// completion with nothing freed. The queued candidate entry of the same
// object is retired by its flag check at the next automatic round. The flat
// cycle table is the independent visited storage - no header pollution.
// Safety: an island whose members are all unmarked with all-internal rc is
// reclaimed exactly like a candidate-driven island; anything the root census
// names (C++ holders) keeps its external margin.
void GcCollector::ExplicitCycleRound() {
  const int64_t roundStart = SteadyNowMsCycle();
  CycleRoundHead();
  const int64_t rootsStart = SteadyNowMsCycle();
  if (vm_ != nullptr) {
    vm_->GcMarkRoots();
  }
  roundAcc_.rootsMs = SteadyNowMsCycle() - rootsStart;
  const uint64_t epoch = newbornEpoch_.load(std::memory_order_relaxed);
  std::vector<CandidateEntry> snapshot;
  ForEachHeapObject([&](GcHeader *h) {
    if (h->marked.load(std::memory_order_relaxed)) {
      return;  // reachable from the roots
    }
    const uint32_t grace = h->sweepGrace.load(std::memory_order_relaxed);
    if ((grace & kBirthPinFlag) != 0) {
      return;  // the newborn net keeps never-referenced temporaries
    }
    if ((grace & kCandidateFlag) != 0) {
      snapshot.push_back(CandidateEntry{h, epoch, CandidateGenOf(h), true});
      return;
    }
    snapshot.push_back(CandidateEntry{h, epoch, 0, false});
  });
  // ---- Trial deletion over the unmarked set ----
  RunTrialDeletion(snapshot, epoch, roundStart);
  CycleRoundTail(roundStart);
}

// The trial-deletion core over one seed batch (see CycleRound): seed
// validation (identity, generation, candidate flag), BFS closure, root-anchor
// census + liveness fixpoint, island verdict + reclamation, snapshot-pin
// release and budget-deferred requeue. CycleRound feeds it the candidate
// buffer slice (epoch captured after the prune; roundStart for the island
// breadcrumbs); the explicit collect's root-mark walk feeds it the unmarked
// set through the same seam. Every seed carries its BufferCandidate pin
// metadata - the rc snapshot subtracts the pin unit and the tail releases it,
// keeping the island cross-check's +1 expectation exact.
void GcCollector::RunTrialDeletion(const std::vector<CandidateEntry> &snapshot, uint64_t epoch, int64_t roundStart) {
  // ---- 3. BFS over the candidate subgraph ----
  const int64_t scanStart = SteadyNowMsCycle();
  // Flat-table sizing: the observed slice closure is a handful of nodes per
  // candidate; the visited budget is the hard ceiling, so start from the
  // slice estimate and let the emplace path grow (rehash) on truncated
  // rounds.
  CycleTableReset(snapshot.size() * 8 + 64);
  std::vector<uint32_t> pending;
  bool lastVisitFresh = false;
  // Fanout attribution: count of budget-skipped children during the CURRENT
  // walkChildren, and the one-shot gate for the [GCFANOUT] breadcrumb
  // (AL_GC_STATS token "fanout"). A truncated walk names its node type and
  // scale so a field session can attribute the huge-fanout container without
  // a debugger.
  int64_t fanoutSkipped = 0;
  static const bool fanoutDebugOn = memdbg::GcStatsConfig().fanout;

  // Visit a node: emplace-or-find its slot in one probe (the merged form of
  // the old find-then-emplace pair), initialize the rc snapshot only on the
  // fresh path, and queue new nodes for expansion. Returns the slot, or
  // nullptr when the node is skipped: null / interned / module namespace, or
  // the visited budget is exhausted. The budget check here is what bounds a
  // round when ONE container holds hundreds of thousands of children (a
  // search index, a terminal line buffer): the BFS-loop check between
  // expansions cannot fire mid-walk, so a single huge fanout used to blow
  // past the budget in one walkChildren call. Skipped nodes are never
  // visited, so their incoming edges are never counted internal - the
  // truncation keeps the verdict alive-biased (an unvisited child keeps its
  // external margin; a live graph is never freed by truncation, a doubtful
  // island just waits for a later round). lastVisitFresh reports whether
  // THIS call created the slot.
  auto visit = [&](GcHeader *h) -> CycleSlot * {
    lastVisitFresh = false;
    if (h == nullptr || IsInterned(h) || (h->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
      return nullptr;
    }
    if (cycleUsed_.size() >= kCycleVisitedBudgetPerRound) {
      fanoutSkipped += 1;
      return nullptr;
    }
    bool fresh = false;
    CycleSlot &slot = CycleSlotEmplace(h, &fresh);
    if (fresh) {
      slot.rc = static_cast<int32_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag);
      slot.claimed = (h->sweepGrace.load(std::memory_order_relaxed) & kDestroyDeferredFlag) != 0;
      pending.push_back(slot.usedPos);
      lastVisitFresh = true;
    }
    return &slot;
  };

  // Edge visitor: count=true registers an internal edge (parent-owned
  // refcount); count=false traverses for reachability only. Callable slots
  // resolve to their upvalue edges here - a callable is C++ memory, not a
  // node, and its upvalue's ref on a GC object is transitively owned by the
  // node holding the callable ONLY when both the callable and the upvalue
  // are solely owned (refcount 1); a shared owner makes the edge external.
  // Counted edges append to the child arena in one contiguous burst per
  // node (walkChildren never recurses - children are queued), so the node's
  // [childStart, childCount) arena range is exactly its edge list for the
  // propagation fixpoint. The arena stores usedPos ordinals, so the edge
  // target is reachable later without a probe; childCount is derived from
  // the arena run length after the walk instead of being incremented per
  // edge, and cur is addressed through its stable usedPos handle (slot
  // references would dangle across the walk's emplaces). A visit skipped by
  // the budget check returns nullptr - the edge is then NOT counted and NOT
  // arenaed, keeping the verdict alive-biased (see the visit comment).
  auto walkChildren = [&](uint32_t curPos) {
    GcHeader *cur = cycleTable_[cycleUsed_[curPos]].h;
    const size_t usedAtStart = cycleUsed_.size();
    fanoutSkipped = 0;
    {
      CycleSlot &curSlot = cycleTable_[cycleUsed_[curPos]];
      curSlot.childStart = static_cast<uint32_t>(cycleChildren_.size());
      curSlot.childCount = 0;
    }
    ForEachGcChild(
      vm_, cur,
      [&](const Slot &s) {
        GcHeader *ch = s.GcPtr();
        SlotType st = s.Type();
        if (st == SlotFunction || st == SlotGraph || st == SlotClass) {
          CallableExt *ext = s.GetCallable();
          if (ext == nullptr || ext->upvalues == nullptr) {
            return;
          }
          const bool extSole = ext->refcount.load(std::memory_order_relaxed) == 1;
          for (int i = 0; i < ext->upvalueCount; ++i) {
            struct Upvalue *uv = ext->upvalues[i];
            if (uv == nullptr) {
              continue;
            }
            if (uv->closeState.load(std::memory_order_acquire) == kUvClosed) {
              GcHeader *target = uv->heapValue.GcPtr();
              if (target == nullptr || IsInterned(target) ||
                  (target->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
                continue;
              }
              const bool count = extSole && uv->refcount.load(std::memory_order_relaxed) == 1;
              CycleSlot *targetSlot = visit(target);
              if (count && targetSlot != nullptr) {
                targetSlot->internalIn += 1;
                cycleChildren_.push_back(targetSlot->usedPos);
              }
            } else if (uv->stackPtr != nullptr) {
              // Open upvalue: the reference lives in a live frame slot
              // (external by construction). Traverse for reachability.
              GcHeader *target = uv->stackPtr->GcPtr();
              visit(target);
            }
          }
          return;
        }
        if (ch == nullptr || IsInterned(ch) || (ch->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
          return;
        }
        // Object slots hold real references (ReleaseChildSlot unrefs them).
        CycleSlot *chSlot = visit(ch);
        if (chSlot != nullptr) {
          chSlot->internalIn += 1;
          cycleChildren_.push_back(chSlot->usedPos);
        }
      },
      [&](GcHeader *ch, bool refHeld) {
        if (ch == nullptr || IsInterned(ch) || (ch->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
          return;
        }
        CycleSlot *chSlot = visit(ch);
        if (refHeld && chSlot != nullptr) {
          chSlot->internalIn += 1;
          cycleChildren_.push_back(chSlot->usedPos);
        }
      });
    CycleSlot &curSlot = cycleTable_[cycleUsed_[curPos]];
    curSlot.childCount = static_cast<uint32_t>(cycleChildren_.size()) - curSlot.childStart;
    if (fanoutSkipped > 0 && fanoutDebugOn) {
      std::fprintf(stderr, "[GCFANOUT] type=%d children=%d skipped=%lld visitedTotal=%zu\n", (int)cur->type,
                   (int)(cycleUsed_.size() - usedAtStart), (long long)fanoutSkipped, cycleUsed_.size());
    }
  };

  // Entries that passed identity validation and entered the visited graph:
  // their pins are released at the tail. Everything else is retired here
  // without touching its (possibly freed) header again.
  // O(1) membership for the tail's isSnapshot probe: the safe check and the
  // pin-release loop below used to linear-scan processed/island per member -
  // a single lex-churn round produces island/processed sets of ~64k members
  // and the nested scans turned the round quadratic (ASan builds amplify it
  // ~20x).
  std::vector<CandidateEntry> processed;
  std::unordered_set<GcHeader *> processedSet;
  processedSet.reserve(snapshot.size() + 16);
  // Entries the visited budget cut (see the loop guard below): their pins and
  // candidate flags are untouched, the tail requeues them for a later round.
  std::vector<CandidateEntry> deferred;
  for (const auto &entry : snapshot) {
    if (cycleUsed_.size() >= kCycleVisitedBudgetPerRound) {
      // Defensive twin of the BFS-loop budget check: with the slice cap
      // below the budget this never fires, but the invariant must hold if
      // the slice constant is ever raised past the budget. Pinned seeds
      // requeue (their pins and flags stay); unpinned seeds (the explicit
      // collect's root-mark walk) simply drop - the next convergence round
      // re-derives the unmarked set from the roots.
      if (entry.pinned) {
        deferred.push_back(entry);
      }
      continue;
    }
    if (entry.epoch != epoch) {
      // Stale entry from before a VM teardown: its object was freed by the
      // teardown's wholesale release (pin included) - skip WITHOUT touching
      // the header, and without releasing the (already dead) pin unit.
      continue;
    }
    GcHeader *h = entry.h;
    // Identity validation in one safe read (bytes 8..15): marked, the
    // registered stamp (offset 9), the candidate generation (10..11), and
    // sweepGrace (12..15). An entry whose object was eagerly un-pinned and
    // freed (the candidate-pin floor in GcUnrefImpl) names a freed slot:
    // an unreused slot lost its flags at free (flag check below), a reused
    // slot re-stamps 0x5A but carries a bumped generation. The generation
    // check closes the freed-then-reused ABA that the stamp alone cannot -
    // the free-site canary exists only in forensic builds, so a plain stamp
    // check would accept a re-registered occupant. Unpinned seeds (the
    // root-mark walk) name objects walked off the live heap list moments
    // ago at a quiesced barrier - the stamp check still guards, but the
    // candidate generation and flag semantics do not apply to them.
    uint64_t probe = 0;
    if (!lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &probe)) {
      continue;
    }
    if (((probe >> 8) & 0xff) != kRegisteredStamp) {
      continue;
    }
    if (entry.pinned) {
      if (((probe >> 16) & 0xffff) != entry.gen) {
        continue;
      }
      if (((probe >> 32) & kCandidateFlag) == 0) {
        // Flag clear on a live generation: an eager un-pin claimed the pin
        // mid-flight (its unit was consumed by the claimer), or flag
        // accounting drift - either way the entry is not ours to release.
        continue;
      }
    }
    // A round-internal release (the newborn prune or the deferred
    // data-child drain, both running before the snapshot under the sweeping
    // gate) may have driven this object's rc to zero INSIDE the round: the
    // destroy is claim-deferred into EndSweep's drain, the candidate flag
    // stands, but the pin unit is gone. Visiting such a header poisons the
    // liveness math (rc 0 goes negative after the pin subtraction) and the
    // cross-check then drops the WHOLE island every round - the
    // deep_return_forest family: islands of tens of thousands of members
    // identified round after round, nothing reclaimed, RSS ramps. Retire
    // the entry: the memory belongs to the drain, and the tail release's
    // unref is a no-op on the zero count (the GcUnrefImpl guard holds).
    if ((static_cast<int64_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag)) <= 0) {
      continue;
    }
    CycleSlot *entrySlot = visit(h);
    // The pinned seed carries one collector pin (BufferCandidate): the
    // liveness math must not count it as an external reference. An unpinned
    // seed (the root-mark walk) carries nothing - the rc snapshot is the
    // real rc, there is no unit to release at the tail, and the island
    // cross-check expects no +1.
    if (entrySlot != nullptr) {
      if (entry.pinned) {
        if (!lastVisitFresh) {
          ++roundAcc_.islandDupEntries;
        }
        entrySlot->entryCount += 1;
        entrySlot->rc -= 1;
        processed.push_back(entry);
        processedSet.insert(h);
      }
    }
    // (A visit-skipped entry - interned - cannot happen: GcUnrefImpl never
    // buffers interned objects. Its pin would be released by the teardown's
    // wholesale free.)
  }
  while (!pending.empty()) {
    if (cycleUsed_.size() >= kCycleVisitedBudgetPerRound) {
      // Visited-budget truncation: stopping here can only UNDERCOUNT internal
      // edges (fewer expansions = fewer counted edges), so the verdict over
      // the visited set stays alive-biased - a doubtful island leaks to a
      // later round, a live object is never freed. Nothing requeues: every
      // snapshot entry was already visited in the validation pass above.
      break;
    }
    uint32_t curPos = pending.back();
    pending.pop_back();
    walkChildren(curPos);
  }
  const size_t visitedCount = cycleUsed_.size();

  // ---- 4. Root-anchor census (lazy) + liveness fixpoint ----
  //
  // The rc arithmetic (rc - internalIn > 0) is sound only when every edge
  // counted into internalIn carries a real refcount unit AND every external
  // hold carries one too. Both assumptions have failed in the field (the
  // module-namespace family: phantom internal edges counted while the real
  // anchor units sat outside the scanned subgraph) - the math then zeroes
  // the margin of a ROOT-HELD object and the island reclaims it (the
  // 748-object island wave). The census closes the class: when the
  // arithmetic would kill something, every C++ root structure is walked once
  // (the shared enumeration in gc_root_walk.h) and every visited node
  // DIRECTLY named by a root is alive regardless of the arithmetic;
  // propagation then revives the named node's subtree. Direct naming only:
  // an edge between two GC objects always carries a real unit, so a hold
  // passing through a non-visited node already appears in the target's rc as
  // external margin - the census only needs to cover holds that C++ root
  // memory owns without a graph edge.
  //
  // Lazy: when every visited node is alive by the arithmetic, no island can
  // form and the census has nothing to save - rounds that reclaim nothing
  // pay nothing. The walk itself takes the scheduler/registry mutexes in the
  // same order the FULL mark's GcMarkRoots always has (this runs in the
  // collection body, scheduler lock released, every ALang thread parked).
  bool anyMathDead = false;
  for (uint32_t idx : cycleUsed_) {
    const CycleSlot &n = cycleTable_[idx];
    if (!n.claimed && (n.rc - n.internalIn) <= 0) {
      anyMathDead = true;
      break;
    }
  }
  std::unordered_set<GcHeader *> censusRoots;
  // Escape hatch (AL_GC_STATS token "nocensus"): run the pure rc arithmetic
  // without the root-anchor override - the pre-census behavior, kept for A/B
  // forensics.
  // Fault injection (AL_GC_FAULTINJ_PHANTOM_EDGES, test seam): inflate
  // internalIn by one for every root-named visited node - the measured
  // defect shape (a phantom internal edge exactly cancels the external
  // anchor unit). The fault applies INDEPENDENTLY of the override so the
  // A/B stays reproducible: census off + fault on must kill root-named
  // nodes, census on must save them.
  static const bool censusOn = !memdbg::GcStatsConfig().nocensus;
  static const bool faultPhantomEdges = [] {
    const char *v = std::getenv("AL_GC_FAULTINJ_PHANTOM_EDGES");
    return v != nullptr && v[0] != '\0' && v[0] != '0';
  }();
  if (anyMathDead && vm_ != nullptr && (censusOn || faultPhantomEdges)) {
    CensusRootSink censusSink{censusRoots, vm_};
    vm_->ForEachRootSlot(censusSink);
    if (faultPhantomEdges) {
      for (uint32_t idx : cycleUsed_) {
        CycleSlot &n = cycleTable_[idx];
        if (censusRoots.find(n.h) != censusRoots.end()) {
          n.internalIn += 1;
        }
      }
    }
    for (uint32_t idx : cycleUsed_) {
      if (censusRoots.find(cycleTable_[idx].h) != censusRoots.end()) {
        roundAcc_.censusNamed += 1;
      }
    }
    // Diagnostic (AL_GC_STATS token "census"): per-round - type histogram of
    // the named set plus the temp-root registry size, so a field session can
    // see WHICH root surface is holding a blown-up named set (and whether
    // the pin-carrying temp registry is the growth) without a debugger.
    static const bool censusDebug = memdbg::GcStatsConfig().census;
    if (censusDebug) {
      size_t byType[GcType_Count] = {};
      size_t savedSeen = 0;
      for (uint32_t idx : cycleUsed_) {
        CycleSlot &n = cycleTable_[idx];
        if (censusRoots.find(n.h) == censusRoots.end()) {
          continue;
        }
        if (n.h->type < GcType_Count) {
          byType[n.h->type] += 1;
        }
        if (!n.claimed && (n.rc - n.internalIn) <= 0) {
          ++savedSeen;
        }
      }
      std::fprintf(stderr, "[CENSUSDBG] roots=%zu named=%llu mathDeadAmongNamed=%zu tempRoots=%zu", censusRoots.size(),
                   (unsigned long long)roundAcc_.censusNamed, savedSeen, GcCollector::instance().TempRootsSize());
      for (int t = 0; t < GcType_Count; ++t) {
        if (byType[t] > 0) {
          std::fprintf(stderr, " t%d=%zu", t, byType[t]);
        }
      }
      std::fprintf(stderr, "\n");
    }
  }

  // A node is externally alive when its refcount exceeds the edges accounted
  // inside the visited set - OR when the root census named it directly (the
  // external-margin inference is not the only liveness oracle). Aliveness
  // propagates: an alive node's outgoing edges stop counting as internal for
  // their targets (the holder is a live external node as far as the target
  // is concerned). Claimed (already dying) nodes stay dead either way - a
  // destroy is in flight and any island containing them is dropped below.
  std::vector<uint32_t> worklist;
  for (uint32_t idx : cycleUsed_) {
    CycleSlot &n = cycleTable_[idx];
    if (n.claimed) {
      n.alive = false;
    } else {
      // censusRoots is populated whenever the census walk ran (the fault
      // seam needs it too); the OVERRIDE it drives is gated on censusOn so
      // the escape hatch really restores the pure rc arithmetic.
      const bool censusHit = censusOn && !censusRoots.empty() && censusRoots.find(n.h) != censusRoots.end();
      const bool mathAlive = (n.rc - n.internalIn) > 0;
      n.alive = mathAlive || censusHit;
      if (censusHit && !mathAlive) {
        // The math condemned this node; the census overrode. Nonzero saved
        // counts per round are live anchor-accounting drift events.
        roundAcc_.censusSaved += 1;
      }
    }
    if (n.alive) {
      worklist.push_back(idx);
    }
  }
  // Propagation walks each alive node's counted-edge arena range. No emplace
  // happens here (nothing new is visited), so slot references are stable and
  // the arena's usedPos ordinals resolve targets directly - no probes.
  while (!worklist.empty()) {
    const CycleSlot &hs = cycleTable_[worklist.back()];
    worklist.pop_back();
    const uint32_t childEnd = hs.childStart + hs.childCount;
    for (uint32_t ci = hs.childStart; ci < childEnd; ++ci) {
      const uint32_t childIdx = cycleUsed_[cycleChildren_[ci]];
      CycleSlot &c = cycleTable_[childIdx];
      if (c.alive) {
        continue;
      }
      c.internalIn -= 1;
      if (!c.claimed && (c.rc - c.internalIn) > 0) {
        c.alive = true;
        worklist.push_back(childIdx);
      }
    }
  }

  // ---- 5. Island reclamation ----
  // Island members are table indices (the table is frozen after the BFS -
  // every pass below reads the header through its slot).
  std::vector<uint32_t> island;
  for (uint32_t idx : cycleUsed_) {
    if (!cycleTable_[idx].alive) {
      island.push_back(idx);
    }
  }
  std::unordered_set<GcHeader *> islandSet;
  islandSet.reserve(island.size());
  for (uint32_t idx : island) {
    islandSet.insert(cycleTable_[idx].h);
  }
  // Conservative cross-check: a claimed (already dying) member or an rc
  // snapshot mismatch against a GcGuard-region mutator drops the WHOLE
  // island for this round - a leak retried later, never a premature free.
  // The +1 accounts the snapshot pin (stable while the round runs; released
  // only at the tail). The claim race that used to buffer duplicate entries
  // per node is closed at the source (the floor claim no longer clears the
  // flag before its CAS), so a node carries exactly one entry and the +1
  // expectation is exact; any surviving duplicate source still mismatches
  // here and drops the island conservatively, with the round accounting
  // naming it.
  bool safe = !island.empty();
  size_t dropDiagPrinted = 0;
  for (uint32_t idx : island) {
    GcHeader *h = cycleTable_[idx].h;
    const CycleSlot &n = cycleTable_[idx];
    const bool isSnapshot = processedSet.find(h) != processedSet.end();
    const int64_t pinned = isSnapshot ? 1 : 0;
    if (n.claimed) {
      ++roundAcc_.islandDropClaimed;
    }
    const int64_t actualRc = static_cast<int64_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag);
    // One entry per node is the invariant (the claim race that used to
    // buffer duplicates is closed at the source), so the expectation adds
    // exactly the one snapshot pin. A multi-entry node still mismatches
    // and drops the island - conservative, and it names any remaining
    // duplicate source in the round accounting.
    const int64_t expectRc = n.rc + pinned;
    if (actualRc != expectRc) {
      ++roundAcc_.islandDropRcMismatch;
      if (GcStatsOn() && dropDiagPrinted < 3) {
        // One-shot per-round breadcrumbs for the first few mismatches: the
        // rc DIRECTION (actual vs snapshot) names the mutator - a higher rc
        // means a reference was created mid-round, a lower one means a
        // release raced the walk. Type + snapshot membership narrow which
        // construction family moves rc while the barrier should hold.
        std::fprintf(stderr,
                     "[GCISLAND] mismatch h=%p type=%d snapshot=%d visitRc=%lld actualRc=%lld claimed=%d "
                     "internalIn=%lld entries=%d\n",
                     (void *)h, (int)h->type, n.entryCount > 0 ? 1 : 0, (long long)n.rc, (long long)actualRc,
                     n.claimed ? 1 : 0, (long long)n.internalIn, n.entryCount);
        ++dropDiagPrinted;
      }
    }
    if (n.claimed || actualRc != expectRc) {
      safe = false;
    }
  }
  // Always-on verdict breadcrumbs: record the island BEFORE the reclamation
  // (namespace names read from still-valid headers). The ring survives into
  // the crash dump (EmitCycleIslandCrashTrace) - a wrongful reclamation of a
  // live module graph is visible without reproduction or env flags.
  {
    memdbg::CycleIslandNs nsRecs[3];
    size_t nsSeen = 0;
    for (uint32_t idx : island) {
      GcHeader *h = cycleTable_[idx].h;
      if (!vm_->IsModuleNamespace(h)) {
        continue;
      }
      if (nsSeen < 3) {
        auto *o = reinterpret_cast<Object *>(h);
        const CycleSlot &n = cycleTable_[idx];
        memdbg::CycleIslandNs &rec = nsRecs[nsSeen];
        const size_t nameLen = o->className.size() < sizeof(rec.name) - 1 ? o->className.size() : sizeof(rec.name) - 1;
        std::memcpy(rec.name, o->className.c_str(), nameLen);
        rec.name[nameLen] = '\0';
        rec.rc = n.rc;
        rec.internalIn = n.internalIn;
        rec.claimed = n.claimed ? 1 : 0;
      }
      ++nsSeen;
    }
    memdbg::RecordCycleIsland(roundStart, island.size(), safe, nsRecs, nsSeen);
  }
  // Island diagnostics (AL_GC_STATS tokens report/preserve/strict): the
  // observation channel for RC-only sessions - a found island is exactly
  // the leak the mode retains until exit. The report line lands in the
  // dump directory (the AL_CRASH_DUMP_DIR channel), never on stderr: a pty
  // host renders stderr onto the terminal and the lines would corrupt the
  // rendered frame (the AL_OVERUNREF_TRACE lesson). One line per island:
  // epoch, members, verdict, the safety-drop counters, the type histogram
  // and the module-namespace names (still readable here - the dump runs
  // before any reclamation).
  const memdbg::GcStatsTokens &statsCfg = memdbg::GcStatsConfig();
  const bool preserveIsland = statsCfg.preserve;
  if (statsCfg.report && !island.empty()) {
    size_t byType[GcType_Count] = {};
    for (uint32_t idx : island) {
      const GcHeader *h = cycleTable_[idx].h;
      if (h->type < GcType_Count) {
        byType[h->type] += 1;
      }
    }
    char types[128] = "";
    size_t typesUsed = 0;
    for (int t = 0; t < GcType_Count; ++t) {
      if (byType[t] == 0) {
        continue;
      }
      int wrote = std::snprintf(types + typesUsed, sizeof(types) - typesUsed, "%st%d=%zu", typesUsed > 0 ? "," : "", t,
                                byType[t]);
      if (wrote <= 0 || static_cast<size_t>(wrote) >= sizeof(types) - typesUsed) {
        break;
      }
      typesUsed += static_cast<size_t>(wrote);
    }
    char nsList[192] = "";
    size_t nsUsed = 0;
    size_t nsListed = 0;
    for (uint32_t idx : island) {
      GcHeader *h = cycleTable_[idx].h;
      if (!vm_->IsModuleNamespace(h) || nsListed >= 3) {
        continue;
      }
      auto *o = reinterpret_cast<Object *>(h);
      int wrote =
        std::snprintf(nsList + nsUsed, sizeof(nsList) - nsUsed, "%s%.40s", nsUsed > 0 ? "," : "", o->className.c_str());
      if (wrote <= 0 || static_cast<size_t>(wrote) >= sizeof(nsList) - nsUsed) {
        break;
      }
      nsUsed += static_cast<size_t>(wrote);
      ++nsListed;
    }
    char dir[512];
    ResolveDumpDir(dir, sizeof(dir));
    char path[640];
    std::snprintf(path, sizeof(path), "%s/alang_gc_islands.log", dir);
    if (FILE *f = std::fopen(path, "a")) {
      std::time_t epoch = std::time(nullptr);
      std::fprintf(f, "[GCISLAND] epoch=%lld members=%zu safe=%d claimed=%llu rcMismatch=%llu types=%s ns=%s\n",
                   static_cast<long long>(epoch), island.size(), safe ? 1 : 0,
                   (unsigned long long)roundAcc_.islandDropClaimed, (unsigned long long)roundAcc_.islandDropRcMismatch,
                   types, nsList);
      std::fclose(f);
    } else {
      std::fprintf(stderr, "alang: AL_GC_STATS=report could not open %s\n", path);
    }
  }
  if (statsCfg.strict && !island.empty()) {
    // The dev/CI leak gate: the island exists, the heap is quiesced at the
    // barrier - dump it whole and abort. _Exit (not abort) keeps the
    // already-written dump as the single forensic artifact, matching the
    // dead-ref "abort" action's shape.
    CrashDumpBegin("cycle island found under AL_GC_STATS=strict (RC-only retention gate)");
    char buf[256];
    for (uint32_t idx : island) {
      GcHeader *h = cycleTable_[idx].h;
      const CycleSlot &n = cycleTable_[idx];
      std::snprintf(buf, sizeof(buf), "[GCISLAND] member h=%p type=%d rc=%lld internalIn=%lld claimed=%d\n", (void *)h,
                    (int)h->type, (long long)n.rc, (long long)n.internalIn, n.claimed ? 1 : 0);
      CrashEmitStr(buf);
    }
    EmitGcRoundCrashTrace();
    CrashDumpEnd();
    std::_Exit(134);
  }
  if (safe && !preserveIsland && diagIslands_ != nullptr) {
    // Diagnostic read-out (gc.findCycles): the island verdict machinery ran
    // unchanged - record the group's shape and free NOTHING. The heap stays
    // untouched (members keep their real rc; the round's accounting reads
    // freedTotal=0). findCycles feeds the core unpinned root-mark seeds, so
    // no candidate pins are outstanding and skipping the tail release is
    // safe; the accounting update below mirrors the reclamation tail's.
    GcDiagIsland rec;
    rec.members = island.size();
    for (uint32_t idx : island) {
      GcHeader *h = cycleTable_[idx].h;
      const char *cls = h->type == GcType_Object ? reinterpret_cast<Object *>(h)->className.c_str() : "";
      bool merged = false;
      for (auto &tc : rec.byType) {
        if (tc.type == static_cast<int>(h->type) && tc.className == cls) {
          tc.count += 1;
          merged = true;
          break;
        }
      }
      if (!merged && rec.byType.size() < 32) {
        rec.byType.push_back(GcDiagTypeCount{static_cast<int>(h->type), cls, 1});
      }
    }
    diagIslands_->push_back(std::move(rec));
    roundAcc_.markMs = SteadyNowMsCycle() - scanStart;
    roundAcc_.cycleVisited = visitedCount;
    roundAcc_.cycleIsland = island.size();
    roundAcc_.candidates = snapshot.size();
    return;
  }
  if (safe && !preserveIsland) {
    // Census-saved survivors first: math-dead nodes the census named alive.
    // Their real external margin may be zero - every real unit can come from
    // an island member freed below - so the release passes must not
    // inline-destroy them mid-pass (a later member's child-slot release
    // would then unref freed memory). Pin like island members; the pins are
    // released after the free loop and a true-zero destroy runs through the
    // normal RC cascade (every edge of an alive node was propagated by then,
    // so no island member is referenced by a survivor).
    std::vector<GcHeader *> censusPinned;
    if (!censusRoots.empty()) {
      for (uint32_t idx : cycleUsed_) {
        CycleSlot &n = cycleTable_[idx];
        if (n.alive && (n.rc - n.internalIn) <= 0 && censusRoots.find(n.h) != censusRoots.end()) {
          n.h->refcount.fetch_add(1, std::memory_order_relaxed);
          censusPinned.push_back(n.h);
        }
      }
    }
    // Pin before any finalizer/slot release: island members reference each
    // other, so the release passes must not cascade into recursive frees
    // (identical ordering to the forensic sweep's free sequence).
    for (uint32_t idx : island) {
      cycleTable_[idx].h->refcount.store(0x7FFFFFFF, std::memory_order_relaxed);
    }
    // Method-form __finalize members keep the native inline behavior here:
    // an island member dies together with its cycle partners inside this
    // one pinned pass - a queued method would read partners the same pass
    // frees, so there is no sound deferral window (unlike the full-mode
    // sweep, whose rc-0 members cannot reference each other). Gated on the
    // sweep census token so production rounds pay nothing.
    if (vm_ != nullptr && memdbg::GcStatsConfig().sweep) {
      const uint32_t finalizeKey = vm_->InternName("__finalize");
      for (uint32_t idx : island) {
        GcHeader *ih = cycleTable_[idx].h;
        if (ih->type == GcType_Object) {
          ssize_t codeIndex = -1;
          Object *module = nullptr;
          Upvalue **upvalues = nullptr;
          if (vm_->ResolveFinalizer(reinterpret_cast<Object *>(ih), finalizeKey, codeIndex, module, upvalues) == 2) {
            dbgFinalizeSkippedCondemned.fetch_add(1, std::memory_order_relaxed);
          }
        }
      }
    }
    for (uint32_t idx : island) {
      CallFinalizer(cycleTable_[idx].h);
    }
    for (uint32_t idx : island) {
      UnrefChildSlots(cycleTable_[idx].h);
    }
    // Reap dead upvalues BEFORE the free loop: releasing island slots may
    // have retired closures whose (dead) upvalues still hold captured
    // island members in their heapValue Slots - the reaper's Slot
    // destructors unref them while the pins still stand. Captured
    // non-members get their real unref here and die through the rc path.
    if (vm_ != nullptr) {
      vm_->ReapDeadUpvalues();
    }
    sweepBuffer_.clear();
    for (uint32_t idx : island) {
      sweepBuffer_.push_back(cycleTable_[idx].h);  // EndSweep's deferred-destroy drain skips these
    }
    memdbg::SetRecordFreePath(1);
    memdbg::SetRecordFreeFrame(0, 0, false);
    for (uint32_t idx : island) {
      FreeObject(cycleTable_[idx].h);
    }
    memdbg::SetRecordFreePath(0);
    // Release the census pins: the island members' release passes are done,
    // so a survivor whose true refcount reached zero now dies through the
    // normal RC cascade (NoCandidate - the collector's own bookkeeping must
    // not manufacture candidates). The sweeping gate defers any such destroy
    // into EndSweep's drain, which skips island members via sweepBuffer_.
    for (GcHeader *h : censusPinned) {
      GcUnrefNoCandidate(h);
    }
    roundAcc_.freedTotal = island.size();
    roundAcc_.freedRcPositive = island.size();
  }
  // Release the snapshot pins of the validated entries whose objects are
  // still alive. The candidate flag is the pin's OWNERSHIP TOKEN: an eager
  // un-pin (GcUnrefImpl's floor, from a GcGuard region) may have claimed it
  // mid-round, so the fetch_and decides the owner - the winner releases
  // exactly one unit, a loser leaves the entry alone (its unit was consumed
  // by the claimer or died with the object). The clear+release pair in one
  // atomic also keeps the ordering from the phantom-pending fix: no window
  // where a killing release hands the slot to the free-site canary while a
  // stale flag bit still advertises candidacy. Island members under a safe
  // reclamation were freed above - their pin units died with them and their
  // slots are freelist property; skip them entirely. Under preserve the
  // members stay alive with their real refcounts, so their pins release
  // here like any other surviving entry.
  for (const auto &entry : processed) {
    GcHeader *h = entry.h;
    if (safe && !preserveIsland && islandSet.find(h) != islandSet.end()) {
      continue;
    }
    // Flag-gated: whoever clears the flag owns exactly one unit - and with
    // the duplicate sources closed (the floor claim no longer opens a
    // flag-clear window; BufferCandidate's pin add is arbitrated against
    // the claim CAS), a node carries exactly one entry, so the single
    // release matches the single pin.
    if ((h->sweepGrace.fetch_and(~kCandidateFlag, std::memory_order_acq_rel) & kCandidateFlag) != 0) {
      // NoCandidate: the collector's own bookkeeping must not manufacture
      // candidates.
      GcUnrefNoCandidate(h);
      roundAcc_.pinReleases += 1;
    }
  }
  // Requeue the budget-deferred entries at the FRONT: they are the oldest
  // buffered candidates (FIFO across rounds). Their pins and candidate flags
  // are untouched - the next round revalidates them exactly like any aged
  // entry (the eager-death floor claim and the generation stamp already
  // handle objects that die while queued).
  if (!deferred.empty()) {
    std::lock_guard<std::mutex> lock(candidateMutex_);
    candidateDeque_.insert(candidateDeque_.begin(), deferred.begin(), deferred.end());
    candidatePending_.store(candidateDeque_.size(), std::memory_order_relaxed);
  }
  roundAcc_.markMs = SteadyNowMsCycle() - scanStart;
  roundAcc_.cycleVisited = visitedCount;
  roundAcc_.cycleIsland = island.size();
  roundAcc_.candidates = snapshot.size();
}

}  // namespace vm
}  // namespace lang
