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

#ifndef __VM_GC_SLAB_H__
#define __VM_GC_SLAB_H__

#include "vm/gc_types.h"

namespace lang {
namespace vm {

// ========== SlabAllocator ==========
//
// Size-classed slab allocator for GC objects. Each size class has a bucket
// with a slab-page pool (64 KB chunks carved into same-sized slots) and a
// per-thread freelist cache. Alloc pops from the thread cache (or carves a
// new page under the page mutex when the cache runs dry); Free pushes back
// to the thread cache. No malloc/free/trim on the hot path - memory is
// reused indefinitely within the slab. Slab pages are reclaimed by the OS
// at process exit (see ~GcCollector). Thread-safe: the hot
// path touches only thread-local state, page carving is mutex-guarded.
//
// Size classes (determined at compile time from sizeof(T)):
//   0:  64 B  - GcString (64)
//   1:  96 B  - List (88), Dict (72), Set (72)
//   2: 128 B  - HeapFrame (128), ExceptionInfo (112)
//   3: 176 B  - Object (168)
// Larger sizes fall back to malloc/free.

class SlabAllocator {
 public:
  void *Alloc(size_t size) {
    int idx = BucketIndex(size);
    if (idx < 0) {
      memdbg::RecordSlabOp(memdbg::SlabOp::MallocFallback, 0, 0, size);
      mallocAllocBytes_.fetch_add(size, std::memory_order_relaxed);
      mallocAllocs_.fetch_add(1, std::memory_order_relaxed);
      auto *p = std::malloc(size);
      if (p == nullptr) {
        throw std::bad_alloc();
      }
      return p;
    }
    FreeNode **cache = ThreadCache();
    FreeNode *node = cache[idx];
    if (node != nullptr) {
      // Recorded BEFORE the linkage read: the SEGV handler's slab trace must
      // name the operation that dereferenced a wild node.
      memdbg::RecordSlabOp(memdbg::SlabOp::CachePop, (uint64_t)idx, reinterpret_cast<uint64_t>(node), size);
      // Pop-time linkage sanity: a stale write into a cache-resident slot
      // corrupts exactly the FreeNode linkage at offset 0 and faults one pop
      // later on an unmapped "next" (the FA-class crash captured this shape).
      // Validate the head BEFORE the deref, then the new head after it: two
      // compares on the hot path; the slow path only runs on a failed fast
      // check and revalidates against the authoritative page lists before
      // busting, so a concurrently carved page cannot false-positive.
      if (!CacheLinkSane(idx, node)) {
        SlowCheckOrBust(idx, nullptr, node);
      }
      FreeNode *next = node->next;
      if (!CacheLinkSane(idx, next)) {
        SlowCheckOrBust(idx, node, next);
      }
      cache[idx] = next;
      CacheLen()[idx]--;
      // Master gate: the handout-side forensics (unpoison + stale-write
      // detector) collapse to nothing when AL_MEM_DEBUG turns the layer off.
      // AL_DEAD_REF keeps the stale-write detector alone: a cache-resident
      // slot whose canary was rewritten between free and pop took a stale
      // write while freed, and the surviving qword names the writer.
      if (memdbg::MemDebugOn() || memdbg::DeadRefOn()) {
        if (memdbg::MemDebugOn()) {
          // Unpoison at handout (the poisoned window [8..size) becomes the
          // object's writable memory again) BEFORE the stale-write check reads it.
          AsanUnpoisonRange(reinterpret_cast<char *>(node) + 8, buckets_[idx].slotSize - 8);
        }
        // Stale-write detector (see Free): a cache-resident slot whose
        // free-site canary was rewritten between free and pop took a stale
        // write while freed. The surviving qword is the writer's fingerprint.
        if (size >= 16) {
          const uint64_t w = ((const uint64_t *)node)[1];
          if (w != kCanaryQword) {
            BustNote(7, (uint64_t)idx, reinterpret_cast<uint64_t>(node));
            uint64_t q0 = 0, q2 = 0, q3 = 0;
            lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(node), &q0);
            lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(node) + 16, &q2);
            lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(node) + 24, &q3);
            std::fprintf(stderr, "[SLABSTALE] stale write into freed slot: ptr=%p bucket=%d size=%zu got=0x%016llx\n",
                         reinterpret_cast<void *>(node), idx, size, (unsigned long long)w);
            std::fprintf(stderr, "[SLABSTALE] link=%016llx [+16]=%016llx [+24]=%016llx pageMin=%llx pageMax=%llx\n",
                         (unsigned long long)q0, (unsigned long long)q2, (unsigned long long)q3,
                         (unsigned long long)buckets_[idx].pageMin.load(std::memory_order_relaxed),
                         (unsigned long long)buckets_[idx].pageMax.load(std::memory_order_relaxed));
            {
              auto &ring = FreeSiteRing();
              int found = 0;
              for (size_t i = 0; i < kFreeSiteRingSize && found < 4; ++i) {
                const auto &e = ring.entries[i];
                const uint64_t ePtr = e.ptr.load(std::memory_order_relaxed);
                const uint64_t eRa = e.ra.load(std::memory_order_relaxed);
                if (ePtr == reinterpret_cast<uint64_t>(node) && eRa != 0) {
                  std::fprintf(stderr, "[SLABSTALE] freed by ra=%p size=%zu\n", reinterpret_cast<void *>(eRa),
                               static_cast<size_t>(e.size.load(std::memory_order_relaxed)));
                  ++found;
                }
              }
              if (found == 0) {
                std::fprintf(stderr, "[SLABSTALE] freed by: (not in ring)\n");
              }
            }
            std::fflush(stderr);
            *(volatile int *)0 = 0;
          }
        }
      }
      return node;
    }
    if (memdbg::SlabThreadTraceOn() && idx == 1) {
      static thread_local uint64_t rsSeq = 0;
      if (++rsSeq % 500 == 1) {
        std::fprintf(stderr, "[SLABTHR] refill b=1 size=%zu tid=%llu\n", size, SlabDiagTid());
      }
    }
    return Refill(idx, cache);
  }

  // Deferred free (M:N concurrency safety): SlabAlloc-backed container
  // buffers (attrs maps, dict entries) are deallocated by the thread that
  // owns the container while ANOTHER thread may still be walking the same
  // memory (an unsynchronized attrs Find on a shared receiver). Returning
  // the buffer to the slab immediately let that walk read freed, poisoned
  // memory and let a stale Slot write corrupt the thread-cache linkage
  // (the FA/tide dead-object family). Retire the buffer instead and free
  // it at the next GC quorum, when every ALang thread is parked and no
  // reader can be mid-walk.
  void DeferFree(void *ptr, size_t size);
  void DrainDeferredFrees();
  // Bytes currently sitting in the deferred list (relaxed load; the value
  // only steers GC request coalescing, so a slightly stale read is fine).
  size_t DeferredBytes() const { return deferredBytes_.load(std::memory_order_relaxed); }

  // ASan manual poisoning (no-ops without an ASan build): freed slots are
  // poisoned [8..size) - the linkage qword [0..8) stays writable for the
  // freelist chain - and unpoisoned at every handout, so the FIRST stale
  // write into freed slab memory aborts with the writer's stack. The poison
  // state is part of the slot lifecycle and must hold at every transition:
  //   live (handed out)          -> unpoisoned
  //   freed -> thread cache      -> [8..size) poisoned, canary at [8..16)
  //   cache -> shared (surplus)  -> SealSharedSlot lifts the window, repaints
  //                                 the canary, restores [8..size) poison
  //   carved / trap-released     -> SealSharedSlot establishes the same
  //                                 [8..size) poison as a Free release
  //   shared -> cache (refill)   -> unchanged; the canary check runs under a
  //                                 transient window unpoison (CheckCanaryChain)
  //   cache/shared -> handout    -> fully unpoisoned before the object memory
  //                                 is returned
  // The trap-mode quarantine composes (poison is metadata - the trapped
  // slot's bytes stay untouched for the mprotect forensics). Detector paths
  // that read a possibly-poisoned slot either unpoison first (stale-write
  // check after the pop-side unpoison, canary chain) or probe the poison and
  // bust without the raw read ([SLABDBL]); the crash dumps read through the
  // kernel-side SafeReadQword and never touch the shadow.
  static void AsanPoisonRange(void *ptr, size_t bytes);
  static void AsanUnpoisonRange(void *ptr, size_t bytes);
  // True when any byte of the range is currently poisoned (no-op false
  // without an ASan build). Lets detector paths test the freed-slot poison
  // without shadow-faulting on a raw read. Public: walk-side stale-slot
  // probes (the verdict reverse-map build) use it before their first
  // target deref.
  static bool AsanProbeRange(void *ptr, size_t bytes);

  void Free(void *ptr, size_t size) {
    int idx = BucketIndex(size);
    if (idx < 0) {
      memdbg::RecordSlabOp(memdbg::SlabOp::MallocFallback, 0, reinterpret_cast<uint64_t>(ptr), size);
      mallocFreeBytes_.fetch_add(size, std::memory_order_relaxed);
      mallocFrees_.fetch_add(1, std::memory_order_relaxed);
      std::free(ptr);
      return;
    }
    FreeNode **cache = ThreadCache();
    uint32_t *lens = CacheLen();
    auto *node = static_cast<FreeNode *>(ptr);
    memdbg::RecordSlabOp(memdbg::SlabOp::FreePush, (uint64_t)idx, reinterpret_cast<uint64_t>(ptr), size);
    if (memdbg::MemDebugOn()) {
      memdbg::RecordFree(reinterpret_cast<uint64_t>(ptr));
    }
    // Wild-pointer guard (before ANY read of the slot): a Free argument that
    // is misaligned or outside the bucket's page span is not a live
    // allocation base. The FA Join/ScanDir crashes called Free with the
    // canary constant itself - a stale buffer pointer read out of an
    // already-freed List - and the detector's own canary read then faulted
    // uncontrolled. Bust at the call site instead: the controlled dump's
    // backtrace IS the freeing code (the writer capture).
    if (!CacheLinkSane(idx, ptr)) {
      SlowCheckOrBustWild(idx, ptr, size);
    }
    static const bool verifyOn = std::getenv("AL_SLAB_VERIFY") != nullptr;
    // Double-free + stale-write detector (default on): every cache-push free
    // paints one canary qword at offset [8..16) - unconditionally, including
    // sub-16-byte allocations (their slot padding is not owned by the dead
    // allocation). Two validations fall out of that invariant:
    //   - free-side (size >= 16 only - the dying allocation must own the
    //     window): an intact canary qword means this slot was already freed -
    //     the premature-release family's net refcount underflow (the FA
    //     ScanDir crash: a dead List's intElements destructor re-ran on a
    //     canaried slot and freed the canary constant as a pointer). Under
    //     ASan the poison probe below catches EVERY re-free regardless of
    //     size: a released slot is poisoned, a live slot is unpoisoned.
    //     Sub-16 re-frees stay blind by design on non-ASan builds; GC objects
    //     are all >= 64 bytes.
    //   - alloc-side (size >= 16): a cache-resident slot whose canary qword
    //     was REWRITTEN between free and pop is a stale write into freed
    //     memory - the silent-corruption class (FA's UTF-8 stream damage)
    //     that the shared-freelist canary and the chain walk cannot see. The
    //     surviving value IS the writer's write.
    // Cost: one store per free, one load + compare per alloc.
    // The probe precedes the raw read: under ASan the qword sits under the
    // Free-release poison, and the plain read would shadow-fault before the
    // controlled bust. Poisoned payload == already freed; a live slot is
    // always unpoisoned (its padding included), so no false positive. The
    // wild-pointer guard above already bounded ptr to mapped slab memory.
    if ((memdbg::MemDebugOn() || memdbg::DeadRefOn()) &&
        (AsanProbeRange(static_cast<char *>(ptr) + 8, sizeof(uint64_t)) ||
         (((const uint64_t *)ptr)[1] == kCanaryQword && size >= 16))) {
      BustNote(6, (uint64_t)idx, reinterpret_cast<uint64_t>(ptr));
      std::fprintf(stderr, "[SLABDBL] double free: ptr=%p bucket=%d size=%zu\n", ptr, idx, size);
      std::fflush(stderr);
      *(volatile int *)0 = 0;
    }
    // Free-site ring (AL_DEAD_REF): the stale-write detector busts at the
    // POP site; the ring names the code that freed the slot the writer
    // struck, which is the object identity half of the attribution.
    if (memdbg::DeadRefOn()) {
#if defined(_MSC_VER)
      void *alFreeRa = _ReturnAddress();
#else
      void *alFreeRa = __builtin_return_address(0);
#endif
      // Lock-free record (relaxed): the ring is lossy diagnostics, torn or
      // racing entries are acceptable - same contract as the free/ref rings.
      // The old per-free global mutex serialized every worker's frees behind
      // one lock and dominated sys time under M:N churn (futex storms).
      auto &ring = FreeSiteRing();
      auto &entry = ring.entries[ring.seq.fetch_add(1, std::memory_order_relaxed) & (kFreeSiteRingSize - 1)];
      entry.ptr.store(reinterpret_cast<uint64_t>(ptr), std::memory_order_relaxed);
      entry.size.store(size, std::memory_order_relaxed);
      entry.ra.store(reinterpret_cast<uint64_t>(alFreeRa), std::memory_order_relaxed);
    }
    if (memdbg::MemDebugOn() || memdbg::DeadRefOn()) {
      ((uint64_t *)ptr)[1] = kCanaryQword;  // free-site canary for both detectors
    }
    // Trap mode implies verification: a foreign or wrong-bucket Free would
    // poison the quarantine accounting (and the protect-time presence
    // verification) with an address that belongs to another bucket - bust it
    // at the free site instead, in the writer's own context.
    static const bool verifyHere = memdbg::MemDebugOn() && (verifyOn || TrapOn());
    if (verifyHere) {
      VerifyPtr(idx, ptr, size);
    }
    if (memdbg::MemDebugOn()) {
      // ASan poison [8..size): the linkage qword [0..8) stays writable for the
      // freelist chain; everything else faults on the first stale write. The
      // trap-mode quarantine composes (poison is metadata - the trapped slot's
      // bytes stay untouched for the mprotect forensics).
      AsanPoisonRange(static_cast<char *>(ptr) + 8, buckets_[idx].slotSize - 8);
    }
    if (TrapOn()) {
      // AL_SLAB_TRAP=1: quarantine instead of reuse - the slot's memory is
      // left untouched so a stale write into it can be trapped by the page
      // protection (TrapNoteFree). Trapped pages return to circulation at
      // the next GC round's ReleaseTrappedPages.
      TrapNoteFree(idx, ptr);
      return;
    }
    node->next = cache[idx];
    cache[idx] = node;
    if (memdbg::SlabThreadTraceOn() && idx == 1) {
      static thread_local uint64_t ftSeq = 0;
      if (++ftSeq % 2000 == 1) {
        std::fprintf(stderr, "[SLABTHR] free-push b=1 tid=%llu seq=%llu\n", SlabDiagTid(), (unsigned long long)ftSeq);
      }
    }
    // Without an overflow return the per-thread cache is a one-way trap:
    // slots freed by one thread are invisible to every other thread, so in
    // the M:N runtime (worker threads allocate coroutine objects, the main
    // thread's GC sweep frees them) the freeing thread hoards every freed
    // slot while allocating threads keep carving fresh slab pages - RSS then
    // grows by cumulative cross-thread handoffs instead of the peak live
    // set. Past a fixed high water mark, return the surplus half of the
    // cache to the bucket's shared freelist so other threads reuse it.
    if (++lens[idx] <= kCacheHighWater) {
      return;
    }
    ReturnSurplus(idx, cache, lens);
  }

  size_t PageCount() const {
    size_t total = 0;
    for (const auto &b : buckets_) {
      total += b.pageCount.load(std::memory_order_relaxed);
    }
    return total;
  }

  // Bytes the GC heap currently holds from the OS: reserved slab pages (64 KB
  // each; freed slots go back to the freelist, pages are never returned) plus
  // the still-live malloc fallback for oversized buffers. This is the leak
  // signal for the mem_suite ASan verdict - __sanitizer_get_current_allocated_
  // bytes is unusable there (the MSVC runtime's counter collapses to ~0 after
  // any large free, and mmap'd slab pages are invisible on Linux).
  size_t ReservedBytes() const { return PageCount() * kSlabPageSize + MallocAllocBytes() - MallocFreeBytes(); }

  size_t MallocAllocBytes() const { return mallocAllocBytes_.load(std::memory_order_relaxed); }
  size_t MallocFreeBytes() const { return mallocFreeBytes_.load(std::memory_order_relaxed); }
  size_t MallocAllocs() const { return mallocAllocs_.load(std::memory_order_relaxed); }
  size_t MallocFrees() const { return mallocFrees_.load(std::memory_order_relaxed); }

  // Shared-freelist integrity walk (default on; AL_SLAB_VERIFY=0/1 disables,
  // see the gate below). Since the bounded refill (kRefillBatch) the shared
  // freelist holds thousands of slots for long stretches, so a stale write
  // into a freed slot - a premature GC free whose object is still referenced -
  // lands on a freelist node's next pointer far more often than it used to,
  // and only much later faults as a wild deref inside Refill. This walk
  // surfaces that corruption at the next GC round instead: every node must
  // live inside THIS bucket's slab pages, and the chain must terminate
  // within the bucket's total slot capacity (cycle / duplicate detection).
  // Deliberate null deref on violation so the crash handler dumps the stack.
  // Returns the total nodes walked (the GC round ring records it).
  uint64_t VerifySharedFreelists();

  // Page-ledger conservation audit (AL_SLAB_VERIFY=2, trap mode only):
  // every slot of every page must sit in exactly one of three ledgers -
  // live (page->liveCount), the shared freelist (page->freelistCount), or
  // the quarantine. A page whose ledger sum misses slotsPerPage has slots
  // no ledger claims (or double-claimed) - the free-site accounting gap
  // the premature-free family audit hunts. Returns the gap-page count.
  uint64_t VerifyPageLedgers();
  // Shared-freelist node count for one bucket ([SLABLIVE] diagnostics):
  // walks the chain under the CALLER's pageMutex_ hold (EmitStatsTrace runs
  // barrier-quiesced). Returns -1 only for an out-of-range bucket.
  int64_t SharedFreelistLen(int idx);
  // Calling thread's per-bucket cache lens ([SLABLIVE] diagnostics; plain
  // TLS reads - EmitStatsTrace runs on the collector thread mid-round).
  void ThreadCacheLens(uint64_t *out12);
  // Progress-counter hook for the verify walk (see the GcCollector ctor).
  void SetProgressTick(std::atomic<uint64_t> *tick) { progressTick_ = tick; }

  // Verify the CALLING thread's own cache chains at safepoint arrival: this
  // is the residency neither the shared-freelist walk nor the canary window
  // can see. A stale write into a cache-parked slot corrupts a next pointer
  // that only this thread's Alloc pops - the FA-class crash surfaced exactly
  // there (GcNew inside the cache-pop fast path) with both shared-freelist
  // guards silent. Runs once per GC round per arriving thread, bounded by
  // kCacheHighWater per bucket, under pageMutex_ (reads the page lists).
  void VerifyThreadCaches();

  // Crash forensics emit (called by the SEGV/abort handler on the faulting
  // thread): the thread's last slab operation, per-bucket cache lens and the
  // shared bucket heads/pages. Plain unlocked reads - diagnostic only.
  void EmitCrashTrace();

// Sweep-live island scan raw pass (forensic): search every bucket page's
// slot bytes for the 8-byte needle (a victim pointer held by a
// SlabAlloc-backed container). Returns the total hit count and records up
// to maxHits (page, byteOffset) pairs. pageMutex_-guarded; runs at the
// safepoint barrier with the heap quiesced. The no_sanitize attribute must
// sit on the DECLARATION: the definition-site attribute alone does not
// suppress instrumentation for out-of-line member functions, and retired
// slab pages are malloc-freed (ASan-poisoned) - an instrumented load there
// aborts the forensics it exists to run.
#if defined(_MSC_VER) && !defined(__clang__)
#define LANG_GC_NO_SANITIZE __declspec(no_sanitize_address)
#else
#define LANG_GC_NO_SANITIZE __attribute__((no_sanitize("address")))
#endif
  LANG_GC_NO_SANITIZE int SweepLiveRawScan(uint64_t needle, uint64_t *hits, int maxHits);
  // Dead-object bust variant of the raw scan: runs WITHOUT pageMutex_ (the
  // bust path may already hold slab-internal locks - re-locking there
  // self-deadlocks) and hops the page chain with the crash dump's safe-read
  // primitive so a concurrently carved or retired page cannot fault the
  // forensics. Slot-area reads are plain copies: pages stay mapped for the
  // allocator's lifetime and a torn qword costs a false negative at worst.
  LANG_GC_NO_SANITIZE int SweepLiveRawScanUnlocked(uint64_t needle, uint64_t *hits, int maxHits);

  // Records a slab-integrity bust (canary / chain / cache / foreign-free)
  // into the crash-time history ring (defined in memdbg.cc) before the
  // deliberate null deref, so the crash dump shows WHEN the corruption was
  // first observed relative to the GC rounds.
  static void BustNote(uint64_t kind, uint64_t bucket, uint64_t node);

  // ---------- AL_SLAB_TRAP=1: mprotect page trap (diagnostic, off by default) ----------
  //
  // Freed slots are quarantined instead of reused; a page whose every slot is
  // trapped is mprotect(PROT_READ)'d, so a stale write into any of its slots
  // faults IN THE WRITER'S CONTEXT - the abort forensics name the writer's
  // native stack and the VM frame snapshot names its coroutine. Trapped pages
  // return to circulation at the next GC round (ReleaseTrappedPages), which
  // bounds the trapped memory to one round's free volume. The alloc/free hot
  // paths pay one branch and (in trap mode) one relaxed fetch_add per free;
  // when the env is unset the trap is inert.

  struct SlabPage {
    SlabPage *next;
    // AL_SLAB_TRAP=1 trap bookkeeping: count of this page's slots currently
    // handed out to live objects (a page whose last live slot is freed is
    // mprotect(PROT_READ)'d, so a stale write into any of its slots faults
    // in the WRITER's context). Tracking live residency - rather than raw
    // free events - keeps churny pages with live slots from re-attempting
    // the protection walk on every free, and lets a page whose dead slots
    // sit partly in the quarantine and partly on the shared freelist still
    // complete its trap cycle. Maintained under pageMutex_ (every trap-mode
    // handout and free runs there). Always present so the page layout is
    // identical in every build; written only when the trap is on.
    uint32_t liveCount{0};
    // Trap bookkeeping: how many of this page's slots are currently on the
    // bucket's shared freelist (carve leftovers, quarantine-overflow seals,
    // wholesale release re-lists). Maintained under pageMutex_ next to
    // liveCount. With liveCount == 0 AND freelistCount == 0 every slot of
    // the page is provably in the quarantine - each free pushed it there,
    // nothing hands quarantine slots out, and no slot sits on the freelist -
    // so the page can be mprotected WITHOUT the per-event
    // O(quarantine)+O(freelist) presence walk and scrub. That walk was
    // quadratic under slot churn: string-churn workloads full-free their
    // carve pages on nearly every free (a page carved for one live string
    // holds its 600+ siblings on the freelist) and each event scanned the
    // whole quarantine (the fs_finalize wall-clock explosion: 26k protect
    // events x ~2.5k-entry scans). A page with freelist residency (partial
    // carve, sealed overflow slots) skips protection: its freelist slots
    // keep serving allocations normally, and its freed slots keep the
    // quarantine's canary / ASan-poison stale-write coverage. Premature-
    // and foreign-free detection stays with the free-site VerifyPtr, the
    // free-site canary and the mark-verify probe layers; a double free
    // breaks the liveCount discipline itself (the count goes negative,
    // skipping protection for that page).
    uint32_t freelistCount{0};
    // Slots carved immediately after this header.
    char *Slots() { return reinterpret_cast<char *>(this) + sizeof(SlabPage); }
  };

  static bool TrapOn();

  static int SlabProtect(void *page, bool protect);

  // Quarantine bookkeeping for one freed slot; protects the page when its
  // last live slot is freed. Runs on the Free path (the live counter and
  // the protection step both take pageMutex_).
  //
  // The protection trigger is the page's live-slot count reaching zero, so
  // churny pages with live slots stay silent. Protection is still gated on
  // a PRESENCE VERIFICATION: a premature-free writer (double or foreign
  // Free) records an entry for memory that is still owned elsewhere, so the
  // verify walk - which demands every slot of the page to be accounted in
  // the shared freelist or the quarantine - skips protection and logs the
  // mismatch as writer evidence.
  void TrapNoteFree(int idx, void *ptr);

  // Protect one fully-cycled full-free page (mprotect read-only + record for
  // the round's release). See TrapNoteFree for the soundness contract.
  void TrapProtectPage(int idx, SlabPage *page);

  // Return the trapped pages to circulation (called from Collect). One round
  // of quarantine bounds the trapped memory to that round's free volume.
  void ReleaseTrappedPages();

  // Diagnostic for the AL_GC_STATS leak probe: one "[GCPAGES]" stderr line
  // with per-bucket slab page counts - shows which size class hoards slots.
  void DumpBucketPages();

  // Public forwarder for dispatch-site receiver guards - see the private
  // AddrPlausible below for the span argument.
  bool AddrPlausiblePublic(const void *p) const { return AddrPlausible(p); }
  // Public forwarders for the dead-object guard in the free-function
  // refcount path (GcUnref) - see the private AsanProbeRange/BustDeadUnref.
  bool AsanProbeRangePublic(void *p, size_t bytes) { return AsanProbeRange(p, bytes); }
  void BustDeadUnrefPublic(void *obj, uint64_t loadedCount) { BustDeadUnref(obj, loadedCount); }
  void BustDeadRefPublic(void *obj, uint64_t loadedCount) { BustDeadRef(obj, loadedCount); }
  // Mark-verify probe (AL_MARK_VERIFY): does the slot at p look FREED? True
  // when the payload is ASan-poisoned (a released slot) or carries the
  // free-site canary at [8..16). Consumed by the mark drain's
  // stale-reference detector (GcCollector::DrainMarkStack): a mark-stack
  // entry whose slot is already freed is a live slot pointing at dead
  // memory - the premature-release crash family caught at mark time, before
  // the attrs walk faults. Probe comes first: reading the canary of a
  // poisoned slot would shadow-fault before the controlled bust.
  bool MarkVerifyLooksFreed(void *p) {
    char *payload = static_cast<char *>(p) + 8;
    if (AsanProbeRange(payload, sizeof(uint64_t))) {
      return true;
    }
    return *reinterpret_cast<const uint64_t *>(payload) == kCanaryQword;
  }
  // Canary dead-object probe (AL_DEAD_REF, release builds): true when the
  // slot carries the free-site canary at [8..16) - a ref op touching freed
  // memory. Safe read so the probe itself never faults; the caller busts
  // with the full attribution chain. See the AsanProbeRangePublic variant.
  bool DeadRefCanaryHit(const void *obj, uint64_t *loadedCount) {
    uint64_t canary = 0;
    if (!lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(obj) + 8, &canary) || canary != kCanaryQword) {
      return false;
    }
    *loadedCount = 0;
    lang::vm::SafeReadQword(reinterpret_cast<uintptr_t>(obj), loadedCount);
    return true;
  }

  // Cheap residency gate for the per-op canary probes: true when `p` falls
  // inside any bucket's carved-page span. Pure pointer compares against the
  // per-bucket pageMin/pageMax bounds (relaxed) - no syscall. Spans may
  // contain holes between a bucket's pages (pages come from independent
  // mmaps); a pointer in a hole faults into the crash-dump handler, which is
  // acceptable forensics for an already-corrupted pointer (and unreachable
  // for healthy runs - a freed slab slot is always inside its page).
  bool InBucketSpan(const void *p) const {
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    for (const auto &b : buckets_) {
      if (a >= b.pageMin.load(std::memory_order_relaxed) && a < b.pageMax.load(std::memory_order_relaxed)) {
        return true;
      }
    }
    return false;
  }

  // Per-op canary probe (GcRef/GcUnref/FreeObject hot paths): residency gate
  // first, then a DIRECT canary read. Direct reads are safe for in-span
  // addresses because slab pages are never unmapped (AllocPage contract) -
  // the SafeReadQword mach trap per ref/unref dominated sys time under M:N
  // churn (~140s sys on a 5-min GC-stress soak). Unbounded forensic walks
  // keep using the SafeReadQword variant above.
  //
  // The probe reads a slot that a concurrent thread may free or reallocate
  // in the same window - unsynchronized BY CONTRACT: a lossy diagnostic that
  // may read stale canaries (missed detections) or flag a live slot as dead
  // (the caller busts into a controlled dump, never trusts the value for
  // refcount arithmetic). The ignore scope marks both reads intentional;
  // see lang/common/tsan_annotate.h.
  bool DeadRefCanaryHitFast(const void *obj, uint64_t *loadedCount) {
    if (!InBucketSpan(obj)) {
      return false;
    }
    AL_TSAN_IGNORE_READS_SCOPE;
    if (*reinterpret_cast<const volatile uint64_t *>(reinterpret_cast<uintptr_t>(obj) + 8) != kCanaryQword) {
      return false;
    }
    *loadedCount = *reinterpret_cast<const volatile uint64_t *>(obj);
    return true;
  }

 private:
  // Verify-walk progress hook (owned by the enclosing GcCollector; may be
  // null for a standalone slab in tests).
  std::atomic<uint64_t> *progressTick_{nullptr};
  // Relaxed atomics: stats counters (mem-suite leak signals), read across
  // threads but never used for synchronization.
  std::atomic<size_t> mallocAllocBytes_{0};
  std::atomic<size_t> mallocFreeBytes_{0};
  std::atomic<size_t> mallocAllocs_{0};
  std::atomic<size_t> mallocFrees_{0};
  struct FreeNode {
    FreeNode *next;
  };

  struct Bucket {
    // Shared freelist leftovers; only touched under pageMutex_ (the per-thread
    // cache drains refills immediately, so this stays empty in steady state).
    FreeNode *freelist{nullptr};
    SlabPage *pages{nullptr};
    size_t slotSize{0};
    size_t slotsPerPage{0};
    std::atomic<size_t> pageCount{0};
    // Page-address bounds (updated by CarveNewSlot under pageMutex_, read
    // relaxed by the pop-time linkage sanity check). A stale bound can only
    // widen the accepted range for one carve window - and the slow-path
    // revalidation against the real page lists makes the check false-positive
    // proof regardless.
    std::atomic<uintptr_t> pageMin{UINTPTR_MAX};
    std::atomic<uintptr_t> pageMax{0};
  };

  static constexpr size_t kSlabPageSize = 64 * 1024;  // 64 KB

  // Free-site ring (AL_DEAD_REF only): {ptr, size, caller return address} of
  // this thread's last frees. The stale-write detector busts at the POP site
  // minutes-of-microseconds after the free; the ring restores the object
  // identity half of the attribution (which code freed the slot the writer
  // struck). Lossy by design - a diagnostic ring, not a ledger. Lock-free
  // (relaxed atomics): torn or racing entries are acceptable, same contract
  // as the free/ref rings - the per-free global mutex serialized every
  // worker's frees and dominated sys time under M:N churn.
  static constexpr size_t kFreeSiteRingSize = 256;
  struct FreeSiteEntry {
    std::atomic<uint64_t> ptr{0};
    std::atomic<uint64_t> size{0};
    std::atomic<uint64_t> ra{0};
  };
  struct FreeSiteRingT {
    std::atomic<uint64_t> seq{0};
    FreeSiteEntry entries[kFreeSiteRingSize] = {};
  };
  static FreeSiteRingT &FreeSiteRing() {
    // Leaky singleton: the diagnostic state intentionally lives until process
    // exit so frees running after static teardown (TLS thread-cache flushes,
    // late deferred releases during embedded-VM shutdown) still record.
    static FreeSiteRingT *ring = new FreeSiteRingT();
    return *ring;
  }

  // Per-thread cache overflow threshold (slots per bucket): past this the
  // Free path returns the surplus to the shared freelist (see Free).
  static constexpr uint32_t kCacheHighWater = 256;
  // Slots kept in the thread cache after an overflow return.
  static constexpr uint32_t kCacheKeep = 128;
  // Shared-freelist refill batch: slots a cache-empty Refill takes for its
  // own thread. Small enough that concurrent allocators still find shared
  // supply between GC rounds; large enough to keep the refill mutex off the
  // hot path.
  static constexpr uint32_t kRefillBatch = 64;

  // Bucket 3 covers the largest GC header (Object); buckets 4+ cover the
  // small/medium internal buffers of GC objects (flat hash map bucket arrays,
  // flatAttrs/elements vectors, including list-concat capacity doubling) so
  // they are pooled and reused instead of churning the global allocator.
  // Larger sizes fall back to malloc/free.
  std::array<Bucket, 12> buckets_;
  // Guards bucket freelists/pages during page carving. Alloc/Free hot paths
  // never take it (they run on the per-thread cache).
  std::vector<std::pair<void *, size_t>> deferredFrees_;
  // Total retired-but-not-yet-drained bytes, maintained under pageMutex_ by
  // DeferFree/DrainDeferredFrees and read (relaxed) by the GC request path:
  // the deferred list only drains at a collection quorum, so it is bounded
  // by the collect RATE, not the object threshold - an allocation-heavy
  // window coalesced by the GC request interval ratchets RSS linearly with
  // the allocation rate. The request path reads this to bypass the
  // coalescing while retirement volume is high.
  std::atomic<size_t> deferredBytes_{0};
  std::mutex pageMutex_;
  // AL_SLAB_TRAP=1: (bucketIdx, page) pairs currently protected read-only;
  // released back at the next GC round. pageMutex_-guarded.
  std::vector<std::pair<int, SlabPage *>> protectedPages_;
  // AL_SLAB_TRAP=1: quarantined free sites (bucketIdx, ptr) awaiting page
  // protection; pageMutex_-guarded. The protect-time presence verification
  // walks this list, so every slot of a protected page is provably free.
  // Capped: past the cap recording stops and verification (soundly) refuses
  // to protect, trading trap coverage for bounded memory.
  static constexpr size_t kQuarantineCap = 262144;
  std::vector<std::pair<int, void *>> quarantine_;

  // Per-thread freelist cache: the alloc/free hot path touches
  // only this thread-local array, so it needs no synchronization. The page
  // mutex is taken solely to carve a fresh slab page when the cache runs dry.
  // Slab pages are never unmapped, so cached pointers stay valid for the
  // process lifetime even after thread exit.
  static FreeNode **ThreadCache() {
    static thread_local std::array<FreeNode *, 12> cache{};
    return cache.data();
  }

  // Per-thread cached-slot count per bucket; kept in lockstep with the
  // FreeNode chains in ThreadCache() by Alloc/Free/SpliceToCache.
  static uint32_t *CacheLen() {
    static thread_local std::array<uint32_t, 12> lens{};
    return lens.data();
  }

  // Fast pop-time linkage check: 8-aligned (every slot is) and inside the
  // bucket's page-address span. Relaxed bound reads - the slow path makes
  // the final call, so staleness here cannot cause a false bust.
  bool CacheLinkSane(int idx, void *p);

  // Address-plausibility probe for GC object receivers: 8-aligned and inside
  // some bucket's carved page span. GC objects are always slab-resident (the
  // malloc fallback only serves >8KB buffers), and the heap only grows - the
  // relaxed bounds can widen but never shrink - so a receiver outside every
  // span is a stale or corrupted pointer value. Dispatch-site guards use
  // this to convert a blind wild deref into a controlled capture of the
  // corrupted slot value (the writer's fingerprint) instead of a random
  // SEGV in unmapped memory.
  bool AddrPlausible(const void *p) const;

  // Authoritative revalidation under pageMutex_; busts with a controlled
  // forensic dump (the poisoned node's memory is mapped and readable) when
  // the linkage is truly corrupt. Declared here, defined in memdbg.cc.
  void SlowCheckOrBust(int idx, FreeNode *node, FreeNode *next);
  // Free-site variant: revalidates a failed fast check against the
  // authoritative page lists and busts [SLABWILD] on a truly wild argument
  // (misaligned or foreign) - the caller's backtrace is the freeing code.
  void SlowCheckOrBustWild(int idx, void *ptr, size_t size);
  void BustPopLinkage(int idx, FreeNode *node, FreeNode *next);
  // Dead-object unref bust (forensic builds): the refcount path reached
  // memory the slab already freed. Defined in memdbg.cc.
  void BustDeadUnref(void *obj, uint64_t loadedCount);
  // Dead-object REF bust: a Slot copy/retain reached freed memory - the
  // fetch_add would corrupt the freelist linkage. Same attribution chain as
  // the unref bust. Defined in memdbg.cc.
  void BustDeadRef(void *obj, uint64_t loadedCount);

  // AL_SLAB_VERIFY diagnostic: confirm ptr was carved from this bucket's slab
  // pages before it enters the thread cache. A foreign or wrong-bucket pointer
  // here is a latent allocator-contract bug - the plain Free path never
  // traverses the cache chain, so the pollution stays invisible until a chain
  // walk (ReturnSurplus) faults on it. Deliberate null deref on failure so
  // the crash handler dumps the culprit caller's stack.
  void VerifyPtr(int idx, void *ptr, size_t size);

  // AL_SLAB_POISON canary (default on, AL_SLAB_POISON=0 opts out): every slot
  // entering the shared freelist is painted across bytes [8..64) - offset 0
  // stays the FreeNode linkage - and every chain leaving the shared freelist
  // is checked slot by slot. Since the bounded refill the shared freelist
  // parks thousands of slots for long stretches, so a stale write into a
  // freed slot (a prematurely freed object still referenced somewhere) lands
  // there far more often than it used to, and only much later faults as a
  // wild deref inside Refill. The canary turns that delayed fault into a
  // deterministic bust at allocation time, printing the surviving bytes: a
  // NaN-boxed Slot tag, a CodeType enum or a raw pointer each identify the
  // writer's shape. Cold path only: paint on the two shared-entry transitions
  // (surplus return, page carve), one compare per qword on refill.
  static constexpr uint64_t kCanaryQword = 0x5AFEC0DEBAADF00DULL;
  // The smallest bucket slot is 64 B, so the canary window always fits.
  static constexpr size_t kCanaryOffset = 8;
  static constexpr size_t kCanaryBytes = 56;
  // Retired-buffer stamp for the deferred-free double-retire detector: a
  // buffer carrying this qword in its (destroyed) payload is already on the
  // deferred list, so a second DeferFree of the same pointer is a container
  // whose destructor ran twice. Written at retire, cleared at drain - a
  // slot reused from the freelist never starts life looking retired.
  static constexpr uint64_t kDeferredRetireMagic = 0xDE4EFEEED1EDC0DEULL;

  static bool PoisonOn();

  static void PaintCanary(void *slot);

  // Seal a surplus slot into the shared freelist: repaint the shared canary
  // window [8..64). The slot arrives carrying the Free-path ASan poison over
  // [8..slotSize), so lift it across the paint window first and restore it
  // afterwards - a parked shared-freelist slot keeps the stale-write poison,
  // matching the shadow state Free leaves on thread-cache slots and the
  // window Refill lifts again before its canary read.
  void SealSharedSlot(int idx, FreeNode *node);

  static void CheckCanaryOne(int idx, void *slot);

  // Walk a shared-freelist chain validating the canary windows. Shared-parked
  // slots carry the stale-write poison over [8..slotSize) (Free and
  // SealSharedSlot establish it), so lift the window for the read and restore
  // it afterwards - the walk must not leave the shadow state changed.
  void CheckCanaryChain(int idx, FreeNode *chain);

  // Free's overflow path: keep kCacheKeep slots in the thread cache, return
  // the rest to the bucket's shared freelist so allocating threads reuse
  // them instead of carving new pages. The shared freelist splice takes the
  // page mutex.
  void ReturnSurplus(int idx, FreeNode **cache, uint32_t *lens) {
    memdbg::RecordSlabOp(memdbg::SlabOp::SurplusReturn, (uint64_t)idx, reinterpret_cast<uint64_t>(cache[idx]), 0);
    FreeNode *head = cache[idx];
    FreeNode *cut = head;
    for (uint32_t i = 0; i < kCacheKeep - 1 && cut->next != nullptr; ++i) {
      cut = cut->next;
    }
    FreeNode *surplus = cut->next;
    if (surplus == nullptr) {
      return;
    }
    cut->next = nullptr;
    FreeNode *tail = surplus;
    SealSharedSlot(idx, tail);
    while (tail->next != nullptr) {
      tail = tail->next;
      SealSharedSlot(idx, tail);
    }
    {
      std::lock_guard<std::mutex> lock(pageMutex_);
      Bucket &b = buckets_[idx];
      tail->next = b.freelist;
      b.freelist = surplus;
    }
    lens[idx] = kCacheKeep;
  }

  // Hand out one slot with the cache empty: pop the shared freelist (bounded
  // batch - see kRefillBatch) or carve a new page, spilling the remaining
  // slots into the caller's thread cache.
  void *Refill(int idx, FreeNode **cache) {
    Bucket &b = buckets_[idx];
    std::lock_guard<std::mutex> lock(pageMutex_);
    if (b.freelist != nullptr) {
      // Trace before the chain reads: the Refill walk is exactly where the
      // FA-class wild next pointer faults (the refill wild-AV crash morphology).
      memdbg::RecordSlabOp(memdbg::SlabOp::RefillShared, (uint64_t)idx, reinterpret_cast<uint64_t>(b.freelist), 0);
      void *mem = b.freelist;
      AsanUnpoisonRange(reinterpret_cast<char *>(mem) + 8, b.slotSize - 8);  // canary read below
      CheckCanaryOne(idx, mem);
      FreeNode *chain = b.freelist->next;
      if (TrapOn()) {
        // Diagnostic mode: free nodes stay on the shared freelist (guarded
        // here, scrubbable at page-protect time) - no thread-cache splicing,
        // so a protected page can never be reached through a thread cache and
        // handed out of read-only memory (the FA boot SIGBUS).
        b.freelist = chain;
        auto *page = reinterpret_cast<SlabPage *>(reinterpret_cast<uintptr_t>(mem) & ~(uintptr_t)(kSlabPageSize - 1));
        page->liveCount++;
        page->freelistCount--;
        return mem;
      }
      // Splice at most kRefillBatch - 1 more slots into the caller's cache
      // and leave the rest on the shared freelist. Splicing the whole
      // freelist here starves every other allocating thread: the barrier
      // sweep frees on one executor while the M:N workers allocate
      // concurrently, so the first worker to drain its private cache would
      // take the entire shared supply each GC round and its peers - finding
      // the shared freelist empty - would carve fresh slab pages forever
      // (a per-sweep page ratchet while live object counts stay flat).
      FreeNode *cut = chain;
      if (cut != nullptr) {
        for (uint32_t i = 1; i < kRefillBatch && cut->next != nullptr; ++i) {
          cut = cut->next;
        }
        b.freelist = cut->next;
        cut->next = nullptr;
      } else {
        b.freelist = nullptr;
      }
      SpliceToCache(idx, cache, chain);
      return mem;
    }
    void *mem = CarveNewSlot(idx, b);
    memdbg::RecordSlabOp(memdbg::SlabOp::RefillCarve, (uint64_t)idx, reinterpret_cast<uint64_t>(mem), 0);
    if (memdbg::SlabThreadTraceOn()) {
      static thread_local uint64_t cvSeq = 0;
      if (++cvSeq % 500 == 1) {
        std::fprintf(stderr, "[SLABTHR] carve b=%d tid=%llu\n", idx, SlabDiagTid());
      }
    }
    // Slot 0 is returned DIRECTLY (the rest of the page goes to the cache
    // where each pop unpoisons on handout) - it must not carry any poison.
    AsanUnpoisonRange(reinterpret_cast<char *>(mem) + 8, b.slotSize - 8);
    if (!TrapOn()) {
      SpliceToCache(idx, cache, b.freelist);
      b.freelist = nullptr;
    } else {
      auto *page = reinterpret_cast<SlabPage *>(reinterpret_cast<uintptr_t>(mem) & ~(uintptr_t)(kSlabPageSize - 1));
      page->liveCount++;
    }
    return mem;
  }

  void SpliceToCache(int idx, FreeNode **cache, FreeNode *chain) {
    if (chain == nullptr) {
      return;
    }
    CheckCanaryChain(idx, chain);
    FreeNode *tail = chain;
    uint32_t n = 1;
    while (tail->next != nullptr) {
      tail = tail->next;
      ++n;
    }
    tail->next = cache[idx];
    cache[idx] = chain;
    CacheLen()[idx] += n;
  }

  static int BucketIndex(size_t size) {
    if (size <= 64) {
      return 0;
    }
    if (size <= 96) {
      return 1;
    }
    if (size <= 128) {
      return 2;
    }
    if (size <= 176) {
      return 3;
    }
    if (size <= 256) {
      return 4;
    }
    if (size <= 384) {
      return 5;
    }
    if (size <= 512) {
      return 6;
    }
    if (size <= 768) {
      return 7;
    }
    if (size <= 1024) {
      return 8;
    }
    if (size <= 2048) {
      return 9;
    }
    if (size <= 4096) {
      return 10;
    }
    if (size <= 8192) {
      return 11;
    }
    return -1;  // fallback to malloc
  }

  static void *AllocPage() {
#if !defined(_WIN32)
    // All POSIX (Linux + macOS + ASan builds): mmap directly, OUTSIDE the
    // ASan allocator. Under ASan, malloc'd 64KB pages land in the secondary
    // allocator adjacent to other large allocations; freeing any neighbor
    // then munmaps the coalesced run including the still-live slab pages
    // (EINVAL -> the runtime's UnmapOrDie CHECK -> SIGTRAP at exit). mmap'd
    // pages never interact with the allocator, are never freed, and the
    // manual poison interface works on them (shadow is address-based).
    //
    // 64KB-ALIGNED: mmap only guarantees the OS page granularity (16KB on
    // macOS arm64, 4KB on Linux), but the trap mode derives the owning page
    // from a slot address via ptr & ~(kSlabPageSize-1) (TrapNoteFree,
    // SlabProtect spans) - a misaligned page would make that mask point into
    // the PREVIOUS page's slot area: the liveCount decrement lands on
    // another page's freed slots (poisoned shadow under ASan -> abort;
    // silent slot corruption in release) and the mprotect span covers
    // foreign memory. Pages are never unmapped, so the 2x reservation costs
    // virtual address space only - the untouched tail never becomes resident.
    void *raw = ::mmap(nullptr, kSlabPageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) {
      throw std::bad_alloc();
    }
    auto *aligned = reinterpret_cast<void *>((reinterpret_cast<uintptr_t>(raw) + kSlabPageSize - 1) &
                                             ~(uintptr_t)(kSlabPageSize - 1));
    // The `::`-prefixed mmap bypasses ASan's interceptor, so nothing clears
    // the poison shadow for the new mapping. The shadow is keyed by ADDRESS:
    // when the mapping lands on a virtual range whose previous occupant left
    // manual poison behind (ASan heap freelist fd/f7 residue), the fresh page
    // INHERITS the stale poisoned shadow and the first slots handed out from
    // it abort with use-after-poison on ordinary construction writes. Lift
    // any stale shadow for the whole span; the slot lifecycle re-poisons
    // [8..size) on seal/free as designed.
    AsanUnpoisonRange(reinterpret_cast<char *>(aligned), kSlabPageSize);
    return aligned;
#else
    // Trap mode is POSIX-only today, but the page-from-slot mask above is
    // platform-neutral bookkeeping - keep every platform's pages 64KB-aligned
    // so the invariant holds wherever the trap lands next. Pages are never
    // freed, so the over-reservation is permanent by design.
    auto *raw = std::malloc(kSlabPageSize * 2);
    if (raw == nullptr) {
      throw std::bad_alloc();
    }
    return reinterpret_cast<void *>((reinterpret_cast<uintptr_t>(raw) + kSlabPageSize - 1) &
                                    ~(uintptr_t)(kSlabPageSize - 1));
#endif
  }

  void InitBucket(Bucket &b, size_t slotSize) {
    b.slotSize = slotSize;
    b.slotsPerPage = (kSlabPageSize - sizeof(SlabPage)) / slotSize;
    if (b.slotsPerPage == 0) {
      b.slotsPerPage = 1;
    }
  }

  void *CarveNewSlot(int idx, Bucket &b) {
    if (b.slotSize == 0) {
      size_t sizes[] = {64, 96, 128, 176, 256, 384, 512, 768, 1024, 2048, 4096, 8192};
      for (size_t i = 0; i < buckets_.size(); ++i) {
        if (&b == &buckets_[i]) {
          InitBucket(b, sizes[i]);
          break;
        }
      }
    }
    auto *raw = AllocPage();
    auto *page = reinterpret_cast<SlabPage *>(raw);
    page->next = b.pages;
    b.pages = page;
    b.pageCount.fetch_add(1, std::memory_order_relaxed);
    {
      const uintptr_t lo = reinterpret_cast<uintptr_t>(page);
      const uintptr_t hi = lo + kSlabPageSize;
      uintptr_t curMin = b.pageMin.load(std::memory_order_relaxed);
      while (lo < curMin && !b.pageMin.compare_exchange_weak(curMin, lo, std::memory_order_relaxed)) {
      }
      uintptr_t curMax = b.pageMax.load(std::memory_order_relaxed);
      while (hi > curMax && !b.pageMax.compare_exchange_weak(curMax, hi, std::memory_order_relaxed)) {
      }
    }
    char *base = page->Slots();
    for (size_t i = 1; i < b.slotsPerPage; ++i) {
      auto *node = reinterpret_cast<FreeNode *>(base + i * b.slotSize);
      SealSharedSlot(idx, node);
      node->next = b.freelist;
      b.freelist = node;
    }
    if (TrapOn()) {
      page->freelistCount = static_cast<uint32_t>(b.slotsPerPage - 1);
    }
    return base;
  }
};

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_SLAB_H__
