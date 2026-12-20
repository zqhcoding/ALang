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

// ---------- Newborn registry + candidate buffer (cycle mode) ----------

void GcCollector::RegisterNewborn(GcHeader *h) {
  // TLS batch push, no lock: the birth pin's release no longer goes through
  // the registry (the kBirthPinFlag arbitration owns exactly one release),
  // so the batch entry is bookkeeping for the prune's classification only -
  // it can lag arbitrarily behind the birth without a soundness cost. The
  // batch reaches the prune via the safepoint-arrival splice (or the thread
  // exit's wrapper destructor).
  NewbornBatch().batch.push_back(NewbornRec{h, CandidateGenOf(h)});
  newbornPending_.fetch_add(1, std::memory_order_relaxed);
  // Prune rides a drain-only round: cheap, and it must not wait for a
  // collect-level trigger since every lingering entry pins its object. Fire
  // on the OUTSTANDING VOLUME, not the TLS batch depth: the safepoint
  // arrival splices the batch on every rotation, so a native-churn shape
  // (the fs.walk entry builders allocate under the module-API guard) never
  // lets the batch reach the threshold and the pending list ramps unbounded
  // between unrelated rounds. The scheduler's request pacing bounds the
  // request rate; the prune resets the volume.
  if (newbornPending_.load(std::memory_order_relaxed) > kNewbornPruneThreshold && vm_ != nullptr) {
    vm_->HandleGcThreshold(true);
  }
}

GcCollector::NewbornBatchWrap::~NewbornBatchWrap() {
  // Thread exit: splice the residue so a worker/pool thread that never
  // reached another safepoint still has its newborns classified (the
  // entries hold raw pointers; the epoch/stamp checks at prune time retire
  // anything freed meanwhile).
  GcCollector::instance().FlushNewbornBatch();
}

void GcCollector::FlushNewbornBatch() {
  auto &batch = NewbornBatch().batch;
  if (batch.empty()) {
    return;
  }
  std::lock_guard<std::mutex> lock(newbornMutex_);
  newbornPendingList_.insert(newbornPendingList_.end(), batch.begin(), batch.end());
  batch.clear();
}

void GcReleaseNewbornPin(GcHeader *h) { GcCollector::instance().ReleaseNewbornPin(h); }

void GcCollector::ReleaseNewbornPin(GcHeader *h) {
  if (EmbedTeardown()) {
    // Host teardown: ReleaseAll frees the heap wholesale; nothing to
    // release against. Skip.
    return;
  }
  // Flag arbitration, no registry: exactly one clearer of kBirthPinFlag
  // owns the pin's refcount unit. A first reference that finds the flag
  // already clear lost the race (the prune's release pass or another
  // thread's first reference consumed the unit) and does nothing. The
  // release may cascade into a destroy whose child releases re-enter
  // here - the flag keeps every path exactly-once.
  if ((h->sweepGrace.fetch_and(~kBirthPinFlag, std::memory_order_acq_rel) & kBirthPinFlag) != 0) {
    GcUnrefNoCandidate(h);
  }
}

void GcCollector::PruneNewborns() {
  // Runs inside the sweeping gate (BeginSweep..EndSweep): destroy cascades
  // racing this walk are claim-deferred into EndSweep like any other round.
  //
  // Soundness contract (TLS-batch edition): the classified entries were
  // spliced at safepoint arrivals and every ALang thread is parked at the
  // barrier, so no first reference can race the pass; the flag arbitration
  // keeps the release exactly-once regardless. Identity reads the header
  // bytes directly - slab pages stay mapped for the process lifetime, so a
  // freed slot's stamp/generation fields sit in place and a mismatch retires
  // the entry (the old per-entry SafeReadQword mach trap cost ~470ns per
  // entry and made any accumulate-then-classify design untenable); the freed
  // slot itself is only ever probed through its ASan shadow bytes, never
  // dereferenced.
  std::vector<NewbornRec> batch;
  {
    std::lock_guard<std::mutex> lock(newbornMutex_);
    batch.swap(newbornPendingList_);
  }
  std::vector<GcHeader *> releasePins;  // referenced newborns: release the pin's unit
  for (const NewbornRec &rec : batch) {
    GcHeader *h = rec.h;
    // Freed-slot guard BEFORE the identity read: an eagerly un-pinned newborn
    // (the first reference's flag arbitration released the pin's unit and the
    // RC path ran the destroy) leaves the entry naming a freed-unreused slot,
    // and the poison layer seals [8..slotSize) at free - the plain read below
    // would shadow-fault before the stamp compare could retire the entry (the
    // prune use-after-poison crash on the fibonacci smoke). Probe the shadow
    // bytes only (never the slot); a freed-then-reused slot is unpoisoned but
    // carries the free-time generation bump, so the stamp/gen check retires
    // it. A live slot is always unpoisoned - no false retire.
    if (memdbg::MemDebugOn() && slab_.AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
      continue;
    }
    // Identity in one plain read (bytes 8..15): the registered stamp
    // (offset 9) and the candidate generation (10..11) - a freed-then-reused
    // slot carries a bumped generation, an unreused freed slot lost its
    // stamp at free (FreeObject clears flags; the stamp lives in the same
    // header region the free path rewrites... the poison paint starts at
    // offset 8, so a freed-unreused slot reads poisoned bytes here and
    // fails the stamp compare - either way the entry retires).
    uint64_t probe = 0;
    std::memcpy(&probe, reinterpret_cast<const uint8_t *>(h) + 8, sizeof(probe));
    if (((probe >> 8) & 0xff) != kRegisteredStamp || ((probe >> 16) & 0xffff) != rec.gen) {
      continue;
    }
    if ((h->sweepGrace.load(std::memory_order_relaxed) & kBirthPinFlag) == 0) {
      // First reference already released the pin through the flag
      // arbitration - the entry's classification work is done.
      continue;
    }
    const uint64_t rc = h->refcount.load(std::memory_order_relaxed) & ~kInternedFlag;
    if (rc == 0) {
      // Died inside the round (a round-internal release drove it to zero;
      // the destroy is claim-deferred into EndSweep). The pin's unit died
      // with the object - drop the entry.
      continue;
    }
    if (rc == 1) {
      // Abandoned newborn: keep the birth pin and LEAK the object until VM
      // teardown (ReleaseAll frees the heap wholesale). Destroying here is
      // unsafe by construction: native handout windows (module API LangSlot
      // holders, non-participant I/O threads) can borrow a just-created
      // object across rounds without any refcount edge or barrier
      // participation, and a destroy under such a borrow is the
      // premature-free family (the pty/stdout churn crashes). Abandonment
      // only happens on exception paths mid-construction, so the leak is
      // bounded and rare. The entry drops: the release mechanism is the
      // flag now, so a late first reference releases the pin without any
      // registry lookup.
      h->sweepGrace.fetch_and(~kBirthPinFlag, std::memory_order_acq_rel);
      abandonedNewborns_.fetch_add(1, std::memory_order_relaxed);
      continue;
    }
    // Referenced newborn that never took the eager release: release the
    // pin's unit (flag clear precedes the unref so GcUnrefImpl's candidacy
    // check sees the release as a real decrement).
    h->sweepGrace.fetch_and(~kBirthPinFlag, std::memory_order_acq_rel);
    releasePins.push_back(h);
  }
  for (GcHeader *h : releasePins) {
    GcUnref(h);
  }
  roundAcc_.abandonedNewborns = abandonedNewborns_.load(std::memory_order_relaxed);
  newbornPending_.store(0, std::memory_order_relaxed);
}

}  // namespace vm
}  // namespace lang
