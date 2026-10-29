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

#include <chrono>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lang {
namespace vm {

namespace {

int64_t SteadyNowMsCycle() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
    .count();
}

// One visited node's scan state. rc is the refcount AT SCAN TIME (masked);
// internalIn accumulates edges whose reference is owned by graph memory;
// alive is the fixpoint verdict.
struct CycleNode {
  int64_t rc{0};
  int64_t internalIn{0};
  bool alive{false};
  bool claimed{false};               // kDestroyDeferredFlag seen at scan: dying already
  std::vector<GcHeader *> children;  // out-edges to visited nodes (for propagation)
};

}  // namespace

void GcCollector::CycleRound() {
  const int64_t roundStart = SteadyNowMsCycle();
  roundAcc_ = memdbg::GcRoundAccounting{};
  roundAcc_.kind = 0;
  roundAcc_.rootsMs = pendingRootsMs_.exchange(0, std::memory_order_relaxed);

  // ---- 1. Deferred data-child pin releases + newborn prune ----
  const int64_t pruneStart = SteadyNowMsCycle();
  DrainPendingDataReleases();
  PruneNewborns();
  roundAcc_.pruneMs = SteadyNowMsCycle() - pruneStart;

  // ---- 2. Candidate snapshot ----
  std::vector<CandidateEntry> snapshot;
  {
    std::lock_guard<std::mutex> lock(candidateMutex_);
    snapshot.assign(candidateDeque_.begin(), candidateDeque_.end());
    candidateDeque_.clear();
    candidatePending_.store(0, std::memory_order_relaxed);
  }
  const uint64_t epoch = newbornEpoch_.load(std::memory_order_relaxed);

  // ---- 3. BFS over the candidate subgraph ----
  const int64_t scanStart = SteadyNowMsCycle();
  std::unordered_map<GcHeader *, CycleNode> nodes;
  nodes.reserve(snapshot.size() * 4 + 16);
  std::vector<GcHeader *> pending;
  std::vector<GcHeader *> visitedList;

  auto visit = [&](GcHeader *h) {
    if (h == nullptr || IsInterned(h) || (h->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
      return;
    }
    if (nodes.find(h) != nodes.end()) {
      return;
    }
    CycleNode &n = nodes[h];
    n.rc = static_cast<int64_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag);
    n.claimed = (h->sweepGrace.load(std::memory_order_relaxed) & kDestroyDeferredFlag) != 0;
    pending.push_back(h);
    visitedList.push_back(h);
  };

  // Edge visitor: count=true registers an internal edge (parent-owned
  // refcount); count=false traverses for reachability only. Callable slots
  // resolve to their upvalue edges here - a callable is C++ memory, not a
  // node, and its upvalue's ref on a GC object is transitively owned by the
  // node holding the callable ONLY when both the callable and the upvalue
  // are solely owned (refcount 1); a shared owner makes the edge external.
  auto walkChildren = [&](GcHeader *cur) {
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
            Upvalue *uv = ext->upvalues[i];
            if (uv == nullptr) {
              continue;
            }
            if (uv->isClosed) {
              GcHeader *target = uv->heapValue.GcPtr();
              if (target == nullptr || IsInterned(target) ||
                  (target->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
                continue;
              }
              const bool count = extSole && uv->refcount.load(std::memory_order_relaxed) == 1;
              visit(target);
              if (count) {
                // Fresh operator[] lookups: inserts elsewhere in the map may
                // rehash, so no CycleNode reference may be held across them.
                nodes[target].internalIn += 1;
                nodes[cur].children.push_back(target);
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
        visit(ch);
        nodes[ch].internalIn += 1;
        nodes[cur].children.push_back(ch);
      },
      [&](GcHeader *ch, bool refHeld) {
        if (ch == nullptr || IsInterned(ch) || (ch->sweepGrace.load(std::memory_order_relaxed) & kModuleNsFlag) != 0) {
          return;
        }
        visit(ch);
        if (refHeld) {
          nodes[ch].internalIn += 1;
          nodes[cur].children.push_back(ch);
        }
      });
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
  for (const auto &entry : snapshot) {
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
    // check would accept a re-registered occupant.
    uint64_t probe = 0;
    if (!lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &probe)) {
      continue;
    }
    if (((probe >> 8) & 0xff) != kRegisteredStamp || ((probe >> 16) & 0xffff) != entry.gen) {
      continue;
    }
    if (((probe >> 32) & kCandidateFlag) == 0) {
      // Flag clear on a live generation: an eager un-pin claimed the pin
      // mid-flight (its unit was consumed by the claimer), or flag
      // accounting drift - either way the entry is not ours to release.
      continue;
    }
    visit(h);
    // The snapshot entry carries one collector pin (BufferCandidate): the
    // liveness math must not count it as an external reference.
    if (nodes.find(h) != nodes.end()) {
      nodes[h].rc -= 1;
      processed.push_back(entry);
      processedSet.insert(h);
    }
    // (A visit-skipped entry - interned - cannot happen: GcUnrefImpl never
    // buffers interned objects. Its pin would be released by the teardown's
    // wholesale free.)
  }
  while (!pending.empty()) {
    GcHeader *cur = pending.back();
    pending.pop_back();
    walkChildren(cur);
  }
  const size_t visitedCount = visitedList.size();

  // ---- 4. Liveness fixpoint ----
  // A node is externally alive when its refcount exceeds the edges accounted
  // inside the visited set. Aliveness propagates: an alive node's outgoing
  // edges stop counting as internal for their targets (the holder is a live
  // external node as far as the target is concerned).
  std::vector<GcHeader *> worklist;
  for (GcHeader *h : visitedList) {
    CycleNode &n = nodes[h];
    n.alive = !n.claimed && (n.rc - n.internalIn) > 0;
    if (n.alive) {
      worklist.push_back(h);
    }
  }
  while (!worklist.empty()) {
    GcHeader *h = worklist.back();
    worklist.pop_back();
    for (GcHeader *child : nodes[h].children) {
      CycleNode &c = nodes[child];
      if (c.alive) {
        continue;
      }
      c.internalIn -= 1;
      if (!c.claimed && (c.rc - c.internalIn) > 0) {
        c.alive = true;
        worklist.push_back(child);
      }
    }
  }

  // ---- 5. Island reclamation ----
  std::vector<GcHeader *> island;
  for (GcHeader *h : visitedList) {
    if (!nodes[h].alive) {
      island.push_back(h);
    }
  }
  std::unordered_set<GcHeader *> islandSet(island.begin(), island.end());
  // Conservative cross-check: a claimed (already dying) member or an rc
  // snapshot mismatch against a GcGuard-region mutator drops the WHOLE
  // island for this round - a leak retried later, never a premature free.
  // The +1 accounts the snapshot pin (stable while the round runs; released
  // only at the tail).
  bool safe = !island.empty();
  for (GcHeader *h : island) {
    const CycleNode &n = nodes[h];
    const bool isSnapshot = processedSet.find(h) != processedSet.end();
    const int64_t pinned = isSnapshot ? 1 : 0;
    if (n.claimed ||
        static_cast<int64_t>(h->refcount.load(std::memory_order_acquire) & ~kInternedFlag) != n.rc + pinned) {
      safe = false;
      break;
    }
  }
  // Always-on verdict breadcrumbs: record the island BEFORE the reclamation
  // (namespace names read from still-valid headers). The ring survives into
  // the crash dump (EmitCycleIslandCrashTrace) - a wrongful reclamation of a
  // live module graph is visible without reproduction or env flags.
  {
    memdbg::CycleIslandNs nsRecs[3];
    size_t nsSeen = 0;
    for (GcHeader *h : island) {
      if (!vm_->IsModuleNamespace(h)) {
        continue;
      }
      if (nsSeen < 3) {
        auto *o = reinterpret_cast<Object *>(h);
        const CycleNode &n = nodes[h];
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
  if (safe) {
    // Pin before any finalizer/slot release: island members reference each
    // other, so the release passes must not cascade into recursive frees
    // (identical ordering to the forensic sweep's free sequence).
    for (GcHeader *h : island) {
      h->refcount.store(0x7FFFFFFF, std::memory_order_relaxed);
    }
    for (GcHeader *h : island) {
      CallFinalizer(h);
    }
    for (GcHeader *h : island) {
      UnrefChildSlots(h);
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
    for (GcHeader *h : island) {
      sweepBuffer_.push_back(h);  // EndSweep's deferred-destroy drain skips these
    }
    memdbg::SetRecordFreePath(1);
    memdbg::SetRecordFreeFrame(0, 0, false);
    for (GcHeader *h : island) {
      FreeObject(h);
    }
    memdbg::SetRecordFreePath(0);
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
  // slots are freelist property; skip them entirely.
  for (const auto &entry : processed) {
    GcHeader *h = entry.h;
    if (safe && islandSet.find(h) != islandSet.end()) {
      continue;
    }
    if ((h->sweepGrace.fetch_and(~kCandidateFlag, std::memory_order_acq_rel) & kCandidateFlag) != 0) {
      // NoCandidate: the collector's own bookkeeping must not manufacture
      // candidates.
      GcUnrefNoCandidate(h);
    }
  }
  roundAcc_.markMs = SteadyNowMsCycle() - scanStart;
  roundAcc_.cycleVisited = visitedCount;
  roundAcc_.cycleIsland = island.size();
  roundAcc_.candidates = snapshot.size();

  roundAcc_.totalMs = SteadyNowMsCycle() - roundStart;
  memdbg::RecordGcRound(roundAcc_, 0, slab_.PageCount());
  if (GcStatsOn()) {
    EmitStatsTrace();
  }
}

}  // namespace vm
}  // namespace lang
