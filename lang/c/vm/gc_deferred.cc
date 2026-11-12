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
// observation window for the deferred-pin drain (the DRAIN-DEAD family) -
// queued vs dropped entries and the drain's ticket outcomes.
bool DrDebugOn() {
  static const bool on = memdbg::GcStatsConfig().sweep;
  return on;
}
std::atomic<uint64_t> dbgDrQueued{0};
std::atomic<uint64_t> dbgDrSkipPinned{0};
std::atomic<uint64_t> dbgDrSkipPending{0};
std::atomic<uint64_t> dbgDrGhost{0};
std::atomic<uint64_t> dbgDrStale{0};
}  // namespace

void GcCollector::DeferDataChildRelease(GcHeader *h) {
  // Island/sweep-pinned children (rc == 0x7FFFFFFF, see the reclamation
  // passes) are freed with their pins abandoned: a pending entry naming one
  // would outlive the object - and once the slot is reused, the drain's
  // flag ticket can no longer tell the dead entry from the NEW occupant's
  // flag, so it would release a unit belonging to a live object (the ABA
  // that surfaces as teardown freelist corruption). The pin unit dies with
  // the island - skip the entry.
  if (h->refcount.load(std::memory_order_relaxed) == 0x7FFFFFFF) {
    if (DrDebugOn()) {
      dbgDrSkipPinned.fetch_add(1, std::memory_order_relaxed);
    }
    return;
  }
  // Liveness marker + dedup (see kPendingPinFlag): FreeObject clears the
  // flag, so a drain entry whose object the same round's sweep/verdict
  // collected is skipped instead of unrefing freed memory. The dedup matters
  // for SOUNDNESS: a second entry for the same pin would dereference the
  // child at drain time AFTER the first entry's unref freed it (the drain's
  // fetch_and on freed memory). One flag, one entry, one release.
  if ((h->sweepGrace.fetch_or(kPendingPinFlag, std::memory_order_acq_rel) & kPendingPinFlag) != 0) {
    if (DrDebugOn()) {
      dbgDrSkipPending.fetch_add(1, std::memory_order_relaxed);
    }
    return;  // already pending - the first entry owns the release
  }
  if (DrDebugOn()) {
    dbgDrQueued.fetch_add(1, std::memory_order_relaxed);
  }
  // Thread-local batch (same shape as the candidate buffer): container churn
  // detaches children on every destroy - a per-detach mutex would tax the
  // hot path (container-churn benchmarks regressed measurably); the batch
  // amortizes the lock to one acquisition per kNewbornBatchFlush detaches.
  if (EmbedTeardown()) {
    // Host teardown: the thread-local batch's destructor may already have
    // run - push directly under the mutex.
    std::lock_guard<std::mutex> lock(dataReleaseMutex_);
    pendingDataReleases_.push_back(h);
    return;
  }
  auto &batch = DataReleaseBatch().batch;
  batch.push_back(h);
  if (batch.size() < kDataReleaseBatchFlush) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(dataReleaseMutex_);
    pendingDataReleases_.insert(pendingDataReleases_.end(), batch.begin(), batch.end());
  }
  batch.clear();
  // Volume cap: pending children sit on the all-objects list and inflate the
  // incremental live count the adaptive threshold scales with - unbounded
  // pending growth would feed back into a higher threshold and starve the
  // very rounds that drain it (the churn-ratchet face). Past the cap, ask
  // for a drain-only round: cheap, and it releases the pins.
  if (pendingDataReleases_.size() > kPendingDataReleaseCap && vm_ != nullptr) {
    vm_->HandleGcThreshold(true);
  }
}

void GcCollector::FlushThreadDataReleaseBatch() {
  auto &wrap = DataReleaseBatch();
  if (wrap.batch.empty()) {
    return;
  }
  std::lock_guard<std::mutex> lock(dataReleaseMutex_);
  pendingDataReleases_.insert(pendingDataReleases_.end(), wrap.batch.begin(), wrap.batch.end());
  wrap.batch.clear();
}

bool GcCollector::PendingDataReleasePressure() {
  std::lock_guard<std::mutex> lock(dataReleaseMutex_);
  return pendingDataReleases_.size() > kPendingDataReleaseCap;
}

bool GcCollector::HasPendingDataReleases() {
  {
    std::lock_guard<std::mutex> lock(dataReleaseMutex_);
    if (!pendingDataReleases_.empty()) {
      return true;
    }
  }
  return !DataReleaseBatch().batch.empty();
}

// TLS-batch destructor: the last-chance flush for a thread that exits
// without another drain (worker teardown, pool thread). The collector is a
// leaked singleton, so the mutex is always valid here.
GcCollector::DataReleaseBatchWrap::~DataReleaseBatchWrap() {
  if (batch.empty()) {
    return;
  }
  std::lock_guard<std::mutex> lock(GcCollector::instance().dataReleaseMutex_);
  GcCollector::instance().pendingDataReleases_.insert(GcCollector::instance().pendingDataReleases_.end(), batch.begin(),
                                                      batch.end());
  batch.clear();
}

void GcCollector::DrainPendingDataReleases() {
  // Fold this thread's deferred-batch residue in first: a drain without it
  // would miss children detached since the last flush on this thread.
  FlushThreadDataReleaseBatch();
  if (DrDebugOn()) {
    std::fprintf(stderr,
                 "[DRDBG] totals queued=%llu skipPinned=%llu skipPending=%llu ghost=%llu stale=%llu pendingNow=%zu\n",
                 (unsigned long long)dbgDrQueued.load(std::memory_order_relaxed),
                 (unsigned long long)dbgDrSkipPinned.load(std::memory_order_relaxed),
                 (unsigned long long)dbgDrSkipPending.load(std::memory_order_relaxed),
                 (unsigned long long)dbgDrGhost.load(std::memory_order_relaxed),
                 (unsigned long long)dbgDrStale.load(std::memory_order_relaxed), pendingDataReleases_.size());
  }
  std::vector<GcHeader *> pending;
  {
    std::lock_guard<std::mutex> lock(dataReleaseMutex_);
    pending.swap(pendingDataReleases_);
  }
  for (GcHeader *h : pending) {
    // Stale-entry gate FIRST, before any header touch: an entry whose child
    // already died (free-site canary intact) names memory that may have been
    // REUSED - the flag ticket below would then read or clear the NEW
    // occupant's pending-pin state (the silent wrong-ticket / wrong-unref
    // shape behind the DRAIN-DEAD busts on the pool-thread safepoint UT).
    // The probe reads shadow/canary only, never live-slot semantics, so it
    // is safe on freed memory. Under a plain release build (no canary paint)
    // the gate is inert and the drain keeps the ticket-only discipline.
    if (memdbg::MemDebugOn() || memdbg::DeadRefOn()) {
      uint64_t canary = 0;
      if (lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &canary) && slab().DeadRefCanaryHit(h, &canary)) {
        if (DrDebugOn()) {
          dbgDrStale.fetch_add(1, std::memory_order_relaxed);
        }
        continue;
      }
    }
    // Dead-child probe (AL_DEAD_REF): a pending entry whose child already
    // died (free-site canary present) means the pin accounting lost a unit.
    if (memdbg::DeadRefOn()) {
      uint64_t canary = 0;
      if (lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(h) + 8, &canary) && slab().DeadRefCanaryHit(h, &canary)) {
        std::fprintf(stderr, "[DRAIN-DEAD] pending release on freed child: h=%p type=%d\n", (void *)h, (int)h->type);
        std::fflush(stderr);
        *(volatile int *)0 = 0;
      }
    }
    // Release-ticket discipline: a same-round sweep/verdict collection
    // cleared the flag via FreeObject - the pin's memory is gone, skip. A
    // flag already clear at drain time (ghost) means the object's flag was
    // wiped without its entry being consumed - the wedge signature the
    // sweep-grace accumulation face produced.
    if ((h->sweepGrace.fetch_and(~kPendingPinFlag, std::memory_order_acq_rel) & kPendingPinFlag) == 0) {
      if (DrDebugOn()) {
        dbgDrGhost.fetch_add(1, std::memory_order_relaxed);
      }
      continue;
    }
    GcUnrefNoCandidate(h);
  }
}

void GcCollector::RequestDeferredPressureRound() {
  if (vm_ != nullptr) {
    // Drain-only round: retired buffers return to the slab without any
    // mark/sweep - allocator churn must not demand full collections.
    vm_->HandleGcThreshold(true);
  }
}

// Deferred container-buffer frees (see SlabAllocator::DeferFree). The list
// is drained at every collection quorum, so it holds at most one round of
// deallocations.
//
// Double-retire detection uses a retired marker written into the buffer's
// (already destroyed) payload instead of scanning the list: container
// churn between two quorums routinely retires hundreds of thousands of
// buffers, and a per-push scan over that list is quadratic - benchmark
// loops with per-iteration container allocation ground to a multi-minute
// halt inside this lock. The buffer is exclusively owned by the deferred
// list between retire and drain, so its first qword is free real estate;
// the drain clears the marker before the freelist takes the memory back.
void SlabAllocator::DeferFree(void *ptr, size_t size) {
  std::lock_guard<std::mutex> lock(pageMutex_);
  if (ptr != nullptr && size >= sizeof(uint64_t)) {
    auto *stamp = reinterpret_cast<volatile uint64_t *>(ptr);
    if (*stamp == kDeferredRetireMagic) {
      std::fprintf(stderr, "[SLABDEFER] double retire: ptr=%p size=%zu (a container buffer deallocated twice)\n", ptr,
                   size);
      std::fflush(stderr);
      // Controlled bust: the abort forensics dump carries the second
      // deallocator's native backtrace (the culprit).
      *(volatile int *)0 = 0;
    }
    *stamp = kDeferredRetireMagic;
  }
  deferredFrees_.emplace_back(ptr, size);
  deferredBytes_.fetch_add(size, std::memory_order_relaxed);
  // Volume-driven round request: string-payload and container churn retires
  // buffers without any GcNew (in-place appends realloc through SlabAlloc
  // directly), so the object threshold sees none of this volume. Past the
  // pressure cap, ask for a safepoint round - the quorum barrier is the only
  // safe drain point. The load is relaxed and the collector's request path
  // coalesces, so firing this on every push past the cap is one atomic load
  // on the hot path.
  if (deferredBytes_.load(std::memory_order_relaxed) > GcCollector::kDeferredBytesPressureCap) {
    GcCollector::instance().RequestDeferredPressureRound();
  }
}

void SlabAllocator::DrainDeferredFrees() {
  std::vector<std::pair<void *, size_t>> deferred;
  {
    // Swap the list out under the lock; Free must run UNLOCKED (it takes
    // pageMutex_ internally - a recursive lock here would self-deadlock).
    std::lock_guard<std::mutex> lock(pageMutex_);
    if (deferredFrees_.empty()) {
      return;
    }
    deferred = std::move(deferredFrees_);
    deferredFrees_.clear();
    deferredBytes_.store(0, std::memory_order_relaxed);
    // Clear the retired markers before the buffers go back: a slot reused
    // from the freelist must never start life looking retired, or its own
    // eventual retire would read as a double retire.
    for (auto &d : deferred) {
      if (d.first != nullptr && d.second >= sizeof(uint64_t)) {
        *reinterpret_cast<volatile uint64_t *>(d.first) = 0;
      }
    }
  }
  for (auto &d : deferred) {
    Free(d.first, d.second);
  }
}

}  // namespace vm
}  // namespace lang
