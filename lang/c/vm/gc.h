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

#ifndef __GC_GC_H__
#define __GC_GC_H__

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if !defined(_WIN32)
#include <sys/mman.h>
#endif
#include "common/utf8.h"
#ifdef __linux__
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace lang {
namespace vm {

class GcCollector;
struct CallableExt;
class VM;  // Forward declaration (defined in vm.h)

// Coroutine-lifecycle trace (GC root debugging): env-gated stderr lines
// ("[COROTRACE] ...") for coroutine create / sweep-free / destroy / unblock,
// so a GC root coverage hole (a waiting coroutine swept while a native I/O
// wait still holds its raw pointer) can be identified from a log. Zero cost
// when AL_CO_TRACE is unset.
inline bool CoroTraceEnabled() {
  static const bool on = std::getenv("AL_CO_TRACE") != nullptr;
  return on;
}

// ========== Forward declarations of types that embed GcHeader ==========

struct Slot;  // Forward declaration (defined in vm.h)
struct Object;
struct List;
struct Dict;
struct Set;
struct GcString;
struct GcBytes;

// ========== GcType enum (generated from gc_type.list) ==========

#define GCTYPE(t) GcType_##t,
enum GcType {
#include "vm/gc_type.list"
  GcType_Count
};
#undef GCTYPE

// ========== GcHeader embedded as first field in all GC-managed types ==========

struct GcHeader {
  // Atomic so refcounts stay correct once coroutine execution moves across
  // scheduler threads (shared-heap parallel runtime). The interned flag
  // (kInternedFlag) lives in bit 30 and participates in the same word:
  // interned strings therefore never reach a raw count of 0 and are exempt
  // from the free path (see GcUnref).
  std::atomic<int> refcount;
  GcType type;
  bool marked;
  GcHeader *prev;
  GcHeader *next;
};

static constexpr int kInternedFlag = 0x40000000;

inline bool IsInterned(const GcHeader *h) {
  return h != nullptr && (h->refcount.load(std::memory_order_relaxed) & kInternedFlag) != 0;
}

inline void SetInterned(GcHeader *h) {
  if (h != nullptr) {
    h->refcount.fetch_or(kInternedFlag, std::memory_order_relaxed);
  }
}

// ========== GcRef / GcUnref ==========

inline void GcRef(GcHeader *h) {
  if (h != nullptr) {
    h->refcount.fetch_add(1, std::memory_order_relaxed);
  }
}

inline void GcUnref(GcHeader *h);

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
      RecordOp(SlabOp::MallocFallback, 0, 0, size);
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
      RecordOp(SlabOp::CachePop, (uint64_t)idx, reinterpret_cast<uint64_t>(node), size);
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
      // Unpoison at handout (the poisoned window [8..size) becomes the
      // object's writable memory again) BEFORE the stale-write check reads it.
      AsanUnpoisonRange(reinterpret_cast<char *>(node) + 8, buckets_[idx].slotSize - 8);
      // Stale-write detector (see Free): a cache-resident slot whose
      // free-site canary was rewritten between free and pop took a stale
      // write while freed. The surviving qword is the writer's fingerprint.
      if (size >= 16) {
        const uint64_t w = ((const uint64_t *)node)[1];
        if (w != kCanaryQword) {
          BustNote(7, (uint64_t)idx, reinterpret_cast<uint64_t>(node));
          std::fprintf(stderr, "[SLABSTALE] stale write into freed slot: ptr=%p bucket=%d size=%zu got=0x%016llx\n",
                       reinterpret_cast<void *>(node), idx, size, (unsigned long long)w);
          std::fflush(stderr);
          *(volatile int *)0 = 0;
        }
      }
      return node;
    }
    return Refill(idx, cache);
  }

  void Free(void *ptr, size_t size) {
    int idx = BucketIndex(size);
    if (idx < 0) {
      RecordOp(SlabOp::MallocFallback, 0, reinterpret_cast<uint64_t>(ptr), size);
      mallocFreeBytes_.fetch_add(size, std::memory_order_relaxed);
      mallocFrees_.fetch_add(1, std::memory_order_relaxed);
      std::free(ptr);
      return;
    }
    FreeNode **cache = ThreadCache();
    uint32_t *lens = CacheLen();
    auto *node = static_cast<FreeNode *>(ptr);
    RecordOp(SlabOp::FreePush, (uint64_t)idx, reinterpret_cast<uint64_t>(ptr), size);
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
    if (AsanProbeRange(static_cast<char *>(ptr) + 8, sizeof(uint64_t)) ||
        (((const uint64_t *)ptr)[1] == kCanaryQword && size >= 16)) {
      BustNote(6, (uint64_t)idx, reinterpret_cast<uint64_t>(ptr));
      std::fprintf(stderr, "[SLABDBL] double free: ptr=%p bucket=%d size=%zu\n", ptr, idx, size);
      std::fflush(stderr);
      *(volatile int *)0 = 0;
    }
    ((uint64_t *)ptr)[1] = kCanaryQword;  // free-site canary for both detectors
    // Trap mode implies verification: a foreign or wrong-bucket Free would
    // poison the quarantine accounting (and the protect-time presence
    // verification) with an address that belongs to another bucket - bust it
    // at the free site instead, in the writer's own context.
    static const bool verifyHere = verifyOn || TrapOn();
    if (verifyHere) {
      VerifyPtr(idx, ptr, size);
    }
    // ASan poison [8..size): the linkage qword [0..8) stays writable for the
    // freelist chain; everything else faults on the first stale write. The
    // trap-mode quarantine composes (poison is metadata - the trapped slot's
    // bytes stay untouched for the mprotect forensics).
    AsanPoisonRange(static_cast<char *>(ptr) + 8, buckets_[idx].slotSize - 8);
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
  uint64_t VerifySharedFreelists() {
    // Default-on guard: the walk runs unless explicitly disabled. Unset or 2+
    // walk the shared freelists every Collect; 1 = Free-site verification
    // only; 0 = everything off. The FA-class crash dereferences a corrupted
    // freelist next pointer - bytes the canary window [8..64) cannot cover -
    // so the walk is what puts that exact fault site under a default guard.
    static const char *level = std::getenv("AL_SLAB_VERIFY");
    if (level != nullptr && (level[0] == '0' || level[0] == '1')) {
      return 0;
    }
    static constexpr size_t kSizes[] = {64, 96, 128, 176, 256, 384, 512, 768, 1024, 2048, 4096, 8192};
    // Membership check via sorted page ranges + binary search: a per-node
    // linear page-list scan is O(nodes * pages), which turns into seconds per
    // GC round on large long-running heaps. Sorting the (few) page bounds per
    // bucket once keeps the whole walk O(pages log pages + nodes log pages).
    std::vector<std::pair<char *, char *>> ranges;
    uint64_t totalNodes = 0;
    for (size_t i = 0; i < buckets_.size(); ++i) {
      Bucket &b = buckets_[i];
      size_t capacity = b.pageCount.load(std::memory_order_relaxed) * b.slotsPerPage + 1;
      ranges.clear();
      for (SlabPage *p = b.pages; p != nullptr; p = p->next) {
        char *lo = reinterpret_cast<char *>(p);
        ranges.emplace_back(lo, lo + kSlabPageSize);
      }
      std::sort(ranges.begin(), ranges.end());
      size_t n = 0;
      for (FreeNode *node = b.freelist; node != nullptr; node = node->next) {
        auto *np = reinterpret_cast<char *>(node);
        auto it = std::upper_bound(ranges.begin(), ranges.end(), np,
                                   [](char *v, const std::pair<char *, char *> &r) { return v < r.first; });
        bool inBucket = it != ranges.begin() && np < (it - 1)->second;
        if (!inBucket || n >= capacity) {
          BustNote(2, i, reinterpret_cast<uint64_t>(node));
          std::fprintf(stderr,
                       "[SLABCHAIN] corrupt shared freelist: bucket=%zu size=%zu node=%p inBucket=%d "
                       "walked=%zu capacity=%zu\n",
                       i, kSizes[i], reinterpret_cast<void *>(node), inBucket ? 1 : 0, n, capacity);
          std::fflush(stderr);
          *(volatile int *)0 = 0;
        }
        ++n;
      }
      totalNodes += n;
    }
    return totalNodes;
  }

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

  // Records a slab-integrity bust (canary / chain / cache / foreign-free)
  // into the crash-time history ring (defined in gc.cc) before the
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
    // AL_SLAB_TRAP=1 trap bookkeeping: freed-slot count for the quarantine
    // window (a page whose every slot is trapped is mprotect(PROT_READ)'d, so
    // a stale write into any of its slots faults in the WRITER's context).
    // Always present so the page layout is identical in every build; written
    // only when the trap is on.
    std::atomic<uint32_t> freedCount{0};
    // Slots carved immediately after this header.
    char *Slots() { return reinterpret_cast<char *>(this) + sizeof(SlabPage); }
  };

  static bool TrapOn() {
    static const bool on = [] {
      const char *v = std::getenv("AL_SLAB_TRAP");
      return v != nullptr && v[0] == '1';
    }();
    return on;
  }

  static int SlabProtect(void *page, bool protect) {
#if defined(_WIN32)
    (void)page;
    (void)protect;
    return -1;  // trap mode is POSIX-only for now
#else
    return ::mprotect(page, kSlabPageSize, protect ? PROT_READ : (PROT_READ | PROT_WRITE));
#endif
  }

  // Quarantine bookkeeping for one freed slot; protects the page when its
  // last live slot is freed. Runs on the Free path (lock-free counter; the
  // protection step takes pageMutex_).
  //
  // Protection is gated on a PRESENCE VERIFICATION, not the freed counter
  // alone: a premature-free writer (double/foreign Free) inflates freedCount
  // past slotsPerPage while slots of the page are still live or parked in a
  // thread cache - protecting such a page turns the trap into a false
  // positive (innocent writers fault on read-only memory) and hands popped
  // cache nodes out of a read-only page (the FA boot SIGBUS). The verify step
  // demands every slot of the page to be accounted in the shared freelist or
  // the quarantine; anything less skips protection and logs the mismatch as
  // writer evidence.
  void TrapNoteFree(int idx, void *ptr) {
    auto *page = reinterpret_cast<SlabPage *>(reinterpret_cast<uintptr_t>(ptr) & ~(uintptr_t)(kSlabPageSize - 1));
    const uint32_t freed = page->freedCount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (freed < buckets_[idx].slotsPerPage) {
      std::lock_guard<std::mutex> lock(pageMutex_);
      if (quarantine_.size() < kQuarantineCap) {
        quarantine_.emplace_back(idx, ptr);
      }
      return;
    }
    std::lock_guard<std::mutex> lock(pageMutex_);
    if (quarantine_.size() < kQuarantineCap) {
      quarantine_.emplace_back(idx, ptr);
    }
    if (page->freedCount.load(std::memory_order_relaxed) < buckets_[idx].slotsPerPage ||
        std::find(protectedPages_.begin(), protectedPages_.end(), std::make_pair(idx, page)) != protectedPages_.end()) {
      return;
    }
    TrapVerifyAndProtect(idx, page);
  }

  // Protection gate: every slot of `page` must be reachable from the bucket's
  // shared freelist or the quarantine list before the page is mprotected.
  // The shared freelist is scrubbed of the page's nodes (they would otherwise
  // be spliced into thread caches and handed out of read-only memory later).
  void TrapVerifyAndProtect(int idx, SlabPage *page) {
    Bucket &b = buckets_[idx];
    char *base = page->Slots();
    const size_t n = b.slotsPerPage;
    std::vector<bool> present(n, false);
    size_t accounted = 0;
    auto markPresent = [&](void *slot) {
      const uintptr_t a = reinterpret_cast<uintptr_t>(slot);
      const uintptr_t lo = reinterpret_cast<uintptr_t>(base);
      if (a < lo || a >= lo + kSlabPageSize) {
        return;
      }
      const size_t slotIdx = (a - lo) / b.slotSize;
      if (slotIdx < n && !present[slotIdx]) {
        present[slotIdx] = true;
        accounted++;
      }
    };
    for (FreeNode *node = b.freelist; node != nullptr; node = node->next) {
      markPresent(node);
    }
    for (const auto &q : quarantine_) {
      if (q.first == idx) {
        markPresent(q.second);
      }
    }
    if (accounted != n) {
      // Soundness refusal, not a false protection: slots of this page are
      // live or re-allocated within the quarantine window (freedCount is
      // cumulative across realloc cycles), or a premature/foreign free
      // inflated it. Protecting anyway would fault innocent writers on
      // read-only memory. Rate-limit the line for the diagnostic stream.
      static std::atomic<uint32_t> mismatchLogs{0};
      if (mismatchLogs.fetch_add(1, std::memory_order_relaxed) < 16) {
        std::fprintf(stderr,
                     "[SLABTRAP] page not fully accounted, protection skipped (live/re-allocated slots or "
                     "premature free): bucket=%d page=%p accounted=%zu/%zu\n",
                     idx, reinterpret_cast<void *>(page), accounted, n);
        std::fflush(stderr);
      }
      return;
    }
    // Scrub the page's nodes out of the shared freelist so no later refill
    // splices read-only memory into a thread cache.
    FreeNode *keptHead = nullptr;
    FreeNode *keptTail = nullptr;
    for (FreeNode *node = b.freelist; node != nullptr;) {
      FreeNode *next = node->next;
      const uintptr_t a = reinterpret_cast<uintptr_t>(node);
      const uintptr_t lo = reinterpret_cast<uintptr_t>(base);
      const bool onPage = a >= lo && a < lo + kSlabPageSize;
      if (!onPage) {
        if (keptTail == nullptr) {
          keptHead = node;
        } else {
          keptTail->next = node;
        }
        keptTail = node;
      }
      node = next;
    }
    if (keptTail != nullptr) {
      keptTail->next = nullptr;
    }
    b.freelist = keptHead;
    if (SlabProtect(page, true) != 0) {
      return;  // mprotect unavailable/failed: the slot simply stays quarantined
    }
    protectedPages_.emplace_back(idx, page);
  }

  // Return the trapped pages to circulation (called from Collect). One round
  // of quarantine bounds the trapped memory to that round's free volume.
  void ReleaseTrappedPages() {
    if (!TrapOn() || protectedPages_.empty()) {
      return;
    }
    std::lock_guard<std::mutex> lock(pageMutex_);
    for (auto &entry : protectedPages_) {
      const int idx = entry.first;
      SlabPage *page = entry.second;
      SlabProtect(page, false);
      page->freedCount.store(0, std::memory_order_relaxed);
      Bucket &b = buckets_[idx];
      char *base = page->Slots();
      // The trapped slots carry the Free-path ASan poison; the release
      // re-lists them wholesale, so clear the poison for the whole slot
      // area before SealSharedSlot repaints the canary and restores the
      // freed-slot poison state.
      AsanUnpoisonRange(base, b.slotsPerPage * b.slotSize);
      for (size_t i = 0; i < b.slotsPerPage; ++i) {
        auto *node = reinterpret_cast<FreeNode *>(base + i * b.slotSize);
        SealSharedSlot(idx, node);
        node->next = b.freelist;
        b.freelist = node;
      }
    }
    // The released pages' slots are re-listed wholesale above; drop their
    // quarantine records so the vectors stay bounded and later frees of the
    // same addresses re-record cleanly.
    if (!quarantine_.empty()) {
      quarantine_.erase(std::remove_if(quarantine_.begin(), quarantine_.end(),
                                       [this](const std::pair<int, void *> &q) {
                                         for (const auto &pp : protectedPages_) {
                                           if (pp.first != q.first) {
                                             continue;
                                           }
                                           const uintptr_t lo = reinterpret_cast<uintptr_t>(pp.second);
                                           const uintptr_t a = reinterpret_cast<uintptr_t>(q.second);
                                           if (a >= lo && a < lo + kSlabPageSize) {
                                             return true;
                                           }
                                         }
                                         return false;
                                       }),
                        quarantine_.end());
    }
    protectedPages_.clear();
  }

  // Diagnostic for the AL_GC_STATS leak probe: one "[GCPAGES]" stderr line
  // with per-bucket slab page counts - shows which size class hoards slots.
  void DumpBucketPages();

  // Public forwarder for dispatch-site receiver guards - see the private
  // AddrPlausible below for the span argument.
  bool AddrPlausiblePublic(const void *p) const { return AddrPlausible(p); }

 private:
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

  // Crash forensics: the calling thread's recent slab operations (stale by
  // design, same contract as the event loop's gDispatchingTimer*). Read by
  // the SEGV handler ON the faulting thread, so plain TLS reads are
  // coherent. Recorded BEFORE the freelist linkage is touched so the trace
  // always names the operation that dereferenced a wild node. Fixed 16-entry
  // ring: the same store volume as a single-slot trace, but the crash dump
  // can replay the last 16 ops (the alloc/free sequence that preceded a
  // bust).
  enum class SlabOp : uint64_t {
    None = 0,
    CachePop = 1,
    RefillShared = 2,
    RefillCarve = 3,
    FreePush = 4,
    SurplusReturn = 5,
    MallocFallback = 6,
  };
  struct SlabOpTrace {
    SlabOp op{SlabOp::None};
    uint64_t bucket{0};
    uint64_t node{0};
    uint64_t reqSize{0};
  };
  static constexpr size_t kOpRingSize = 16;
  static SlabOpTrace *OpRing() {
    static thread_local SlabOpTrace ring[kOpRingSize];
    return ring;
  }
  static uint32_t &OpRingSeq() {
    static thread_local uint32_t seq{0};
    return seq;
  }
  static void RecordOp(SlabOp op, uint64_t bucket, uint64_t node, uint64_t reqSize) {
    SlabOpTrace &t = OpRing()[OpRingSeq()++ % kOpRingSize];
    t.op = op;
    t.bucket = bucket;
    t.node = node;
    t.reqSize = reqSize;
  }

  // Fast pop-time linkage check: 8-aligned (every slot is) and inside the
  // bucket's page-address span. Relaxed bound reads - the slow path makes
  // the final call, so staleness here cannot cause a false bust.
  bool CacheLinkSane(int idx, void *p) {
    if (p == nullptr) {
      return true;
    }
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    if ((a & 7) != 0) {
      return false;
    }
    Bucket &b = buckets_[idx];
    return a >= b.pageMin.load(std::memory_order_relaxed) && a <= b.pageMax.load(std::memory_order_relaxed);
  }

  // Address-plausibility probe for GC object receivers: 8-aligned and inside
  // some bucket's carved page span. GC objects are always slab-resident (the
  // malloc fallback only serves >8KB buffers), and the heap only grows - the
  // relaxed bounds can widen but never shrink - so a receiver outside every
  // span is a stale or corrupted pointer value. Dispatch-site guards use
  // this to convert a blind wild deref into a controlled capture of the
  // corrupted slot value (the writer's fingerprint) instead of a random
  // SEGV in unmapped memory.
  bool AddrPlausible(const void *p) const {
    if (p == nullptr) {
      return true;
    }
    const uintptr_t a = reinterpret_cast<const uintptr_t>(p);
    if ((a & 7) != 0) {
      return false;
    }
    for (const auto &b : buckets_) {
      if (a >= b.pageMin.load(std::memory_order_relaxed) && a <= b.pageMax.load(std::memory_order_relaxed)) {
        return true;
      }
    }
    return false;
  }

  // Authoritative revalidation under pageMutex_; busts with a controlled
  // forensic dump (the poisoned node's memory is mapped and readable) when
  // the linkage is truly corrupt. Declared here, defined in gc.cc.
  void SlowCheckOrBust(int idx, FreeNode *node, FreeNode *next);
  // Free-site variant: revalidates a failed fast check against the
  // authoritative page lists and busts [SLABWILD] on a truly wild argument
  // (misaligned or foreign) - the caller's backtrace is the freeing code.
  void SlowCheckOrBustWild(int idx, void *ptr, size_t size);
  void BustPopLinkage(int idx, FreeNode *node, FreeNode *next);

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
  // without shadow-faulting on a raw read.
  static bool AsanProbeRange(void *ptr, size_t bytes);

  // AL_SLAB_VERIFY diagnostic: confirm ptr was carved from this bucket's slab
  // pages before it enters the thread cache. A foreign or wrong-bucket pointer
  // here is a latent allocator-contract bug - the plain Free path never
  // traverses the cache chain, so the pollution stays invisible until a chain
  // walk (ReturnSurplus) faults on it. Deliberate null deref on failure so
  // the crash handler dumps the culprit caller's stack.
  void VerifyPtr(int idx, void *ptr, size_t size) {
    int foundIn = -1;
    for (size_t b = 0; b < buckets_.size() && foundIn < 0; ++b) {
      for (SlabPage *p = buckets_[b].pages; p != nullptr; p = p->next) {
        char *lo = reinterpret_cast<char *>(p);
        if (reinterpret_cast<char *>(ptr) >= lo && reinterpret_cast<char *>(ptr) < lo + kSlabPageSize) {
          foundIn = static_cast<int>(b);
          break;
        }
      }
    }
    if (foundIn == idx) {
      return;
    }
    BustNote(4, (uint64_t)idx, reinterpret_cast<uint64_t>(ptr));
    std::fprintf(stderr, "[SLABBAD] foreign free: ptr=%p size=%zu bucket=%d foundIn=%d\n", ptr, size, idx, foundIn);
    std::fflush(stderr);
    *(volatile int *)0 = 0;
  }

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

  static bool PoisonOn() {
    static const char *flag = std::getenv("AL_SLAB_POISON");
    return flag == nullptr || flag[0] != '0';
  }

  static void PaintCanary(void *slot) {
    if (!PoisonOn()) {
      return;
    }
    auto *q = reinterpret_cast<uint64_t *>(reinterpret_cast<char *>(slot) + kCanaryOffset);
    for (size_t i = 0; i < kCanaryBytes / sizeof(uint64_t); ++i) {
      q[i] = kCanaryQword;
    }
  }

  // Seal a surplus slot into the shared freelist: repaint the shared canary
  // window [8..64). The slot arrives carrying the Free-path ASan poison over
  // [8..slotSize), so lift it across the paint window first and restore it
  // afterwards - a parked shared-freelist slot keeps the stale-write poison,
  // matching the shadow state Free leaves on thread-cache slots and the
  // window Refill lifts again before its canary read.
  void SealSharedSlot(int idx, FreeNode *node) {
    AsanUnpoisonRange(reinterpret_cast<char *>(node) + kCanaryOffset, kCanaryBytes);
    PaintCanary(node);
    AsanPoisonRange(reinterpret_cast<char *>(node) + kCanaryOffset, buckets_[idx].slotSize - kCanaryOffset);
  }

  static void CheckCanaryOne(int idx, void *slot) {
    if (!PoisonOn()) {
      return;
    }
    auto *q = reinterpret_cast<uint64_t *>(reinterpret_cast<char *>(slot) + kCanaryOffset);
    for (size_t i = 0; i < kCanaryBytes / sizeof(uint64_t); ++i) {
      if (q[i] == kCanaryQword) {
        continue;
      }
      BustNote(1, (uint64_t)idx, reinterpret_cast<uint64_t>(slot));
      std::fprintf(stderr, "[SLABCANARY] slot %p bucket %d qword %zu overwritten\n", slot, idx, i);
      for (size_t j = 0; j < kCanaryBytes / sizeof(uint64_t); ++j) {
        std::fprintf(stderr, "  [+%02zu] %016llx%s\n", kCanaryOffset + j * sizeof(uint64_t),
                     static_cast<unsigned long long>(q[j]), q[j] == kCanaryQword ? " (canary)" : "");
      }
      std::fflush(stderr);
      *(volatile int *)0 = 0;
    }
  }

  // Walk a shared-freelist chain validating the canary windows. Shared-parked
  // slots carry the stale-write poison over [8..slotSize) (Free and
  // SealSharedSlot establish it), so lift the window for the read and restore
  // it afterwards - the walk must not leave the shadow state changed.
  void CheckCanaryChain(int idx, FreeNode *chain) {
    if (!PoisonOn()) {
      return;
    }
    while (chain != nullptr) {
      AsanUnpoisonRange(reinterpret_cast<char *>(chain) + kCanaryOffset, kCanaryBytes);
      CheckCanaryOne(idx, chain);
      AsanPoisonRange(reinterpret_cast<char *>(chain) + kCanaryOffset, buckets_[idx].slotSize - kCanaryOffset);
      chain = chain->next;
    }
  }

  // Free's overflow path: keep kCacheKeep slots in the thread cache, return
  // the rest to the bucket's shared freelist so allocating threads reuse
  // them instead of carving new pages. The shared freelist splice takes the
  // page mutex.
  void ReturnSurplus(int idx, FreeNode **cache, uint32_t *lens) {
    RecordOp(SlabOp::SurplusReturn, (uint64_t)idx, reinterpret_cast<uint64_t>(cache[idx]), 0);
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
      // FA-class wild next pointer faults (issue #141 crash morphology).
      RecordOp(SlabOp::RefillShared, (uint64_t)idx, reinterpret_cast<uint64_t>(b.freelist), 0);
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
    RecordOp(SlabOp::RefillCarve, (uint64_t)idx, reinterpret_cast<uint64_t>(mem), 0);
    if (!TrapOn()) {
      SpliceToCache(idx, cache, b.freelist);
      b.freelist = nullptr;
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
    // the PREVIOUS page's slot area: the freedCount fetch_add lands on
    // another page's freed slots (poisoned shadow under ASan -> abort;
    // silent slot corruption in release) and the mprotect span covers
    // foreign memory. Pages are never unmapped, so the 2x reservation costs
    // virtual address space only - the untouched tail never becomes resident.
    void *raw = ::mmap(nullptr, kSlabPageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) {
      throw std::bad_alloc();
    }
    return reinterpret_cast<void *>((reinterpret_cast<uintptr_t>(raw) + kSlabPageSize - 1) &
                                    ~(uintptr_t)(kSlabPageSize - 1));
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
    return base;
  }
};

// ========== GcCollector ==========

class GcCollector {
 public:
  static GcCollector &instance() {
    // Deliberately leaked: the collector must outlive every embedder-side
    // owner (apy's DALangPy singleton etc.). A function-local static is
    // destroyed at module unload BEFORE those owners tear their VMs down,
    // and any later GcNew/FreeObject then locks a destroyed registerMutex_
    // ("mutex lock failed: Invalid argument" at interpreter exit).
    static GcCollector *gc = new GcCollector();
    return *gc;
  }

  // Publish a freshly allocated object onto the all-objects list.
  // The mutex keeps list splices atomic once GcNew may run on multiple
  // scheduler threads (the runtime stays single-threaded for now).
  void RegisterObject(GcHeader *obj) {
    std::lock_guard<std::mutex> lock(registerMutex_);
    obj->next = sentinel_.next;
    obj->prev = &sentinel_;
    sentinel_.next->prev = obj;
    sentinel_.next = obj;
  }

  // Visit every live GC heap object. Used by VM cleanup (e.g., to free native
  // coroutine contexts held in HeapFrames before ReleaseAll frees the heap).
  template <typename Fn>
  void ForEachObject(Fn &&fn) {
    GcHeader *cur = sentinel_.next;
    while (cur != &sentinel_) {
      GcHeader *next = cur->next;
      fn(cur);
      cur = next;
    }
  }

  // Number of objects on the all-objects list. Diagnostic (the ASan
  // ALLOC_TRACE leak signal keys on live growth, not reserved-page ratchet);
  // takes registerMutex_ so it is safe against concurrent GcNew/sweep.
  size_t LiveObjectCount() {
    std::lock_guard<std::mutex> lock(registerMutex_);
    size_t live = 0;
    for (GcHeader *c = sentinel_.next; c != &sentinel_; c = c->next) {
      ++live;
    }
    return live;
  }

  // Reset every object's mark bit to false at the start of the mark phase so
  // objects marked=true by GcNew don't bypass tracing.
  void ClearAllMarks() {
    for (GcHeader *c = sentinel_.next; c != &sentinel_; c = c->next) {
      c->marked = false;
    }
  }

  // Declared here, defined in gc.cc (needs full type definitions)
  void FreeObject(GcHeader *obj);
  void Collect();
  void SweepPhase();
  // Deferred marking: TraceSlot/TraceObject mark + push onto the worklist;
  // DrainMarkStack processes it. Keeps the mark phase safe for arbitrarily
  // deep object graphs (the parallel runtime builds chains thousands of
  // levels deep - recursive marking overflowed the main-thread stack).
  void TraceSlot(const Slot &slot);
  void TraceObject(GcHeader *obj);
  void MarkPush(GcHeader *obj);
  void MarkPushSlot(const Slot &slot);
  void DrainMarkStack();
  void MarkProcessOne(GcHeader *obj);
  void UnrefChildSlots(GcHeader *obj);
  void ClearChildSlots(GcHeader *obj);
  void DecRefChildStrings(GcHeader *obj);
  void CallFinalizer(GcHeader *obj);

  // Release every GC object on the heap. Called by ~VM() after all roots
  // are cleared so that objects' malloc-backed internal buffers (FlatHashMap
  // buckets, std::vector elements, std::string data) are freed, which ASAN
  // tracks. Slab pages themselves are reclaimed by the OS at process exit.
  // Must be called before SetVM(nullptr) (CallFinalizer needs vm_).
  void ReleaseAll();

  // Cross-thread free deferral during the sweep phase (parallel runtime): a
  // worker's GcUnref reaching zero mid-sweep must not unlink/free an object
  // while the sweep iterates the all-objects list. Such frees are parked via
  // DeferFree and drained when the sweep ends.
  bool SweepInProgress() const { return sweeping_.load(std::memory_order_acquire); }
  void BeginSweep() { sweeping_.store(true, std::memory_order_release); }
  void EndSweep();
  void DeferFree(GcHeader *h);

  void OnAlloc();  // Defined in gc.cc (needs full VM type)

  // GC re-entrancy guard: defer sweep when C++ code holds GC references
  // in local variables invisible to GcMarkRoots. Thread-local state: GcGuard
  // is RAII on the executing thread, and with the multi-thread runtime each
  // worker defers sweeps independently (GcMarkRoots runs at safepoints where
  // no worker is mid-slice, so only the allocating thread's own deferral
  // matters).
  static int DisableDepth() { return t_gcDisableCount; }
  void DisableGC() { ++t_gcDisableCount; }
  void EnableGC();  // Defined in gc.cc (needs full VM type)

  // Temporary GC roots: an object created in C++ but not yet reachable from
  // VM roots (stack/frames/modules) can be registered here so GcMarkRoots
  // traces it during a sweep that fires while the C++ code is mid-operation.
  // This replaces a full GcGuard for the list/set/dict intrinsics: the object
  // is rooted the moment it exists, so GC may run freely (and collect orphaned
  // containers) instead of being deferred for the whole intrinsic body.
  void AddTempRoot(GcHeader *h) { t_tempRoots.push_back(h); }
  static const std::vector<GcHeader *> &TempRoots() { return t_tempRoots; }
  void RemoveTempRoot(GcHeader *h) {
    for (size_t i = t_tempRoots.size(); i > 0; --i) {
      if (t_tempRoots[i - 1] == h) {
        t_tempRoots.erase(t_tempRoots.begin() + (i - 1));
        return;
      }
    }
  }

  // RAII guard for AddTempRoot/RemoveTempRoot. Ensures the temp root is always
  // removed, even if an exception is thrown between Add and Remove.
  class TempRootGuard {
   public:
    explicit TempRootGuard(GcHeader *h) : h_(h) { GcCollector::instance().AddTempRoot(h_); }
    ~TempRootGuard() { GcCollector::instance().RemoveTempRoot(h_); }
    TempRootGuard(const TempRootGuard &) = delete;
    TempRootGuard &operator=(const TempRootGuard &) = delete;

   private:
    GcHeader *h_;
  };

  void SetVM(VM *vm) { vm_ = vm; }
  VM *vm() { return vm_; }
  void SetThreshold(int threshold) {
    gcThreshold_ = threshold;
    fixedMode_ = true;  // SetThreshold forces fixed-threshold mode
  }
  int threshold() const { return gcThreshold_; }
  int allocCount() const { return allocCount_.load(std::memory_order_relaxed); }

  SlabAllocator &slab() { return slab_; }
  size_t PageCount() const { return slab_.PageCount(); }
  // Receiver-sanity probe for dispatch-site guards - see
  // SlabAllocator::AddrPlausible for the span argument.
  bool ObjectAddrPlausible(const void *p) const { return slab_.AddrPlausiblePublic(p); }

#ifdef ALANG_GC_DEBUG
  void DumpDiagnostics() const;  // defined in gc.cc
#endif

  // Sampling dump for the AL_GC_STATS leak probe: one "[GCSTATS]" stderr
  // line with live object counts per GcType plus the GC heap's OS footprint
  // (slab pages + live malloc-fallback bytes). Defined in gc.cc.
  void EmitStatsTrace();

 private:
  ~GcCollector() {
    // Deliberately do NOT free slab pages here. The GcCollector is a
    // function-local static whose destructor runs during __cxa_atexit /
    // library teardown, which may precede destruction of still-alive VMs
    // (e.g., Python bindings destroy VMs in __run_exit_handlers). Freeing
    // pages here would leave VM destructors writing into released memory.
    // Pages are reclaimed by the OS at process exit.
  }
  GcCollector() {
    sentinel_.next = &sentinel_;
    sentinel_.prev = &sentinel_;
    InitThreshold();
  }

  void InitThreshold() {
    // Default: adaptive mode with growth factor 2.0
    growthFactor_ = 2.0;
    gcThreshold_ = 100000;  // Initial threshold (same as the fixed default)
    fixedMode_ = false;
    // If AL_GC_THRESHOLD is set, use fixed-threshold mode
    const char *env = std::getenv("AL_GC_THRESHOLD");
    if (env != nullptr) {
      gcThreshold_ = std::stoi(env);
      fixedMode_ = true;
    }
    // If AL_GC_GROWTH is set, override growth factor (adaptive mode)
    const char *growthEnv = std::getenv("AL_GC_GROWTH");
    if (growthEnv != nullptr) {
      growthFactor_ = std::stod(growthEnv);
    }
  }

  void AdjustThreshold();

  GcHeader sentinel_;
  SlabAllocator slab_;
  VM *vm_{nullptr};
  // GC deferral + temp roots live on the executing thread (see the DisableGC
  // comment above).
  static thread_local int t_gcDisableCount;
  static thread_local bool t_gcDeferred;
  static thread_local std::vector<GcHeader *> t_tempRoots;
  // Atomic so cross-thread GcNew keeps the threshold trigger
  // correct. Collection itself still runs on the VM thread (safepoint GC
  // moves it to coordinated stops in a later phase).
  std::atomic<int> allocCount_{0};
  int gcThreshold_;
  double growthFactor_;
  bool fixedMode_;
  // Reusable buffer for SweepPhase to avoid malloc/free churn on every sweep
  // (under ASan, freed buffers go to quarantine, inflating RSS). Cleared
  // (not freed) at the start of each sweep; capacity is reused.
  std::vector<GcHeader *> sweepBuffer_;
  // Objects freed by the most recent SweepPhase - the GC round ring records
  // it at the end of Collect. Written by the single barrier collector.
  uint64_t lastSweepFreed_{0};
  // Explicit mark worklist (deferred marking, see TraceSlot/TraceObject).
  std::vector<GcHeader *> markStack_;
  std::vector<CallableExt *> markCallableStack_;
  // Serializes RegisterObject splices once GcNew runs on multiple threads.
  std::mutex registerMutex_;
  // Sweep-phase cross-thread free deferral (see BeginSweep/EndSweep).
  std::atomic<bool> sweeping_{false};
  std::mutex deferMutex_;
  std::vector<GcHeader *> deferredFrees_;
};

// ========== GcGuard: RAII re-entrancy guard ==========
//
// Prevents GC sweep while C++ code holds GC-referenced Slots in
// local variables not visible to GcMarkRoots. Deferred GC runs
// when the guard goes out of scope.
class GcGuard {
 public:
  GcGuard() { gc_.DisableGC(); }
  ~GcGuard() { gc_.EnableGC(); }
  GcGuard(const GcGuard &) = delete;
  GcGuard &operator=(const GcGuard &) = delete;

 private:
  GcCollector &gc_ = GcCollector::instance();
};

// ========== SlabAlloc: allocator routed through the GC slab ==========
//
// GC-managed objects (Object/Dict/Set) own internal heap buffers (flat hash
// map bucket arrays, flatAttrs vectors). Using this allocator for those
// buffers pools them through the slab so a freed object's buffers are reused
// by the next object instead of being returned to the global allocator. This
// bounds memory to the peak live set and avoids churning the global allocator
// (which, under ASan, keeps every freed buffer in its quarantine, inflating
// RSS). Sizes beyond the slab's largest bucket fall back to malloc/free.
template <typename T>
struct SlabAlloc {
  using value_type = T;

  SlabAlloc() = default;
  template <typename U>
  SlabAlloc(const SlabAlloc<U> &) noexcept {}

  T *allocate(std::size_t n) {
    void *p = GcCollector::instance().slab().Alloc(n * sizeof(T));
    return static_cast<T *>(p);
  }

  void deallocate(T *p, std::size_t n) noexcept { GcCollector::instance().slab().Free(p, n * sizeof(T)); }

  template <typename U>
  bool operator==(const SlabAlloc<U> &) const noexcept {
    return true;
  }
  template <typename U>
  bool operator!=(const SlabAlloc<U> &) const noexcept {
    return false;
  }
};

// ========== GcStrData: slab-routed string buffer ==========
//
// GcString's char buffer uses SlabAlloc<char> instead of std::allocator<char>,
// so large (non-SSO) strings are pooled through the slab and reused when freed
// instead of being returned to the global allocator. Under ASan the global
// allocator keeps every freed buffer in its quarantine, inflating RSS linearly
// (the mem_suite rc_string FAIL_LEAK). Sizes beyond the slab's largest bucket
// fall back to malloc/free via SlabAlloc. SlabAlloc is stateless, so libc++'s
// EBO keeps sizeof(GcStrData) == sizeof(std::string) == 24.
using SlabCharAlloc = SlabAlloc<char>;
using GcStrData = std::basic_string<char, std::char_traits<char>, SlabCharAlloc>;

// ========== GcString ==========

// UTF-8 codepoint utilities (free functions, operate on any byte string).
// UTF-8 codepoint helpers (Utf8CharByteLen / ValidSeqLenAt) live in
// lang/common/utf8.h -- the single implementation shared with the lexer
// (identifier/keyword matching) and the error renderer.

// Count codepoints in a UTF-8 byte string, stepping by ValidSeqLenAt: a
// maximal valid sequence counts as one codepoint, and EVERY byte that does
// not begin one (lone continuation, invalid lead, truncated/malformed
// sequence) counts as exactly one (invalid) codepoint -- one codepoint per
// bad byte, matching the bytes.decode(replace) policy. No byte is skipped,
// so len() never loses bytes of a readRaw result.
inline size_t CountCodepoints(std::string_view str) {
  size_t count = 0;
  size_t i = 0;
  while (i < str.size()) {
    size_t l = ValidSeqLenAt(str, i);
    if (l == 0) {
      break;
    }
    ++count;
    i += l;
  }
  return count;
}

// Convert codepoint index -> byte position. Returns str.size() if cpIndex is
// out of range (past the last codepoint). Used to implement s[i]: find the
// byte position of the i-th codepoint, then slice ValidSeqLenAt bytes.
// Stepping matches CountCodepoints exactly so len() and s[i] stay in sync
// even for strings carrying raw invalid bytes.
inline size_t CodepointToByteIndex(std::string_view str, size_t cpIndex) {
  size_t cp = 0;
  size_t i = 0;
  while (i < str.size() && cp < cpIndex) {
    size_t clen = ValidSeqLenAt(str, i);
    if (clen == 0) {
      break;
    }
    i += clen;
    ++cp;
  }
  return i;
}

// Convert byte position -> codepoint index. Counts codepoint starts in
// str[0..bytePos). If bytePos falls mid-character, returns the codepoint
// index of the previous char start (i.e., the index of the char that
// contains bytePos). Returns codepoint_count for bytePos >= size.
inline size_t ByteToCodepointIndex(std::string_view str, size_t bytePos) {
  if (bytePos > str.size()) {
    bytePos = str.size();
  }
  size_t cp = 0;
  size_t i = 0;
  while (i < bytePos) {
    size_t clen = ValidSeqLenAt(str, i);
    if (clen == 0) {
      break;
    }
    if (i + clen > bytePos) {
      // bytePos is mid-character; the codepoint starting at i contains it.
      break;
    }
    i += clen;
    ++cp;
  }
  return cp;
}

struct GcString {
  GcHeader header;
  GcStrData data;
  // Cached count of UTF-8 codepoints in `data`. Computed once at
  // construction; ALang strings are immutable, so this never needs
  // recomputation. Enables O(1) s.len (was O(n) byte count + O(n) char
  // count via repeated Utf8CharByteLen calls).
  size_t codepointCount;
  // Last subscript anchor (codepoint index + its byte offset). Strings are
  // immutable so the mapping never goes stale; caching the last lookup lets
  // sequential s[i] scans advance in O(1) per step instead of rescanning
  // from the start, which made character loops over long strings quadratic.
  mutable size_t subCacheIdx = 0;
  mutable size_t subCacheOff = 0;

  // Accessors.
  size_t CodepointCount() const { return codepointCount; }
  size_t ByteLen() const { return data.size(); }

  explicit GcString(const std::string &str)
      : data(str.data(), str.size(), SlabCharAlloc()), codepointCount(CountCodepoints(data)) {}
  explicit GcString(std::string &&str)
      : data(str.data(), str.size(), SlabCharAlloc()), codepointCount(CountCodepoints(data)) {}
  explicit GcString(const char *str)
      : data(str != nullptr ? str : "", str != nullptr ? std::char_traits<char>::length(str) : 0, SlabCharAlloc()),
        codepointCount(CountCodepoints(data)) {}
  explicit GcString(const GcStrData &str) : data(str), codepointCount(CountCodepoints(data)) {}
  explicit GcString(GcStrData &&str) : data(std::move(str)), codepointCount(CountCodepoints(data)) {}
  // Trusted-count construction: the buffer is assembled from already
  // validated pieces (string+string concat, codepoint-aligned single-char
  // slices, repeats of a validated string, ASCII renderings). UTF-8 validity
  // and codepoint counts are additive over concatenation - valid + valid is
  // valid, and the counts sum - so rewalking the whole buffer is redundant
  // there (O(len) per append made incremental string building O(n^2)). A
  // wrong count silently breaks len()/s[i], so only pass counts derived
  // from the pieces' own codepointCount values; buffers born from raw
  // external bytes keep the validating constructors above.
  GcString(GcStrData &&str, size_t trustedCodepoints) : data(std::move(str)), codepointCount(trustedCodepoints) {}
  GcString(std::string &&str, size_t trustedCodepoints)
      : data(str.data(), str.size(), SlabCharAlloc()), codepointCount(trustedCodepoints) {}
  GcString() : data(), codepointCount(0) {}

  const char *c_str() const { return data.c_str(); }
};

// Immutable byte sequence (the `bytes` type). Holds raw bytes without any
// UTF-8 interpretation. All byte values 0-255 are valid; GcStrData is reused
// as the storage buffer.
struct GcBytes {
  GcHeader header;
  GcStrData data;

  size_t ByteLen() const { return data.size(); }

  explicit GcBytes(const std::string &raw) : data(raw.data(), raw.size(), SlabCharAlloc()) {}
  explicit GcBytes(std::string &&raw) : data(raw.data(), raw.size(), SlabCharAlloc()) {}
  explicit GcBytes(const char *raw, size_t len)
      : data(raw != nullptr ? raw : "", raw != nullptr ? len : 0, SlabCharAlloc()) {}
  explicit GcBytes(const GcStrData &d) : data(d) {}
  explicit GcBytes(GcStrData &&d) : data(std::move(d)) {}
  GcBytes() : data() {}

  const char *c_str() const { return data.c_str(); }
};

// ========== GcUnref (after GcCollector is fully defined) ==========

inline void GcUnref(GcHeader *h) {
  if (h == nullptr) {
    return;
  }
  // Guarded release: a count <= 0 owns nothing (protects against unbalanced
  // unrefs exactly as the pre-atomic code did). The fetch_sub itself is the
  // ownership transfer; acq_rel pairs with the ref in GcRef and orders the
  // finalizer/free path below against concurrent observers.
  if (h->refcount.load(std::memory_order_relaxed) <= 0) {
    return;
  }
  if (h->refcount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
    auto &gc = GcCollector::instance();
    gc.CallFinalizer(h);
    gc.UnrefChildSlots(h);
    // No manual unlink here: FreeObject unlinks under the register mutex.
    // The old unlink-then-FreeObject pair double-unlinked - harmless
    // single-threaded (the second pass touched only the node's own stale
    // pointers) but corrupting once workers freed concurrently.
    gc.FreeObject(h);
  }
}

// ========== GcTypeFor primary template ==========

template <typename T>
struct GcTypeFor;

// ========== GcNew template ==========

template <typename T, typename... Args>
T *GcNew(Args &&...args) {
  auto &gc = GcCollector::instance();
  void *mem = gc.slab().Alloc(sizeof(T));
  auto *obj = ::new (mem) T(std::forward<Args>(args)...);
  auto *header = reinterpret_cast<GcHeader *>(obj);
  // Relaxed stores: the object is not yet visible to any other thread; the
  // register mutex below provides the publication edge.
  header->refcount.store(0, std::memory_order_relaxed);
  header->type = GcTypeFor<T>::value;
  header->marked = true;
  gc.OnAlloc();
  gc.RegisterObject(header);
  return obj;
}

// ========== GcTypeFor specializations ==========

template <>
struct GcTypeFor<struct lang::vm::Object> {
  static constexpr GcType value = GcType_Object;
};
template <>
struct GcTypeFor<struct lang::vm::List> {
  static constexpr GcType value = GcType_List;
};
template <>
struct GcTypeFor<struct lang::vm::Dict> {
  static constexpr GcType value = GcType_Dict;
};
template <>
struct GcTypeFor<struct lang::vm::Set> {
  static constexpr GcType value = GcType_Set;
};
template <>
struct GcTypeFor<struct lang::vm::GcString> {
  static constexpr GcType value = GcType_String;
};
template <>
struct GcTypeFor<struct lang::vm::GcBytes> {
  static constexpr GcType value = GcType_Bytes;
};

// ========== GcStringPool ==========

class GcStringPool {
 public:
  GcString *Intern(const std::string &str) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    auto it = interned_.find(str);
    if (it != interned_.end()) {
      return it->second;
    }
    auto *gs = GcNew<GcString>(str);
    GcRef(&gs->header);
    SetInterned(&gs->header);
    // interned_ keys stay std::string (hash/equality unaffected by allocator);
    // the conversion allocates one temporary per unique interned string.
    interned_[std::string(gs->data.data(), gs->data.size())] = gs;
    return gs;
  }

  GcString *Intern(const char *str) {
    // NOTE: never cache by pointer (a previous pointer-keyed cache here was
    // unsound: std::string buffer addresses get reused by the allocator, so a
    // caller's c_str() could alias a stale key and return the wrong interned
    // string). Content-keyed lookup only.
    return Intern(std::string(str ? str : ""));
  }

  // Length-aware overload: strings carrying embedded NULs (e.g. constants
  // with \x00 escapes) must not be truncated by a strlen hop.
  GcString *Intern(const char *str, size_t len) {
    return Intern(str != nullptr ? std::string(str, len) : std::string());
  }

  // Template so callers can hand off either std::string (callers' temporaries)
  // or GcStrData (slab-backed buffers from the string-building hot paths)
  // without an intermediate copy. GcString's constructors dispatch on type.
  template <typename Str>
  GcString *StoreUnique(Str &&str) {
    return GcNew<GcString>(std::forward<Str>(str));
  }

  // StoreUnique variant carrying a precomputed codepoint count for buffers
  // assembled from already validated pieces - see the trusted-count
  // GcString constructors for the validity argument.
  template <typename Str>
  GcString *StoreUniqueTrusted(Str &&str, size_t trustedCodepoints) {
    return GcNew<GcString>(std::forward<Str>(str), trustedCodepoints);
  }

  void GcTraceAll() {
    // Recursive lock: GcNew under Intern may fire OnAlloc -> Collect ->
    // GcMarkRoots, which re-enters here on the same thread. Cross-thread
    // access stays serialized; the planned safepoint GC removes the nesting.
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    for (auto &[_, gs] : interned_) {
      GcCollector::instance().TraceObject(&gs->header);
    }
  }

  void Clear() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    for (auto &[_, gs] : interned_) {
      GcUnref(&gs->header);
    }
    interned_.clear();
  }

 private:
  // Interning may be reached from any scheduler thread once GcNew
  // is multi-thread capable; serialize map access (returns stay stable enough
  // for single-thread use: a caller holding the returned pointer across a
  // concurrent Intern must re-look-up, the map owns the entries).
  mutable std::recursive_mutex mutex_;
  std::unordered_map<std::string, GcString *> interned_;
};

}  // namespace vm
}  // namespace lang

#endif  // __GC_GC_H__