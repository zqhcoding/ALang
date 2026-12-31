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

// Memory forensics implementation (see memdbg.h for the toolkit overview).
//
// This file defines the SlabAllocator / GcCollector forensics member
// functions declared in gc.h (integrity walks, bust emitters, canary
// seal/check, trap quarantine, crash-trace and stats emitters) plus the
// bust/round rings they feed. The hot inline pieces (the slab-op ring) live
// in memdbg.h so the alloc/free fast paths pay no cross-TU call. The
// quarantine/protected-page state stays on SlabAllocator (allocator-owned
// data); this file owns only the policy code and the diagnostic rings.

#include "vm/vm.h"
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include "vm/gc.h"
#include "vm/crash_dump.h"
#include "common/logger.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if !defined(_MSC_VER)
#include <execinfo.h>  // backtrace(): glibc / macOS; MSVC has no equivalent header
#endif
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(_MSC_VER)
#include <intrin.h>
#include <windows.h>  // RtlCaptureStackBackTrace(): the bust backtraces of the MSVC build
#pragma intrinsic(_ReturnAddress)
#endif

#if defined(LANG_ASAN_ACTIVE)
#include <sanitizer/asan_interface.h>
#endif

namespace {

// ========== Crash forensics shared state (gc round ring + slab bust ring) ==
//
// Written by Collect / the integrity guards, read by the crash dump emitters
// (lang::vm::EmitGcRoundCrashTrace below). Fixed rings, no allocation, plain
// reads tolerated in signal context on the faulting thread.
struct GcRoundRec {
  std::atomic<uint64_t> seq{0};
  std::atomic<int64_t> steadyMs{0};
  std::atomic<uint64_t> kind{0};
  std::atomic<uint64_t> freed{0};
  std::atomic<uint64_t> freedRcZero{0};
  std::atomic<uint64_t> freedRcPositive{0};
  std::atomic<uint64_t> gracedCount{0};
  std::atomic<uint64_t> keptAliveCount{0};
  std::atomic<uint64_t> verdictAmbiguous{0};
  std::atomic<int64_t> rootsMs{0};
  std::atomic<int64_t> markMs{0};
  std::atomic<int64_t> sweepMs{0};
  std::atomic<int64_t> adjustMs{0};
  std::atomic<int64_t> reapMs{0};
  std::atomic<int64_t> verifyMs{0};
  std::atomic<int64_t> drainMs{0};
  std::atomic<int64_t> pruneMs{0};
  std::atomic<uint64_t> candidates{0};
  std::atomic<uint64_t> cycleVisited{0};
  std::atomic<uint64_t> cycleIsland{0};
  std::atomic<uint64_t> censusNamed{0};
  std::atomic<uint64_t> censusSaved{0};
  std::atomic<uint64_t> pinReleases{0};
  std::atomic<int64_t> totalMs{0};
  std::atomic<uint64_t> sharedNodes{0};
  std::atomic<uint64_t> pages{0};
};
// alignas keeps concurrent writers on distinct cache lines (the index
// reservation hands adjacent slots to different threads).
alignas(64) GcRoundRec gGcRounds[32];
std::atomic<uint64_t> gGcRoundIdx{0};

struct SlabBustRec {
  std::atomic<uint64_t> kind{0};  // 1=canary 2=chain 3=cache 4=foreign-free
  std::atomic<uint64_t> bucket{0};
  std::atomic<uint64_t> node{0};
  std::atomic<int64_t> steadyMs{0};
};
alignas(64) SlabBustRec gSlabBusts[8];
std::atomic<uint64_t> gSlabBustIdx{0};

// Cycle-collector island verdict ring: one record per trial-deletion round
// that selected a non-empty island. Namespace names are stored inline (5
// qwords each) - the member header is freed moments after the record, so no
// pointer may survive into the dump reader's context.
struct CycleIslandRec {
  std::atomic<uint64_t> seq{0};
  std::atomic<int64_t> steadyMs{0};
  std::atomic<uint64_t> members{0};
  std::atomic<uint64_t> freed{0};
  std::atomic<uint64_t> nsSeen{0};  // namespaces found (may exceed the 3 recorded)
  std::atomic<uint64_t> nsName[3][5];
  std::atomic<int64_t> nsRc[3];
  std::atomic<int64_t> nsInternalIn[3];
  std::atomic<uint64_t> nsClaimed[3];
};
alignas(64) CycleIslandRec gCycleIslands[8];
std::atomic<uint64_t> gCycleIslandIdx{0};

// Global recent-frees ring: (node, steady ms) per slab Free, cross-thread.
// Read by the dead-object bust to answer "who freed this memory, and when
// relative to the fault" - the per-thread op ring cannot. Fields are
// relaxed atomics: workers write while the crash emitter on another thread
// reads, and the ring wraps under churn (a slow writer's slot can be
// re-targeted 64 records later) - torn or overwritten entries are
// acceptable forensics, unsynchronized word tearing is not.
struct FreeRec {
  std::atomic<uint64_t> node{0};
  std::atomic<int64_t> steadyMs{0};
  std::atomic<uint8_t> path{0};  // 0 = refcount destroy, 1 = GC sweep
  std::atomic<uint8_t> hasFrame{0};
  std::atomic<uint32_t> code{0};
  std::atomic<uint32_t> pc{0};
};
alignas(64) FreeRec gFreeRing[64];
std::atomic<uint64_t> gFreeRingIdx{0};
thread_local uint8_t tRecordFreePath{0};

// Destroying-frame stamp read by RecordFree. Set by the GcUnref destroy
// branch (SetRecordFreeFrame); the sweep clears it when its free window
// opens so sweep-driven frees are not mislabeled with a stale mutator frame.
struct FreeFrameStamp {
  uint32_t code{0};
  uint32_t pc{0};
  bool hasFrame{false};
};
thread_local FreeFrameStamp tRecordFreeFrame;

// Sweep-live ring: unmarked non-string objects freed by SweepPhase while
// their refcount was still positive (cycle collection is legitimate; a live
// holder invisible to the mark roots is the stale-slot bug class). Fixed
// ring, no allocation, class name copied into a fixed buffer (two 64-bit
// words, atomically published) because the object's own storage is released
// right after the record.
struct SweepLiveRec {
  std::atomic<uint64_t> node{0};
  std::atomic<uint64_t> count{0};
  std::atomic<uint64_t> classNameWords[2]{};  // 15 chars + NUL, NUL-padded
  std::atomic<int64_t> steadyMs{0};
};
alignas(64) SweepLiveRec gSweepLiveRing[16];
std::atomic<uint64_t> gSweepLiveIdx{0};

// Print bound for [OVERUNREF] / [OVERUNREF-REAL]: backtrace() per event is
// expensive and a churn-heavy run recycles ledger entries (address-keyed), so
// the per-entry first-over-release gate alone does not bound output - the
// skew-flavored signal alone flooded 5M+ lines under GC-stress churn. The
// counters keep tracking every occurrence; only the stderr emission is
// capped (the bust dump replays the full ledger/counter state).
constexpr uint64_t kLedgerOverUnrefPrintCap = 64;
std::atomic<uint64_t> gLedgerOverUnrefPrints{0};

// Per-ref history ring (AL_REF_REC, see memdbg.h): every gated GcRef/GcUnref
// appends (op, node, steady ms, calling frame code+pc). Cross-thread like the
// free ring - workers ref/unref while the bust emitter on another thread
// reads; torn or overwritten entries are acceptable forensics (same contract
// as gFreeRing). Power-of-two size, mask-indexed, overwrite-oldest.
constexpr uint64_t kRefRingSize = 32768;  // 1.5 MiB static BSS; only touched pages cost memory, and the wider window
                                          // keeps the last pin holder inside the replay
struct RefRec {
  std::atomic<uint64_t> node{0};
  std::atomic<uint64_t> slot{0};              // Slot* driving the op (slot copy/destroy), 0 = native/direct
  std::atomic<uint64_t> rcAfter{UINT64_MAX};  // refcount after the op (UINT64_MAX = not yet published by RecordRefRc)
  std::atomic<int64_t> steadyMs{0};
  std::atomic<uint32_t> code{0};
  std::atomic<uint32_t> pc{0};
  std::atomic<uint8_t> unref{0};       // 0 = ref, 1 = unref
  std::atomic<uint8_t> hasFrame{0};    // 1 = code/pc name the calling VM top frame
  std::atomic<uint8_t> nativeSite{0};  // frameless callers: NativeRefSite id (0 = untagged)
  std::atomic<uint64_t> caller{0};     // __builtin_return_address of the ref op (symbolize post-mortem)
  std::atomic<uint64_t> caller2{0};    // RA(1): through out-of-line Slot ref helpers, the real site
  std::atomic<uint64_t> caller3{0};    // RA(2): one more frame up (destroy cascades nest out-of-line helpers)
};
RefRec gRefRing[kRefRingSize];
std::atomic<uint64_t> gRefRingIdx{0};

// Per-node last-op table (AL_REF_REC): the cross-thread ring only keeps the
// last 32768 GLOBAL ops - under app churn a long-lived victim's own ops fall
// out of the window in seconds. This fixed open-addressed table keeps, for
// the most recently touched nodes, WHO performed the last ref and the last
// unref (caller return addresses + steady ms) - exactly the two facts a
// dead-object bust needs. Update cost: one probe chain, relaxed atomics.
struct NodeRefRec {
  std::atomic<uint64_t> node{0};
  std::atomic<uint64_t> lastRefCaller{0};
  std::atomic<uint64_t> lastRefCaller2{0};
  std::atomic<uint64_t> lastUnrefCaller{0};
  std::atomic<uint64_t> lastUnrefCaller2{0};
  std::atomic<int64_t> lastRefMs{0};
  std::atomic<int64_t> lastUnrefMs{0};
  std::atomic<uint32_t> refOps{0};
  std::atomic<uint32_t> unrefOps{0};
  // First unref that pushed unrefOps past refOps on this node: the
  // over-release site (the premature-free family's smoking gun). Recorded
  // once; the report prints it for every imbalanced row.
  std::atomic<uint64_t> firstOverUnrefCaller{0};
  std::atomic<uint64_t> firstOverUnrefCaller2{0};
  std::atomic<uint64_t> firstOverUnrefCaller3{0};
};
constexpr size_t kNodeRecSize =
  262144;  // power of two; 4 MiB static BSS - survives heavy churn so a dead-object victim's ledger stays complete
NodeRefRec gNodeRecs[kNodeRecSize];
std::atomic<uint64_t> gNodeRecSeq{0};

static void RecordNodeOp(bool unref, uint64_t node, uint64_t caller, uint64_t caller2, int64_t ms,
                         uint64_t caller3 = 0) {
  size_t slot = (node * 0x9E3779B97F4A7C15ull >> 47) & (kNodeRecSize - 1);
  for (size_t probe = 0; probe < 8; ++probe) {
    NodeRefRec &rec = gNodeRecs[(slot + probe) & (kNodeRecSize - 1)];
    uint64_t expected = 0;
    if (rec.node.load(std::memory_order_relaxed) == node) {
      if (unref) {
        rec.lastUnrefCaller.store(caller, std::memory_order_relaxed);
        rec.lastUnrefCaller2.store(caller2, std::memory_order_relaxed);
        rec.lastUnrefMs.store(ms, std::memory_order_relaxed);
        const uint32_t prevUnrefs = rec.unrefOps.fetch_add(1, std::memory_order_relaxed);
        // Interned strings are pool-owned: their creation ref is never
        // recorded, so the ledger shows a permanent -1 skew and every pool
        // teardown unref looks like an over-release. The capture (and the
        // trace) is for mutator over-releases only.
        const bool internedNode =
          (reinterpret_cast<const lang::vm::GcHeader *>(node)->refcount.load(std::memory_order_relaxed) &
           0x40000000u) != 0;
        if (prevUnrefs + 1 > rec.refOps.load(std::memory_order_relaxed) && !internedNode &&
            rec.firstOverUnrefCaller.load(std::memory_order_relaxed) == 0) {
          rec.firstOverUnrefCaller.store(caller, std::memory_order_relaxed);
          rec.firstOverUnrefCaller2.store(caller2, std::memory_order_relaxed);
          rec.firstOverUnrefCaller3.store(caller3, std::memory_order_relaxed);
          if (lang::vm::memdbg::OverUnrefTraceOn() &&
              gLedgerOverUnrefPrints.fetch_add(1, std::memory_order_relaxed) < kLedgerOverUnrefPrintCap) {
            std::fprintf(stderr, "[OVERUNREF] node=%p (first over-release)\n", (void *)node);
#if !defined(_MSC_VER)
            void *bt[16];
            const int btN = backtrace(bt, 16);
            for (int bi = 0; bi < btN; ++bi) {
              std::fprintf(stderr, "[OVERUNREF]   bt[%d] pc=0x%011llx\n", bi,
                           (unsigned long long)reinterpret_cast<uintptr_t>(bt[bi]));
            }
#endif
          }
        }
      } else {
        rec.lastRefCaller.store(caller, std::memory_order_relaxed);
        rec.lastRefCaller2.store(caller2, std::memory_order_relaxed);
        rec.lastRefMs.store(ms, std::memory_order_relaxed);
        rec.refOps.fetch_add(1, std::memory_order_relaxed);
      }
      return;
    }
    if (rec.node.compare_exchange_strong(expected, node, std::memory_order_relaxed)) {
      if (!unref) {
        rec.lastRefCaller.store(caller, std::memory_order_relaxed);
        rec.lastRefCaller2.store(caller2, std::memory_order_relaxed);
        rec.lastRefMs.store(ms, std::memory_order_relaxed);
        rec.refOps.store(1, std::memory_order_relaxed);
        rec.lastUnrefCaller.store(0, std::memory_order_relaxed);
        rec.unrefOps.store(0, std::memory_order_relaxed);
      } else {
        rec.lastUnrefCaller.store(caller, std::memory_order_relaxed);
        rec.lastUnrefCaller2.store(caller2, std::memory_order_relaxed);
        rec.lastUnrefMs.store(ms, std::memory_order_relaxed);
        rec.unrefOps.store(1, std::memory_order_relaxed);
        rec.lastRefCaller.store(0, std::memory_order_relaxed);
        rec.refOps.store(0, std::memory_order_relaxed);
      }
      return;
    }
  }
  // Probes exhausted (hash clash with unrelated live nodes): evict by node
  // identity swap - take the seq-offset slot so a steady victim is not
  // always the one evicted.
  NodeRefRec &rec = gNodeRecs[(slot + (gNodeRecSeq.fetch_add(1, std::memory_order_relaxed) & 15)) & (kNodeRecSize - 1)];
  rec.node.store(node, std::memory_order_relaxed);
  if (unref) {
    rec.lastUnrefCaller.store(caller, std::memory_order_relaxed);
    rec.lastUnrefCaller2.store(caller2, std::memory_order_relaxed);
    rec.lastUnrefMs.store(ms, std::memory_order_relaxed);
    rec.lastRefCaller.store(0, std::memory_order_relaxed);
  } else {
    rec.lastRefCaller.store(caller, std::memory_order_relaxed);
    rec.lastRefCaller2.store(caller2, std::memory_order_relaxed);
    rec.lastRefMs.store(ms, std::memory_order_relaxed);
    rec.lastUnrefCaller.store(0, std::memory_order_relaxed);
  }
}

const char *SlabOpName(uint64_t op) {
  static const char *kNames[] = {"none",      "cache-pop",      "refill-shared", "refill-carve",
                                 "free-push", "surplus-return", "malloc"};
  return op < sizeof(kNames) / sizeof(kNames[0]) ? kNames[op] : "?";
}

const char *SlabBustName(uint64_t kind) {
  static const char *kNames[] = {"?",           "canary",      "chain",       "cache",    "foreign-free",
                                 "pop-linkage", "double-free", "stale-write", "wild-free"};
  return kind < sizeof(kNames) / sizeof(kNames[0]) ? kNames[kind] : "?";
}

}  // namespace

namespace lang {
namespace vm {

// ========== Crash forensics: slab state, integrity busts, GC round ring =====
//
// All emitters feed the crash dump (crash_dump.h): they must tolerate signal
// context on the faulting thread - plain reads, no locks, no allocation.

void SlabAllocator::BustNote(uint64_t kind, uint64_t bucket, uint64_t node) {
  SlabBustRec &rec = gSlabBusts[gSlabBustIdx.fetch_add(1, std::memory_order_relaxed) & 7];
  rec.steadyMs.store(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(),
    std::memory_order_relaxed);
  rec.kind.store(kind, std::memory_order_relaxed);
  rec.bucket.store(bucket, std::memory_order_relaxed);
  rec.node.store(node, std::memory_order_relaxed);  // published last
}

// Instruction flight-recorder dump for non-VM call sites: prints the calling
// thread's last 64 dispatched instructions (no-op on threads that never ran a
// slice or when the recorder env is unset).
static void DumpCurrentThreadFrameRec(const char *site) {
  if (!FrameRecEnabled()) {
    return;
  }
  VMExec *e = VM::CurrentThreadExec();
  if (e == nullptr) {
    return;
  }
  std::fprintf(stderr, "[FRAMEREC] site=%s (last 64, oldest first):\n", site);
  const size_t end = e->frameRecIdx_;
  const size_t start = end > 64 ? end - 64 : 0;
  for (size_t i = start; i < end; ++i) {
    const auto &r = e->frameRec_[i & (VMExec::kFrameRecSize - 1)];
    std::fprintf(stderr,
                 "[FRAMEREC] coro=%u pc=%u slotsDepth=%u frameDepth=%u inst=0x%08x code=%u worker=%u aux=%u/%u\n",
                 r.coroId, r.pc, r.slotsDepth, r.frameDepth, r.inst, r.code, r.worker, r.auxPc, r.auxCode);
  }
  std::fflush(stderr);
}

// Pop-time linkage bust: the poisoned slot itself is mapped (it was a valid
// cache node), so its 64 bytes ARE the writer's fingerprint - dump them via
// the crash-forensics chain instead of faulting blind on the wild value.
void SlabAllocator::BustPopLinkage(int idx, FreeNode *node, FreeNode *next) {
  char buf[256];
  CrashDumpBegin("slab pop-linkage bust (stale write into a thread-cache slot)");
  std::snprintf(buf, sizeof(buf), "[SLABPOP] corrupt thread-cache linkage: bucket=%d handedOut=%p newHead=%p\n", idx,
                reinterpret_cast<void *>(node), reinterpret_cast<void *>(next));
  CrashEmitStr(buf);
  if (node != nullptr) {
    // The poisoned slot is mapped (it was a valid cache node): dump its FULL
    // slot - every surviving byte is the writer's write - plus 64 bytes of
    // each neighbor, then the wild value's own neighborhood (usually
    // unmapped, which itself confirms the shape).
    const size_t slotSize = buckets_[idx].slotSize;
    CrashDumpMemory(reinterpret_cast<uintptr_t>(node), slotSize);
    CrashEmitStr("[CRASH] prev neighbor (first 64 bytes):\n");
    CrashDumpMemory(reinterpret_cast<uintptr_t>(node) - slotSize, 64);
    CrashEmitStr("[CRASH] next neighbor (first 64 bytes):\n");
    CrashDumpMemory(reinterpret_cast<uintptr_t>(node) + slotSize, 64);
    CrashDumpFaultAddress(reinterpret_cast<uintptr_t>(next), 0);
  }
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  EmitSweepLiveCrashTrace();
  memdbg::EmitRefRingTail();
  EmitVmFrameCrashTrace();
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::_Exit(139);
}

// The fast check failed: revalidate against the actual page lists (a page
// carved concurrently makes the relaxed bounds stale - the lists are the
// authority) and bust only on a true violation.
void SlabAllocator::SlowCheckOrBust(int idx, FreeNode *node, FreeNode *next) {
  std::lock_guard<std::mutex> lock(pageMutex_);
  // Authoritative revalidation: the ONLY legitimate fast-check failure is a
  // stale page bound (a concurrently carved page not yet in min/max), so the
  // alignment requirement is re-checked here too - a misaligned pointer is
  // invalid regardless of bounds staleness (the FA-class recurrence slipped a
  // misaligned in-page pointer through a membership-only recheck and busted
  // one pop late).
  auto inBucket = [&](void *p) {
    if (p == nullptr) {
      return true;
    }
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    if ((a & 7) != 0) {
      return false;
    }
    for (SlabPage *pg = buckets_[idx].pages; pg != nullptr; pg = pg->next) {
      char *lo = reinterpret_cast<char *>(pg);
      if (a >= reinterpret_cast<uintptr_t>(lo) && a < reinterpret_cast<uintptr_t>(lo) + kSlabPageSize) {
        return true;
      }
    }
    return false;
  };
  if (inBucket(node) && inBucket(next)) {
    return;
  }
  BustNote(5, static_cast<uint64_t>(idx), reinterpret_cast<uint64_t>(next != nullptr ? next : node));
  BustPopLinkage(idx, node, next);
}

void SlabAllocator::AsanPoisonRange(void *ptr, size_t bytes) {
#if defined(LANG_ASAN_ACTIVE)
  __asan_poison_memory_region(ptr, bytes);
#else
  (void)ptr;
  (void)bytes;
#endif
}

void SlabAllocator::AsanUnpoisonRange(void *ptr, size_t bytes) {
#if defined(LANG_ASAN_ACTIVE)
  __asan_unpoison_memory_region(ptr, bytes);
#else
  (void)ptr;
  (void)bytes;
#endif
}

bool SlabAllocator::AsanProbeRange(void *ptr, size_t bytes) {
#if defined(LANG_ASAN_ACTIVE)
  return __asan_region_is_poisoned(ptr, bytes) != nullptr;
#else
  (void)ptr;
  (void)bytes;
  return false;
#endif
}

// Free-site wild-argument bust: the caller passed a pointer that is not an
// allocation base of this bucket (the FA Join/ScanDir shape - a stale buffer
// pointer read out of freed memory). The controlled dump's backtrace names
// the freeing code, converting the random SEGV into a writer capture.
void SlabAllocator::SlowCheckOrBustWild(int idx, void *ptr, size_t size) {
  std::lock_guard<std::mutex> lock(pageMutex_);
  auto inBucket = [&](void *p) {
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    if ((a & 7) != 0) {
      return false;
    }
    for (SlabPage *pg = buckets_[idx].pages; pg != nullptr; pg = pg->next) {
      char *lo = reinterpret_cast<char *>(pg);
      if (a >= reinterpret_cast<uintptr_t>(lo) && a < reinterpret_cast<uintptr_t>(lo) + kSlabPageSize) {
        return true;
      }
    }
    return false;
  };
  if (inBucket(ptr)) {
    return;
  }
  BustNote(8, static_cast<uint64_t>(idx), reinterpret_cast<uint64_t>(ptr));
  std::fprintf(stderr, "[SLABWILD] wild free: ptr=%p bucket=%d size=%zu\n", ptr, idx, size);
  std::fflush(stderr);
  *(volatile int *)0 = 0;
}

// The calling thread's own cache chains: every node must live inside its
// bucket's slab pages, the chain must terminate within capacity, and the
// walked length must match the lockstep lens[] counter (a mismatch means a
// corrupted link or an accounting bug - both corruption signals). See the
// declaration in gc.h for why this residency needs its own walk.
void SlabAllocator::VerifyThreadCaches() {
  if (!memdbg::MemDebugOn()) {
    return;
  }
  // Same opt-in gate as VerifySharedFreelists: AL_SLAB_VERIFY=2 enables the
  // per-barrier thread-cache walk (production default off).
  static const char *level = std::getenv("AL_SLAB_VERIFY");
  if (level == nullptr || level[0] != '2') {
    return;
  }
  FreeNode **cache = ThreadCache();
  uint32_t *lens = CacheLen();
  std::vector<std::pair<char *, char *>> ranges;
  std::lock_guard<std::mutex> lock(pageMutex_);
  for (size_t i = 0; i < buckets_.size(); ++i) {
    if (cache[i] == nullptr) {
      continue;
    }
    Bucket &b = buckets_[i];
    const size_t capacity = b.pageCount.load(std::memory_order_relaxed) * b.slotsPerPage + 1;
    ranges.clear();
    for (SlabPage *p = b.pages; p != nullptr; p = p->next) {
      char *lo = reinterpret_cast<char *>(p);
      ranges.emplace_back(lo, lo + kSlabPageSize);
    }
    std::sort(ranges.begin(), ranges.end());
    size_t n = 0;
    for (FreeNode *node = cache[i]; node != nullptr; node = node->next) {
      auto *np = reinterpret_cast<char *>(node);
      auto it = std::upper_bound(ranges.begin(), ranges.end(), np,
                                 [](char *v, const std::pair<char *, char *> &r) { return v < r.first; });
      bool inBucket = it != ranges.begin() && np < (it - 1)->second;
      if (!inBucket || n >= capacity) {
        BustNote(3, i, reinterpret_cast<uint64_t>(node));
        std::fprintf(stderr,
                     "[SLABCACHE] corrupt thread cache: bucket=%zu slotSize=%zu node=%p inBucket=%d walked=%zu "
                     "capacity=%zu lens=%u\n",
                     i, b.slotSize, reinterpret_cast<void *>(node), inBucket ? 1 : 0, n, capacity, lens[i]);
        std::fflush(stderr);
        *(volatile int *)0 = 0;
      }
      ++n;
    }
    if (n != lens[i]) {
      BustNote(3, i, reinterpret_cast<uint64_t>(cache[i]));
      std::fprintf(stderr, "[SLABCACHE] thread cache lens mismatch: bucket=%zu walked=%zu lens=%u\n", i, n, lens[i]);
      std::fflush(stderr);
      *(volatile int *)0 = 0;
    }
  }
}

void SlabAllocator::EmitCrashTrace() {
  char buf[256];
  // Recent ops ring (the faulting thread's last 16 slab operations, oldest
  // first) - shows the alloc/free sequence that led into the fault.
  const uint32_t seq = memdbg::OpRingSeq();
  lang::vm::CrashEmitStr("[CRASH] slab ops (last 16, oldest first):\n");
  for (size_t i = 0; i < memdbg::kOpRingSize; ++i) {
    const memdbg::SlabOpTrace &t = memdbg::OpRing()[(seq + i) % memdbg::kOpRingSize];
    std::snprintf(buf, sizeof(buf), "[CRASH]  op=%s bucket=%llu node=0x%016llx reqSize=%llu\n",
                  SlabOpName(static_cast<uint64_t>(t.op)), (unsigned long long)t.bucket, (unsigned long long)t.node,
                  (unsigned long long)t.reqSize);
    lang::vm::CrashEmitStr(buf);
  }
  uint32_t *lens = CacheLen();
  std::snprintf(buf, sizeof(buf), "[CRASH] thread cache lens: [%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u]\n", lens[0],
                lens[1], lens[2], lens[3], lens[4], lens[5], lens[6], lens[7], lens[8], lens[9], lens[10], lens[11]);
  lang::vm::CrashEmitStr(buf);
  std::snprintf(buf, sizeof(buf), "[CRASH] slab trap: %zu page(s) currently mprotect-read-only\n",
                protectedPages_.size());
  lang::vm::CrashEmitStr(buf);
  for (size_t i = 0; i < buckets_.size(); ++i) {
    Bucket &b = buckets_[i];
    if (b.pageCount.load(std::memory_order_relaxed) == 0) {
      continue;
    }
    // Freelist head is an unlocked read (diagnostic only, may be torn); the
    // chain itself is deliberately NOT walked here - that is what faulted.
    std::snprintf(buf, sizeof(buf), "[CRASH] slab bucket %zu: slotSize=%zu pages=%zu freelistHead=%p (unlocked)\n", i,
                  b.slotSize, b.pageCount.load(std::memory_order_relaxed), (void *)b.freelist);
    lang::vm::CrashEmitStr(buf);
  }
}

// Fast pop-time linkage check: 8-aligned (every slot is) and inside the
// bucket's page-address span. Relaxed bound reads - the slow path makes
// the final call, so staleness here cannot cause a false bust. AL_DEAD_REF
// enables the check in release builds: a wild free (a stale buffer pointer
// read out of freed memory) silently poisons the thread cache otherwise -
// the corrupting store lands on live payload bytes and the chain walk
// faults much later, in unrelated code.
bool SlabAllocator::CacheLinkSane(int idx, void *p) {
  if (!memdbg::MemDebugOn() && !memdbg::DeadRefOn()) {
    return true;
  }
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
bool SlabAllocator::AddrPlausible(const void *p) const {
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

// AL_SLAB_VERIFY diagnostic: confirm ptr was carved from this bucket's slab
// pages before it enters the thread cache. A foreign or wrong-bucket pointer
// here is a latent allocator-contract bug - the plain Free path never
// traverses the cache chain, so the pollution stays invisible until a chain
// walk (ReturnSurplus) faults on it. Deliberate null deref on failure so
// the crash handler dumps the culprit caller's stack.
void SlabAllocator::VerifyPtr(int idx, void *ptr, size_t size) {
  if (!memdbg::MemDebugOn()) {
    return;
  }
  // Direct-mapped page->bucket cache keyed by the 4 KiB page number: frees
  // concentrate on a few hot pages, so the hit rate stays near 100% and the
  // per-free cost is O(1). Without it every free walked every bucket's full
  // page chain (thousands of nodes as the heap grows), which under ASan
  // turned application startup into a deterministic hang. Entries are
  // self-validating: a stale entry re-walks and re-caches.
  struct PageCacheEntry {
    uintptr_t pageKey{0};
    int bucket{-1};
  };
  static PageCacheEntry cache[512];
  constexpr uintptr_t kPageShift = 12;
  uintptr_t pageKey = reinterpret_cast<uintptr_t>(ptr) >> kPageShift;
  PageCacheEntry &slot = cache[(pageKey * 0x9E3779B97F4A7C15ull >> 47) & 511];
  if (slot.pageKey == pageKey && slot.bucket >= 0) {
    if (slot.bucket == idx) {
      return;
    }
    // Cached bucket disagrees with the freeing bucket: fall through to the
    // full walk for the authoritative verdict (the cache is a hint, the
    // walk is the contract check).
  }
  int foundIn = -1;
  int hitBucket = -1;
  uintptr_t hitPage = 0;
  for (size_t b = 0; b < buckets_.size() && foundIn < 0; ++b) {
    for (SlabPage *p = buckets_[b].pages; p != nullptr; p = p->next) {
      char *lo = reinterpret_cast<char *>(p);
      if (reinterpret_cast<char *>(ptr) >= lo && reinterpret_cast<char *>(ptr) < lo + kSlabPageSize) {
        foundIn = static_cast<int>(b);
        hitBucket = foundIn;
        hitPage = reinterpret_cast<uintptr_t>(ptr) >> kPageShift;
        break;
      }
    }
  }
  if (foundIn == idx) {
    if (hitBucket >= 0) {
      slot.pageKey = hitPage;
      slot.bucket = hitBucket;
    }
    return;
  }
  BustNote(4, (uint64_t)idx, reinterpret_cast<uint64_t>(ptr));
  std::fprintf(stderr, "[SLABBAD] foreign free: ptr=%p size=%zu bucket=%d foundIn=%d\n", ptr, size, idx, foundIn);
  std::fflush(stderr);
  *(volatile int *)0 = 0;
}

bool SlabAllocator::PoisonOn() {
  if (!memdbg::MemDebugOn()) {
    return false;
  }
  static const char *flag = std::getenv("AL_SLAB_POISON");
  return flag == nullptr || flag[0] != '0';
}

void SlabAllocator::PaintCanary(void *slot) {
  // AL_DEAD_REF needs the canary without the poison layer (the pop-side
  // stale-write detector requires "cache-resident slot => canary present"
  // to hold for freshly carved slots too, or their first pop reads zeroed
  // memory and false-busts).
  if (!PoisonOn() && !memdbg::DeadRefOn()) {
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
void SlabAllocator::SealSharedSlot(int idx, FreeNode *node) {
  // SYMMETRY with the handout: the cache-pop path lifts [8..size) poison
  // under MemDebugOn, so the seal that establishes it must be gated the
  // same way. Unconditional sealing (the previous behavior) meant
  // AL_MEM_DEBUG=0 ASan builds carved pages whose slots were poisoned and
  // then handed out with the pop-path unpoison skipped - every allocation
  // from a freshly carved page aborted with use-after-poison (boot-time
  // crash for any module-importing program: the Intern storm carves pages).
  // With the layer off, no canaries and no poison exist anywhere, so the
  // canary readers gate on MemDebugOn too.
  // AL_DEAD_REF paints the canary WITHOUT the poison: the cache-pop
  // stale-write detector (enabled under DeadRefOn) requires the invariant
  // "cache-resident slot => canary present" to hold for freshly carved
  // slots too, or their first pop reads zeroed memory and false-busts.
  if (!memdbg::MemDebugOn() && !memdbg::DeadRefOn()) {
    return;
  }
  if (memdbg::MemDebugOn()) {
    AsanUnpoisonRange(reinterpret_cast<char *>(node) + kCanaryOffset, kCanaryBytes);
  }
  PaintCanary(node);
  if (memdbg::MemDebugOn()) {
    AsanPoisonRange(reinterpret_cast<char *>(node) + kCanaryOffset, buckets_[idx].slotSize - kCanaryOffset);
  }
}

void SlabAllocator::CheckCanaryOne(int idx, void *slot) {
  // Canaries exist only when the seal layer is on (see SealSharedSlot).
  if (!PoisonOn() || !memdbg::MemDebugOn()) {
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
void SlabAllocator::CheckCanaryChain(int idx, FreeNode *chain) {
  // Canaries exist only when the seal layer is on (see SealSharedSlot).
  if (!PoisonOn() || !memdbg::MemDebugOn()) {
    return;
  }
  while (chain != nullptr) {
    AsanUnpoisonRange(reinterpret_cast<char *>(chain) + kCanaryOffset, kCanaryBytes);
    CheckCanaryOne(idx, chain);
    AsanPoisonRange(reinterpret_cast<char *>(chain) + kCanaryOffset, buckets_[idx].slotSize - kCanaryOffset);
    chain = chain->next;
  }
}

// Shared-freelist integrity walk (default on; AL_SLAB_VERIFY=0/1 disables,
// see the gate). Since the bounded refill (kRefillBatch) the shared
// freelist holds thousands of slots for long stretches, so a stale write
// into a freed slot - a premature GC free whose object is still referenced -
// lands on a freelist node's next pointer far more often than it used to,
// and only much later faults as a wild deref inside Refill. This walk
// surfaces that corruption at the next GC round instead: every node must
// live inside THIS bucket's slab pages, and the chain must terminate
// within the bucket's total slot capacity (cycle / duplicate detection).
// Deliberate null deref on violation so the crash handler dumps the stack.
// Returns the total nodes walked (the GC round ring records it).
int64_t SlabAllocator::SharedFreelistLen(int idx) {
  if (idx < 0 || idx >= static_cast<int>(buckets_.size())) {
    return -1;
  }
  std::lock_guard<std::mutex> lock(pageMutex_);
  FreeNode *n = buckets_[idx].freelist;
  int64_t len = 0;
  while (n != nullptr) {
    ++len;
    n = n->next;
  }
  return len;
}

void SlabAllocator::ThreadCacheLens(uint64_t *out12) {
  uint32_t *lens = CacheLen();
  for (size_t i = 0; i < 12 && i < buckets_.size(); ++i) {
    out12[i] = lens[i];
  }
}

// Page-ledger conservation audit (see the declaration in gc.h): with trap
// bookkeeping live, every slot sits in exactly one of live / shared freelist
// / quarantine. The quarantine is walked once and bucketed per page, then
// every page's three ledgers must sum to slotsPerPage. Runs barrier-quiesced
// under pageMutex_ (same window as VerifySharedFreelists).
uint64_t SlabAllocator::VerifyPageLedgers() {
  if (!TrapOn() || !memdbg::MemDebugOn()) {
    return 0;
  }
  static const char *level = std::getenv("AL_SLAB_VERIFY");
  if (level == nullptr || level[0] != '2') {
    return 0;
  }
  std::unordered_map<SlabPage *, uint32_t> quarantined;
  quarantined.reserve(quarantine_.size() * 2 + 16);
  for (const auto &q : quarantine_) {
    auto *page = reinterpret_cast<SlabPage *>(reinterpret_cast<uintptr_t>(q.second) & ~(uintptr_t)(kSlabPageSize - 1));
    quarantined[page] += 1;
  }
  uint64_t badPages = 0;
  uint64_t audited = 0;
  for (size_t i = 0; i < buckets_.size(); ++i) {
    Bucket &b = buckets_[i];
    if (b.slotSize == 0) {
      continue;
    }
    for (SlabPage *page = b.pages; page != nullptr; page = page->next) {
      ++audited;
      uint32_t q = 0;
      auto it = quarantined.find(page);
      if (it != quarantined.end()) {
        q = it->second;
      }
      const uint32_t ledgerSum = page->liveCount + page->freelistCount + q;
      if (ledgerSum != b.slotsPerPage) {
        ++badPages;
        if (badPages <= 16) {
          std::fprintf(stderr,
                       "[SLABLEDGER] page ledger gap: bucket=%zu page=%p slotsPerPage=%zu live=%u freelist=%u "
                       "quarantine=%u gap=%d\n",
                       i, reinterpret_cast<void *>(page), b.slotsPerPage, page->liveCount, page->freelistCount, q,
                       static_cast<int>(b.slotsPerPage) - static_cast<int>(ledgerSum));
        }
      }
    }
  }
  if (badPages > 0) {
    std::fprintf(stderr, "[SLABLEDGER] %llu/%llu pages carry ledger gaps\n", (unsigned long long)badPages,
                 (unsigned long long)audited);
    std::fflush(stderr);
  }
  return badPages;
}

uint64_t SlabAllocator::VerifySharedFreelists() {
  if (!memdbg::MemDebugOn()) {
    return 0;
  }
  // Opt-in gate: the walk runs ONLY when AL_SLAB_VERIFY=2. Unset or 0 = off
  // (production default - the walk is a per-round cost, see the budget
  // below); 1 = Free-site verification only; 2 = free-site verification +
  // the shared-freelist walk + the thread-cache walk. The FA-class crash
  // dereferenced a corrupted freelist next pointer - bytes the canary window
  // [8..64) cannot cover - so the walk remains available as a forensic
  // amplifier, but it no longer taxes every collection by default.
  static const char *level = std::getenv("AL_SLAB_VERIFY");
  if (level == nullptr || level[0] != '2') {
    return 0;
  }
  // Per-Collect node budget. The full walk is O(freelist nodes x log pages)
  // with every step ASan-instrumented; on a long-running churny heap the
  // shared freelist holds tens of thousands of slots (bounded refill keeps
  // them resident), which turned each Collect's verify phase into seconds of
  // wall time - long-lived event-pump apps (atui ut_event, tide soak) hit
  // their 30-120s watchdogs while the collector was "advancing" through the
  // verify, and the sysmon hold applied forever because the walk never
  // froze. The budget turns the walk into a rotating window: each Collect
  // verifies at most kVerifyBudgetNodes per bucket, advancing a per-bucket
  // cursor, so full coverage completes every few rounds and a stale write
  // into any freelist node still surfaces with bounded latency.
  static constexpr uint64_t kVerifyBudgetNodes = 16384;
  static std::atomic<uint64_t> *verifyCursors = nullptr;
  if (verifyCursors == nullptr) {
    verifyCursors = new std::atomic<uint64_t>[buckets_.size()];
    for (size_t i = 0; i < buckets_.size(); ++i) {
      verifyCursors[i].store(0, std::memory_order_relaxed);
    }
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
    uint64_t cursor = verifyCursors[i].load(std::memory_order_relaxed);
    size_t n = 0;
    uint64_t budgetLeft = kVerifyBudgetNodes;
    uint64_t walked = 0;
    for (FreeNode *node = b.freelist; node != nullptr; node = node->next) {
      if (n < cursor) {
        // Rotating window: nodes below this round's cursor were verified in
        // a previous round (or will be once the cursor wraps).
        ++n;
        continue;
      }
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
      ++walked;
      if (progressTick_ != nullptr && (walked & 1023) == 0) {
        progressTick_->fetch_add(1, std::memory_order_relaxed);
      }
      if (--budgetLeft == 0) {
        // Budget exhausted: skip-count the rest of the chain so the total
        // stays a faithful freelist length for the ring record, then advance
        // the cursor for the next Collect.
        while (node->next != nullptr) {
          node = node->next;
          ++n;
        }
        break;
      }
    }
    uint64_t nextCursor = cursor + walked;
    if (n == 0 || nextCursor >= n) {
      nextCursor = 0;  // window reached the chain end: restart from the head
    }
    verifyCursors[i].store(nextCursor, std::memory_order_relaxed);
    totalNodes += n;
  }
  return totalNodes;
}

void SlabAllocator::DumpBucketPages() {
  static constexpr size_t kSizes[] = {64, 96, 128, 176, 256, 384, 512, 768, 1024, 2048, 4096, 8192};
  static const bool depthOn = std::getenv("AL_SLAB_DEPTH") != nullptr;
  std::fprintf(stderr, "[GCPAGES]");
  for (size_t i = 0; i < buckets_.size(); ++i) {
    std::fprintf(stderr, " b%zu=%zu", kSizes[i], buckets_[i].pageCount.load(std::memory_order_relaxed));
    if (depthOn) {
      // Shared-freelist depth + this thread's private cache length. Slot
      // conservation across a GC round (live set flat) but growing page
      // counts means freed slots are stranded somewhere: a deep shared
      // freelist points at refill starvation, a deep private cache at a
      // thread that stopped allocating, and both near zero at slots lost
      // to chain corruption.
      size_t depth = 0;
      uint32_t cacheLen = CacheLen()[i];
      {
        std::lock_guard<std::mutex> lock(pageMutex_);
        for (FreeNode *n = buckets_[i].freelist; n != nullptr; n = n->next) {
          ++depth;
        }
      }
      std::fprintf(stderr, "(f=%zu,c=%u)", depth, cacheLen);
    }
  }
  std::fprintf(stderr, "\n");
}

// ========== Trap quarantine (AL_SLAB_TRAP, diagnostic) ======================
//
// Freed pages go mprotect-read-only (POSIX; Windows no-ops) so the FIRST
// post-free touch faults at the offending instruction with a full native
// backtrace. Default: on in ASan builds (the downstream forensics
// deliverable - the trap catches raw, non-instrumented touches that poison
// probes miss), off in debug builds (the per-page mprotect quarantine taxes
// churn-heavy workloads ~3.5x wall / ~2x sys; the cheap per-slot canary
// layer stays default-on there and already attributes the ref/unref-site
// busts). AL_SLAB_TRAP=0/1 overrides the build-type default explicitly.

bool SlabAllocator::TrapOn() {
  static const bool on = [] {
    const char *v = std::getenv("AL_SLAB_TRAP");
    if (v != nullptr && v[0] != '\0') {
      return v[0] != '0';
    }
#if defined(LANG_ASAN_ACTIVE)
    return true;
#else
    return false;
#endif
  }();
  return on;
}

int SlabAllocator::SlabProtect(void *page, bool protect) {
#if defined(_WIN32)
  (void)page;
  (void)protect;
  return -1;  // trap mode is POSIX-only for now
#else
  return ::mprotect(page, kSlabPageSize, protect ? PROT_READ : (PROT_READ | PROT_WRITE));
#endif
}

// Quarantine bookkeeping for one freed slot; protects the page when its
// last live slot is freed. Runs on the Free path (the live counter and the
// protection step both take pageMutex_).
//
// The protection trigger is the page's live-slot count reaching zero, not
// raw free events: a churny page that freed everything once and then
// partially re-allocated stays silent instead of re-attempting protection
// on every free. Protection additionally requires zero freelist residency
// (freelistCount == 0): with liveCount == 0 AND no slot on the shared
// freelist, every slot of the page is provably in the quarantine - each
// free pushed it there and nothing hands quarantine slots out - so the
// page is mprotected WITHOUT the per-event O(quarantine)+O(freelist)
// presence walk and scrub. That walk was quadratic under slot churn:
// string-churn workloads full-free their carve pages on nearly every free
// (a page carved for one live string holds its 600+ siblings on the
// freelist) and each event scanned the whole quarantine (the fs_finalize
// wall-clock explosion: 26k protect events x ~2.5k-entry scans). A page
// with freelist residency (partial carve, sealed overflow slots) skips
// protection: its freelist slots keep serving allocations normally, and
// its freed slots keep the quarantine's canary / ASan-poison stale-write
// coverage. Premature- and foreign-free detection stays with the free-site
// VerifyPtr, the free-site canary and the mark-verify probe layers; a
// double free breaks the liveCount discipline itself (the count goes
// negative, skipping protection for that page).
//
// When the quarantine is at capacity the slot is spliced into the bucket's
// shared freelist instead of being recorded (freelistCount tracks it).
// Dropping it would leak the slot and permanently pin its page's quarantined
// entries (the page could never re-reach the full-free state through
// residency counting alone, so it never protected, so nothing drained - an
// RSS ratchet). Recycled slots keep their free-site canary, so the
// handout-side stale-write detector still covers them.
void SlabAllocator::TrapNoteFree(int idx, void *ptr) {
  auto *page = reinterpret_cast<SlabPage *>(reinterpret_cast<uintptr_t>(ptr) & ~(uintptr_t)(kSlabPageSize - 1));
  auto *node = reinterpret_cast<FreeNode *>(ptr);
  std::lock_guard<std::mutex> lock(pageMutex_);
  page->liveCount--;
  if (quarantine_.size() < kQuarantineCap) {
    quarantine_.emplace_back(idx, ptr);
    if (page->liveCount != 0 || page->freelistCount != 0 ||
        std::find(protectedPages_.begin(), protectedPages_.end(), std::make_pair(idx, page)) != protectedPages_.end()) {
      return;
    }
    TrapProtectPage(idx, page);
    return;
  }
  SealSharedSlot(idx, node);
  node->next = buckets_[idx].freelist;
  buckets_[idx].freelist = node;
  page->freelistCount++;
}

// Protect one fully-cycled full-free page (see TrapNoteFree for the
// soundness argument): mprotect the slot area read-only and record it for
// the round's ReleaseTrappedPages. No freelist scrub is needed - a fully
// cycled page has no nodes on the shared freelist (every slot was handed
// out, freed, and recorded in the quarantine).
void SlabAllocator::TrapProtectPage(int idx, SlabPage *page) {
  if (SlabProtect(page, true) != 0) {
    return;  // mprotect unavailable/failed: the slot simply stays quarantined
  }
  protectedPages_.emplace_back(idx, page);
}

// Return the trapped pages to circulation (called from Collect). One round
// of quarantine bounds the trapped memory to that round's free volume.
void SlabAllocator::ReleaseTrappedPages() {
  if (!TrapOn() || protectedPages_.empty()) {
    return;
  }
  // AL_SLAB_TRAP_ROUNDS: keep trapped pages protected across N GC rounds so
  // a stale write into a recently freed slot faults IN THE WRITER'S CONTEXT
  // (the default 1 releases before slow polluters touch the page). Memory
  // is bounded by N rounds of free volume.
  static const int trapRounds = [] {
    const char *v = std::getenv("AL_SLAB_TRAP_ROUNDS");
    if (v == nullptr) {
      return 1;
    }
    int n = atoi(v);
    return n < 1 ? 1 : (n > 64 ? 64 : n);
  }();
  static int roundsSinceRelease = 0;
  {
    std::lock_guard<std::mutex> lock(pageMutex_);
    if (protectedPages_.empty()) {
      return;
    }
    if (roundsSinceRelease + 1 < trapRounds) {
      ++roundsSinceRelease;
      return;
    }
    roundsSinceRelease = 0;
  }
  std::lock_guard<std::mutex> lock(pageMutex_);
  for (auto &entry : protectedPages_) {
    const int idx = entry.first;
    SlabPage *page = entry.second;
    SlabProtect(page, false);
    // Every slot of the page is dead and re-listed below; the page restarts
    // its trap cycle fully free.
    page->liveCount = 0;
    page->freelistCount = static_cast<uint32_t>(buckets_[entry.first].slotsPerPage);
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

// ========== Stats/diagnostic emitters =======================================

void GcCollector::EmitStatsTrace() {
  // Sampling dump under the register mutex: GcNew may run on worker threads
  // concurrently, so the all-objects walk must not race a splice/unlink.
  std::lock_guard<std::mutex> lock(registerMutex_);
  // Per-type counts read from the incremental counters (maintained at the
  // RegisterObject / FreeObject sites) instead of an O(heap) all-objects
  // walk; the counter discipline mirrors liveCount_, so the sample values
  // match what the walk produced.
  uint64_t live = 0;
  uint64_t tOther = 0;
  for (int t = 0; t < GcType_Count; ++t) {
    const uint64_t n = liveByType_[static_cast<size_t>(t)].load(std::memory_order_relaxed);
    live += n;
    if (t != GcType_Object && t != GcType_List && t != GcType_Dict && t != GcType_Set && t != GcType_String &&
        t != GcType_Bytes && t != GcType_HeapFrame && t != GcType_ExceptionInfo && t != GcType_Iterator) {
      tOther += n;
    }
  }
  const uint64_t tObj = LiveCountOfType(GcType_Object);
  const uint64_t tList = LiveCountOfType(GcType_List);
  const uint64_t tDict = LiveCountOfType(GcType_Dict);
  const uint64_t tSet = LiveCountOfType(GcType_Set);
  const uint64_t tStr = LiveCountOfType(GcType_String);
  const uint64_t tBytes = LiveCountOfType(GcType_Bytes);
  const uint64_t tFrame = LiveCountOfType(GcType_HeapFrame);
  const uint64_t tEx = LiveCountOfType(GcType_ExceptionInfo);
  const uint64_t tIt = LiveCountOfType(GcType_Iterator);
  std::fprintf(stderr,
               "[GCSTATS] live=%zu obj=%zu list=%zu dict=%zu set=%zu str=%zu bytes=%zu frame=%zu ex=%zu it=%zu "
               "other=%zu slabPages=%zu mallocLive=%zu\n",
               static_cast<size_t>(live), static_cast<size_t>(tObj), static_cast<size_t>(tList),
               static_cast<size_t>(tDict), static_cast<size_t>(tSet), static_cast<size_t>(tStr),
               static_cast<size_t>(tBytes), static_cast<size_t>(tFrame), static_cast<size_t>(tEx),
               static_cast<size_t>(tIt), static_cast<size_t>(tOther), slab_.PageCount(),
               slab_.MallocAllocBytes() - slab_.MallocFreeBytes());
  // Round accounting (kind/phases/victim classes) accompanies every stats
  // sample so a capture session can attribute wall time without a crash.
  // rcFreed is the RC-driven destroy count since the previous sample (the
  // eager zero path, the candidate-pin floor claim, the round-deferred
  // drain) - beside freedTotal (the cycle island) it measures how much
  // reclamation flows through plain RC versus the cycle collector.
  const uint64_t rcDeaths = rcDeathCount_.load(std::memory_order_relaxed);
  const uint64_t rcFreedDelta = rcDeaths - rcDeathEmitted_;
  rcDeathEmitted_ = rcDeaths;
  std::fprintf(stderr,
               "[GCROUND] kind=%s freedTotal=%llu rc0=%llu rc>0=%llu graced=%llu kept=%llu ambig=%llu "
               "roots=%lldms mark=%lldms sweep=%lldms adjust=%lldms reap=%lldms verify=%lldms drain=%lldms "
               "prune=%lldms cands=%llu visited=%llu island=%llu dropClaimed=%llu dropMismatch=%llu dup=%llu "
               "census=%llu/%llu pins=%llu abandoned=%llu rcFreed=%llu total=%lldms\n",
               roundAcc_.kind == 1 ? "drain" : "collect", (unsigned long long)roundAcc_.freedTotal,
               (unsigned long long)roundAcc_.freedRcZero, (unsigned long long)roundAcc_.freedRcPositive,
               (unsigned long long)roundAcc_.gracedCount, (unsigned long long)roundAcc_.keptAliveCount,
               (unsigned long long)roundAcc_.verdictAmbiguous, (long long)roundAcc_.rootsMs,
               (long long)roundAcc_.markMs, (long long)roundAcc_.sweepMs, (long long)roundAcc_.adjustMs,
               (long long)roundAcc_.reapMs, (long long)roundAcc_.verifyMs, (long long)roundAcc_.drainMs,
               (long long)roundAcc_.pruneMs, (unsigned long long)roundAcc_.candidates,
               (unsigned long long)roundAcc_.cycleVisited, (unsigned long long)roundAcc_.cycleIsland,
               (unsigned long long)roundAcc_.islandDropClaimed, (unsigned long long)roundAcc_.islandDropRcMismatch,
               (unsigned long long)roundAcc_.islandDupEntries, (unsigned long long)roundAcc_.censusNamed,
               (unsigned long long)roundAcc_.censusSaved, (unsigned long long)roundAcc_.pinReleases,
               (unsigned long long)roundAcc_.abandonedNewborns, (unsigned long long)rcFreedDelta,
               (long long)roundAcc_.totalMs);
  {
    // Shared-freelist residency per bucket (barrier-quiesced): pages grow
    // while the shared freelist stays empty = the frees never land here.
    // The walk is O(shared nodes) per sample, so it only runs under
    // AL_SLAB_FREELIST_SCAN (see SlabFreelistScanOn); without it [SLABLIVE]
    // prints the handout deltas and the cache lens only.
    uint64_t flen[memdbg::kSlabBucketCount] = {};
    uint64_t clen[memdbg::kSlabBucketCount] = {};
    const uint64_t *flenArg = nullptr;
    if (memdbg::SlabFreelistScanOn()) {
      for (size_t b = 0; b < memdbg::kSlabBucketCount; ++b) {
        flen[b] = slab_.SharedFreelistLen(static_cast<int>(b));
      }
      flenArg = flen;
    }
    slab_.ThreadCacheLens(clen);
    memdbg::EmitSlabLive(flenArg, clen, slab_.DeferredBytes());
    memdbg::EmitSlabLiveTrend();
  }
  slab_.DumpBucketPages();
}

#ifdef ALANG_GC_DEBUG
void GcCollector::DumpDiagnostics() const {
  size_t live = 0;
  size_t tObj = 0, tList = 0, tDict = 0, tSet = 0, tStr = 0, tBytes = 0, tFrame = 0, tEx = 0, tOther = 0;
  for (GcHeader *c = sentinel_.next; c != &sentinel_; c = c->next) {
    ++live;
    switch (c->type) {
      case GcType_Object:
        ++tObj;
        break;
      case GcType_List:
        ++tList;
        break;
      case GcType_Dict:
        ++tDict;
        break;
      case GcType_Set:
        ++tSet;
        break;
      case GcType_String:
        ++tStr;
        break;
      case GcType_Bytes:
        ++tBytes;
        break;
      case GcType_HeapFrame:
        ++tFrame;
        break;
      case GcType_ExceptionInfo:
        ++tEx;
        break;
      default:
        ++tOther;
        break;
    }
  }
  LOG_D << "[GC-Diag] live=" << live << " (obj=" << tObj << " list=" << tList << " dict=" << tDict << " set=" << tSet
        << " str=" << tStr << " bytes=" << tBytes << " frame=" << tFrame << " ex=" << tEx << " other=" << tOther
        << ") slabPages=" << slab_.PageCount() << " mallocAllocBytes=" << slab_.MallocAllocBytes()
        << " mallocFreeBytes=" << slab_.MallocFreeBytes() << " (allocs=" << slab_.MallocAllocs()
        << " frees=" << slab_.MallocFrees() << ")";
}
#endif  // ALANG_GC_DEBUG

// ========== Crash dump emitter glue =========================================

void EmitSlabCrashTrace() { GcCollector::instance().slab().EmitCrashTrace(); }

namespace memdbg {
// ---------- per-bucket slab live accounting (see memdbg.h) ----------
std::atomic<uint64_t> gSlabLive[memdbg::kSlabBucketCount] = {};

// Cumulative per-bucket event counters ([SLABTREND]): carves should track
// the live-set growth; allocs - frees = live. A carve count that outruns the
// live growth by orders of magnitude means freed slots never re-enter any
// freelist.
std::atomic<uint64_t> gSlabCarves[memdbg::kSlabBucketCount] = {};
std::atomic<uint64_t> gSlabAllocs[memdbg::kSlabBucketCount] = {};
std::atomic<uint64_t> gSlabFrees[memdbg::kSlabBucketCount] = {};

void RecordSlabLive(uint64_t op, uint64_t bucket) {
  if (bucket >= memdbg::kSlabBucketCount) {
    return;
  }
  // Handout paths count up (CachePop, RefillShared - the shared-head slot
  // returned directly, RefillCarve - slot 0 returned directly); FreePush
  // counts down. SurplusReturn is a cache->shared transfer (no live change);
  // malloc fallback has its own alloc/free counters.
  if (op == static_cast<uint64_t>(memdbg::SlabOp::CachePop) ||
      op == static_cast<uint64_t>(memdbg::SlabOp::RefillShared) ||
      op == static_cast<uint64_t>(memdbg::SlabOp::RefillCarve)) {
    gSlabLive[bucket].fetch_add(1, std::memory_order_relaxed);
    gSlabAllocs[bucket].fetch_add(1, std::memory_order_relaxed);
  } else if (op == static_cast<uint64_t>(memdbg::SlabOp::FreePush)) {
    gSlabLive[bucket].fetch_sub(1, std::memory_order_relaxed);
    gSlabFrees[bucket].fetch_add(1, std::memory_order_relaxed);
  }
  if (op == static_cast<uint64_t>(memdbg::SlabOp::RefillCarve)) {
    gSlabCarves[bucket].fetch_add(1, std::memory_order_relaxed);
  }
}

void EmitSlabLiveTrend() {
  std::fprintf(stderr, "[SLABTREND]");
  for (size_t b = 0; b < memdbg::kSlabBucketCount; ++b) {
    const uint64_t c = gSlabCarves[b].load(std::memory_order_relaxed);
    if (c != 0) {
      std::fprintf(stderr, " b%zu: carve=%llu alloc=%llu free=%llu", b, (unsigned long long)c,
                   (unsigned long long)gSlabAllocs[b].load(std::memory_order_relaxed),
                   (unsigned long long)gSlabFrees[b].load(std::memory_order_relaxed));
    }
  }
  std::fprintf(stderr, "\n");
}

void EmitSlabLive(const uint64_t *sharedFreelistLen, const uint64_t *cacheLens, size_t deferredBytes) {
  // Print only buckets with a nonzero live count; the line rides the
  // [GCSTATS] sample cadence so a capture session can diff consecutive
  // samples per bucket.
  bool any = false;
  for (size_t b = 0; b < memdbg::kSlabBucketCount; ++b) {
    if (gSlabLive[b].load(std::memory_order_relaxed) != 0) {
      any = true;
      break;
    }
  }
  if (!any) {
    return;
  }
  std::fprintf(stderr, "[SLABLIVE]");
  for (size_t b = 0; b < memdbg::kSlabBucketCount; ++b) {
    const uint64_t v = gSlabLive[b].load(std::memory_order_relaxed);
    if (v != 0) {
      std::fprintf(stderr, " b%zu=%llu", b, (unsigned long long)v);
      if (sharedFreelistLen != nullptr) {
        std::fprintf(stderr, "(fl=%llu)", (unsigned long long)sharedFreelistLen[b]);
      }
    }
  }
  std::fprintf(stderr, " deferred=%zu", deferredBytes);
  bool anyCache = false;
  for (size_t b = 0; b < memdbg::kSlabBucketCount; ++b) {
    if (cacheLens != nullptr && cacheLens[b] != 0) {
      anyCache = true;
    }
  }
  if (anyCache) {
    std::fprintf(stderr, " tcache=");
    for (size_t b = 0; b < memdbg::kSlabBucketCount; ++b) {
      if (cacheLens != nullptr && cacheLens[b] != 0) {
        std::fprintf(stderr, " b%zu=%llu", b, (unsigned long long)cacheLens[b]);
      }
    }
  }
  std::fprintf(stderr, "\n");
}

}  // namespace memdbg

namespace memdbg {
// Constant-pointer audit registry: every pointer StabilizeConstants installs
// is registered; InstLoadConst's raw fallback checks membership. A pointer
// that bypassed the VM stabilization (a Code copied from a dying pool) busts
// here with its code/offset identity instead of a bare ASan strlen abort.

bool ConstAuditOn() {
  static const bool on = std::getenv("AL_CONST_AUDIT") != nullptr;
  return on;
}

namespace {
std::mutex gConstAuditMutex;
std::unordered_set<const void *> gConstAuditSet;
}  // namespace

void ConstAuditAdd(const void *str) {
  if (!ConstAuditOn() || str == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(gConstAuditMutex);
  gConstAuditSet.insert(str);
}

bool ConstAuditLive(const void *str) {
  std::lock_guard<std::mutex> lock(gConstAuditMutex);
  return gConstAuditSet.count(str) != 0;
}

void ClearNodeLedger(uint64_t node) {
  if (node == 0) {
    return;
  }
  size_t slot = (node * 0x9E3779B97F4A7C15ull >> 47) & (kNodeRecSize - 1);
  for (size_t probe = 0; probe < 8; ++probe) {
    NodeRefRec &rec = gNodeRecs[(slot + probe) & (kNodeRecSize - 1)];
    uint64_t expected = node;
    if (rec.node.compare_exchange_strong(expected, 0, std::memory_order_relaxed)) {
      rec.refOps.store(0, std::memory_order_relaxed);
      rec.unrefOps.store(0, std::memory_order_relaxed);
      rec.lastRefCaller.store(0, std::memory_order_relaxed);
      rec.lastRefCaller2.store(0, std::memory_order_relaxed);
      rec.lastUnrefCaller.store(0, std::memory_order_relaxed);
      rec.lastUnrefCaller2.store(0, std::memory_order_relaxed);
      rec.lastRefMs.store(0, std::memory_order_relaxed);
      rec.lastUnrefMs.store(0, std::memory_order_relaxed);
      rec.firstOverUnrefCaller.store(0, std::memory_order_relaxed);
      rec.firstOverUnrefCaller2.store(0, std::memory_order_relaxed);
      rec.firstOverUnrefCaller3.store(0, std::memory_order_relaxed);
      return;
    }
  }
}

std::atomic<uint64_t> gRealOverUnrefs{0};

// Print bound for [OVERUNREF-REAL]: the counter tracks every occurrence, but
// backtrace() per event is expensive and a real imbalance firing in a churn
// loop would flood stderr. The first kRealOverUnrefPrintCap events carry the
// native backtrace; the rest stay counted (the bust dump replays the
// counter).
constexpr uint64_t kRealOverUnrefPrintCap = 64;
void RecordRealOverUnref(uint64_t node) {
  const uint64_t n = gRealOverUnrefs.fetch_add(1, std::memory_order_relaxed) + 1;
  if (!OverUnrefTraceOn() || n > kRealOverUnrefPrintCap) {
    return;
  }
  std::fprintf(stderr, "[OVERUNREF-REAL] n=%llu node=%p\n", (unsigned long long)n, reinterpret_cast<void *>(node));
#if !defined(_MSC_VER)
  void *bt[16];
  const int btN = backtrace(bt, 16);
  for (int bi = 0; bi < btN; ++bi) {
    std::fprintf(stderr, "[OVERUNREF-REAL]   bt[%d] pc=0x%011llx\n", bi,
                 (unsigned long long)reinterpret_cast<uintptr_t>(bt[bi]));
  }
#endif
}

}  // namespace memdbg

namespace {

// Live native stack of the thread hitting a dead-object bust, printed as
// raw PCs starting at the bust function itself. The return-address chain in
// the ref ring stops at the out-of-line Slot helpers; the live stack names
// the over-releaser (the frames between the bust and the GcRef or GcUnref
// call site). POSIX captures through backtrace(), the MSVC build through the
// Win32 capture; the image slide or the map file resolves the PCs.
void EmitKillingBacktrace(const char *title) {
  void *killFrames[24];
#if defined(_MSC_VER)
  const int killN = static_cast<int>(RtlCaptureStackBackTrace(1, 24, killFrames, nullptr));
  const int first = 0;
#else
  const int killN = backtrace(killFrames, 24);
  const int first = 1;
#endif
  char buf[256];
  std::snprintf(buf, sizeof(buf), "[CRASH] %s backtrace (raw pc, symbolize with the image slide):\n", title);
  CrashEmitStr(buf);
  for (int i = first; i < killN; ++i) {
    std::snprintf(buf, sizeof(buf), "[CRASH]  kill[%d] pc=0x%011llx\n", i - first,
                  (unsigned long long)reinterpret_cast<uintptr_t>(killFrames[i]));
    CrashEmitStr(buf);
  }
}

}  // namespace

// Dead-object unref bust: a GcUnref (or a finalizer dispatch) reached memory
// the slab already freed - the offset-0 qword is the freelist linkage, so
// the unref would silently fetch_sub the freelist pointer (freelist
// corruption, the refill wild-AV class) or run a finalizer on dead memory
// (the use-after-poison capture). The poisoned slot's bytes are mapped and
// readable: dump the FULL slot - every surviving byte is the writer's
// fingerprint - plus the free ring naming when the memory was released.
void SlabAllocator::BustDeadUnref(void *obj, uint64_t loadedCount) {
  char buf[256];
  // Full forensic dump ONCE per process; repeat unrefs on dead nodes (a
  // racing loop hits them repeatedly) emit the concise line only. The unref
  // side NEVER throws - GcUnref runs in destructor contexts where throwing
  // is undefined behavior - so after this function returns the caller
  // WITHHOLDS the decrement: the dead object's phantom refcount unit leaks
  // (bounded, harmless) instead of the fetch_sub corrupting the freelist.
  // AL_DEAD_REF_ACTION=abort restores the dump-then-_Exit contract per hit.
  static std::atomic<bool> unrefDumped{false};
  const bool first = !unrefDumped.exchange(true, std::memory_order_relaxed);
  if (!first && std::strcmp(memdbg::DeadRefAction(), "abort") != 0) {
    std::snprintf(buf, sizeof(buf),
                  "[SLABDEAD] unref on freed object (repeat, decrement withheld): obj=%p "
                  "loadedCount=0x%016llx\n",
                  obj, (unsigned long long)loadedCount);
    CrashEmitStr(buf);
    return;
  }
  CrashDumpBegin("dead-object unref (refcount path reached freed slab memory)");
  std::snprintf(buf, sizeof(buf), "[SLABDEAD] unref on freed object: obj=%p loadedCount=0x%016llx\n", obj,
                (unsigned long long)loadedCount);
  CrashEmitStr(buf);
  CrashDumpMemory(reinterpret_cast<uintptr_t>(obj), 256);
  CrashEmitStr("[CRASH] prev neighbor (first 64 bytes):\n");
  CrashDumpMemory(reinterpret_cast<uintptr_t>(obj) - 64, 64);
  CrashEmitStr("[CRASH] next neighbor (first 64 bytes):\n");
  CrashDumpMemory(reinterpret_cast<uintptr_t>(obj) + 256, 64);
  // Native backtrace of the KILLING unref: the RA chain in the ref ring
  // stops at out-of-line Slot helpers; the live stack names the exact
  // over-releaser (the frames between here and the GcUnref call site).
  EmitKillingBacktrace("killing-unref");
  DumpCurrentThreadFrameRec("slabdead-unref");
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  EmitSweepLiveCrashTrace();
  EmitVictimFreeHistory(reinterpret_cast<uint64_t>(obj));
  memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(obj));
  memdbg::EmitRefRingTail();
  EmitVmFrameCrashTrace();
  // Holder census: the ref ring above rarely survives the churn that kept
  // the object alive - name the stale slot's owner directly (slab hits +
  // enclosing-object identification + every readable mapping).
  VM::DumpDeadObjectHolders(reinterpret_cast<GcHeader *>(obj));
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  if (std::strcmp(memdbg::DeadRefAction(), "abort") == 0) {
    std::_Exit(139);
  }
  // Skip mode (default): the decrement is withheld - the caller returns
  // without touching the freed header (see the GcUnrefImpl probe sites).
}

// Dead-object REF guard: a ref (Slot copy / retain) reaching a freed slot is
// the OTHER half of the dead-object family - and historically the worse one:
// the fetch_add lands on the freelist linkage at offset 0, corrupting the
// allocator chain (the wild-node SIGBUS / bogus-className faces downstream).
// Bust with the same attribution chain as the unref side: the ref ring's
// slot stamp names the copying slot, the live backtrace names the copier.
void SlabAllocator::BustDeadRef(void *obj, uint64_t loadedCount) {
  char buf[256];
  // Full forensic dump ONCE per process: a race re-hits the same site and
  // the dump (file write + memory walks + backtrace) would flood. Repeat
  // hits emit the concise line only; AL_DEAD_REF_ACTION=abort keeps the
  // dump-then-_Exit contract per hit.
  static std::atomic<bool> refDumped{false};
  const bool first = !refDumped.exchange(true, std::memory_order_relaxed);
  if (first) {
    CrashDumpBegin("dead-object ref (refcount path reached freed slab memory)");
    std::snprintf(buf, sizeof(buf), "[SLABDEAD] ref on freed object: obj=%p loadedCount=0x%016llx\n", obj,
                  (unsigned long long)loadedCount);
    CrashEmitStr(buf);
    CrashDumpMemory(reinterpret_cast<uintptr_t>(obj), 256);
    CrashEmitStr("[CRASH] prev neighbor (first 64 bytes):\n");
    CrashDumpMemory(reinterpret_cast<uintptr_t>(obj) - 64, 64);
    CrashEmitStr("[CRASH] next neighbor (first 64 bytes):\n");
    CrashDumpMemory(reinterpret_cast<uintptr_t>(obj) + 256, 64);
    EmitKillingBacktrace("killing-ref");
    DumpCurrentThreadFrameRec("slabdead-ref");
    EmitSlabCrashTrace();
    EmitGcRoundCrashTrace();
    EmitSweepLiveCrashTrace();
    EmitVictimFreeHistory(reinterpret_cast<uint64_t>(obj));
    memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(obj));
    memdbg::EmitRefRingTail();
    EmitVmFrameCrashTrace();
    VM::DumpDeadObjectHolders(reinterpret_cast<GcHeader *>(obj));
    lang::LangEventLoopCrashDump();
    CrashDumpEnd();
  } else {
    std::snprintf(buf, sizeof(buf), "[SLABDEAD] ref on freed object (repeat): obj=%p loadedCount=0x%016llx\n", obj,
                  (unsigned long long)loadedCount);
    CrashEmitStr(buf);
  }
  if (std::strcmp(memdbg::DeadRefAction(), "abort") == 0) {
    std::_Exit(139);
  }
  // Throw mode (default): the dead-object ref surfaces as a catchable
  // RuntimeError at the copying/docking site - an application-level race is
  // a language-level exception, not a process kill.
  char hex[24];
  std::snprintf(hex, sizeof(hex), "%llx", (unsigned long long)reinterpret_cast<uintptr_t>(obj));
  throw RuntimeError(std::string("object already freed: ref on a dead object (obj=0x") + hex +
                       ") - concurrent access without synchronization",
                     "", 0, 0, 0);
}

// Frame-code invariant: the executing frame's cached instruction base must
// match its code index's instruction array and pc must stay inside it. A
// desynced base/pc pair dispatches a FOREIGN function's instruction stream -
// the orphaned-operand / double-destroy corruption face (destroys replayed
// from the wrong function context).
bool VM::FrameCodeSane() const {
  if (!memdbg::MemDebugOn()) {
    return true;
  }
  if (E().frame_ == nullptr || E().frameDepth_ == 0) {
    return true;
  }
  const Frame &f = *E().frame_;
  if (f.code >= codes_.size()) {
    return false;
  }
  const Code &c = codes_[f.code];
  return f.instsBase == c.insts.data() && f.instsCount == c.insts.size() && f.pc <= c.insts.size();
}

// Frame-depth invariant bust: the swapped-in frame depth outran the frame
// vector, so the dispatch loop's frame references (and every push) land on a
// ghost frame - the cross-frame slot corruption class. Dump the swap
// bookkeeping (executor depth/size/capacity vs the coroutine's parked depth
// and stack size) plus the standard crash chain.
void VM::BustFrameConfusion(const char *site, size_t expectPc, size_t actualPc, size_t expectCode, size_t actualCode) {
  char buf[256];
  CrashDumpBegin("frame invariant violated (frameDepth_ outran frameStack_ or the resume pc disagree)");
  std::snprintf(buf, sizeof(buf),
                "[FRAMESWAP] site=%s frameDepth_=%zu frameStack_.size()=%zu frameStack_.capacity()=%zu\n", site,
                E().frameDepth_, E().frameStack_.size(), E().frameStack_.capacity());
  CrashEmitStr(buf);
  if (actualPc != 0 || expectPc != 0) {
    std::snprintf(buf, sizeof(buf),
                  "[FRAMESWAP] resume-pc mismatch: expected pc=%zu code=%zu, actual pc=%zu code=%zu\n", expectPc,
                  expectCode, actualPc, actualCode);
    CrashEmitStr(buf);
  }
  HeapFrame *hf = E().currentCoro_;
  if (hf != nullptr) {
    std::snprintf(buf, sizeof(buf), "[FRAMESWAP] coro hf=%p id=%llu state=%d hf->stackDepth=%zu hf->stack.size()=%zu\n",
                  (void *)hf, (unsigned long long)hf->logCoroId, (int)hf->state, (size_t)hf->stackDepth,
                  hf->stack.size());
    CrashEmitStr(buf);
  }
  // The failing frame's exact mismatch dimension (FrameCodeSane calls this
  // only when the invariant failed - name which term diverged so the fix
  // targets the right lifecycle, not a guessed one).
  if (E().frame_ != nullptr && E().frameDepth_ > 0) {
    const Frame &f = *E().frame_;
    const bool codeInRange = f.code < codes_.size();
    if (!codeInRange) {
      std::snprintf(buf, sizeof(buf), "[FRAMESWAP] frame code OUT OF RANGE: code=%zu codes=%zu type=%d\n",
                    (size_t)f.code, codes_.size(), (int)f.type);
    } else {
      const Code &c = codes_[f.code];
      std::snprintf(buf, sizeof(buf),
                    "[FRAMESWAP] frame code=%zu type=%d pc=%zu instsBase=%p vs %p instsCount=%zu vs %zu\n",
                    (size_t)f.code, (int)f.type, (size_t)f.pc, (void *)f.instsBase, (void *)c.insts.data(),
                    (size_t)f.instsCount, c.insts.size());
    }
    CrashEmitStr(buf);
  }
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  EmitSweepLiveCrashTrace();
  memdbg::EmitRefRingTail();
  EmitVmFrameCrashTrace();
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::_Exit(139);
}

// Instruction flight-recorder dump: the calling thread's last 64 dispatched
// instructions as (coroId, pc, operand-stack depth, executor frame depth).
// Read at fault-containment sites to spot the suspend/resume boundary where a
// coroutine's operand stack grew an orphaned entry.
void VM::DumpFrameTrace(const char *site) {
  if (!FrameRecEnabled()) {
    return;
  }
  std::fprintf(stderr, "[FRAMEREC] site=%s (last 64, oldest first):\n", site);
  const size_t end = E().frameRecIdx_;
  const size_t start = end > 64 ? end - 64 : 0;
  for (size_t i = start; i < end; ++i) {
    const auto &r = E().frameRec_[i & (VMExec::kFrameRecSize - 1)];
    std::fprintf(stderr,
                 "[FRAMEREC] coro=%u pc=%u slotsDepth=%u frameDepth=%u inst=0x%08x code=%u worker=%u aux=%u/%u\n",
                 r.coroId, r.pc, r.slotsDepth, r.frameDepth, r.inst, r.code, r.worker, r.auxPc, r.auxCode);
  }
  std::fflush(stderr);
}

namespace memdbg {

void BustConstantDangle(uint32_t codeIdx, uint32_t constIdx, const void *str) {
  char buf[256];
  CrashDumpBegin("constant-pool dangle (LoadConst raw pointer not in the VM stable set)");
  std::snprintf(buf, sizeof(buf), "[CONSTDANGLE] code=%u const=%u str=%p (not VM-stabilized)\n", codeIdx, constIdx,
                str);
  CrashEmitStr(buf);
  {
    std::lock_guard<std::mutex> lock(memdbg::gConstAuditMutex);
    std::snprintf(buf, sizeof(buf), "[CONSTDANGLE] registered stable pointers: %zu\n", memdbg::gConstAuditSet.size());
    CrashEmitStr(buf);
  }
  lang::vm::DumpCurrentThreadFrameRec("const-dangle");
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  EmitSweepLiveCrashTrace();
  memdbg::EmitRefRingTail();
  EmitVmFrameCrashTrace();
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::_Exit(139);
}

}  // namespace memdbg

// Bytecode dump (AL_DUMP_CODE, once per process): every Code's instruction
// array as (pc, mnemonic, offset). Read alongside the AL_FRAME_REC dumps to
// map a failing resume pc back to the exact instruction.
void VM::DumpBytecode() {
  if (std::getenv("AL_DUMP_CODE") == nullptr) {
    return;
  }
  static std::atomic<bool> dumped{false};
  if (dumped.exchange(true, std::memory_order_relaxed)) {
    return;
  }
  for (size_t ci = 0; ci < codes_.size(); ++ci) {
    const Code &c = codes_[ci];
    if (c.insts.empty()) {
      continue;
    }
    std::fprintf(stderr, "=== code[%zu] name=%s type=%d insts=%zu\n", ci, c.name.c_str(), (int)c.type, c.insts.size());
    for (size_t i = 0; i < c.insts.size(); ++i) {
      const InstCall &ic = c.insts[i];
      const char *name = "?";
      switch (ic.inst) {
#define INSTRUCTION(I) \
  case Inst_##I:       \
    name = #I;         \
    break;
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION
        default:
          break;
      }
      std::fprintf(stderr, "  pc=%zu %s off=%lld\n", i, name, (long long)ic.offset);
    }
  }
  std::fflush(stderr);
}

void EmitSweepLiveCrashTrace() {
  char buf[160];
  const uint64_t end = gSweepLiveIdx.load(std::memory_order_relaxed);
  const uint64_t start = end > 16 ? end - 16 : 0;
  if (start == end) {
    lang::vm::CrashEmitStr("[CRASH] recent sweep-live frees: (none recorded)\n");
    return;
  }
  lang::vm::CrashEmitStr("[CRASH] recent sweep-live frees (unmarked + refcount>0, oldest first):\n");
  for (uint64_t i = start; i < end; ++i) {
    const SweepLiveRec &r = gSweepLiveRing[i & 15];
    char cls[16];
    uint64_t w0 = r.classNameWords[0].load(std::memory_order_relaxed);
    uint64_t w1 = r.classNameWords[1].load(std::memory_order_relaxed);
    std::memcpy(cls, &w0, sizeof(w0));
    std::memcpy(cls + sizeof(w0), &w1, sizeof(w1));
    cls[15] = '\0';
    std::snprintf(buf, sizeof(buf), "[CRASH]  sweep-live node=0x%016llx count=%llu cls=%s t=%lldms\n",
                  (unsigned long long)r.node.load(std::memory_order_relaxed),
                  (unsigned long long)r.count.load(std::memory_order_relaxed), cls,
                  (long long)r.steadyMs.load(std::memory_order_relaxed));
    lang::vm::CrashEmitStr(buf);
  }
}

// Full free-ring scan for one node (see crash_dump.h). Plain relaxed reads,
// signal-context safe like the other ring emitters.
void EmitVictimFreeHistory(uint64_t node) {
  char buf[160];
  const uint64_t end = gFreeRingIdx.load(std::memory_order_relaxed);
  const uint64_t start =
    end > sizeof(gFreeRing) / sizeof(gFreeRing[0]) ? end - sizeof(gFreeRing) / sizeof(gFreeRing[0]) : 0;
  if (start == end) {
    lang::vm::CrashEmitStr("[CRASH] victim free history: (ring empty)\n");
    return;
  }
  int matches = 0;
  for (uint64_t i = start; i < end; ++i) {
    const FreeRec &r = gFreeRing[i & 63];
    if (r.node.load(std::memory_order_relaxed) != node) {
      continue;
    }
    if (matches == 0) {
      lang::vm::CrashEmitStr("[CRASH] victim free history (full ring, oldest first):\n");
    }
    // Resolve the recorded code index to its source function name when the
    // crash happened inside a running VM: the (code, pc) stamp alone is only
    // half the attribution - "who freed it" must name the function to act on.
    VM *dumpVm = VM::CurrentForDump();
    const char *freeFn = nullptr;
    if (dumpVm != nullptr && r.hasFrame.load(std::memory_order_relaxed) != 0) {
      freeFn = dumpVm->CodeNameForDump(r.code.load(std::memory_order_relaxed));
    }
    if (freeFn != nullptr) {
      std::snprintf(buf, sizeof(buf),
                    "[CRASH]  victim free node=0x%016llx path=%s frame=%s code=%u pc=%zu fn=%s t=%lldms\n",
                    (unsigned long long)node, r.path.load(std::memory_order_relaxed) == 1 ? "sweep" : "rc",
                    r.hasFrame.load(std::memory_order_relaxed) != 0 ? "frame" : "native",
                    r.code.load(std::memory_order_relaxed), static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
                    freeFn, (long long)r.steadyMs.load(std::memory_order_relaxed));
    } else {
      std::snprintf(buf, sizeof(buf), "[CRASH]  victim free node=0x%016llx path=%s frame=%s code=%u pc=%zu t=%lldms\n",
                    (unsigned long long)node, r.path.load(std::memory_order_relaxed) == 1 ? "sweep" : "rc",
                    r.hasFrame.load(std::memory_order_relaxed) != 0 ? "frame" : "native",
                    r.code.load(std::memory_order_relaxed), static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
                    (long long)r.steadyMs.load(std::memory_order_relaxed));
    }
    lang::vm::CrashEmitStr(buf);
    ++matches;
  }
  if (matches == 0) {
    lang::vm::CrashEmitStr("[CRASH] victim free history: node not in the free ring (freed before the ring window)\n");
  }
}

void EmitGcRoundCrashTrace() {
  char buf[384];
  const uint64_t end = gGcRoundIdx.load(std::memory_order_relaxed);
  const uint64_t start = end > 32 ? end - 32 : 0;
  if (start == end) {
    lang::vm::CrashEmitStr("[CRASH] gc rounds: (none collected yet)\n");
  } else {
    lang::vm::CrashEmitStr("[CRASH] gc rounds (oldest first):\n");
    for (uint64_t i = start; i < end; ++i) {
      const GcRoundRec &r = gGcRounds[i & 31];
      std::snprintf(
        buf, sizeof(buf),
        "[CRASH]  seq=%llu t=%lldms kind=%s freed=%llu rc0=%llu rc>0=%llu graced=%llu kept=%llu ambig=%llu "
        "phases(roots=%lld mark=%lld sweep=%lld adj=%lld reap=%lld verify=%lld drain=%lld total=%lldms) "
        "sharedNodes=%llu pages=%llu\n",
        (unsigned long long)r.seq.load(std::memory_order_relaxed),
        (long long)r.steadyMs.load(std::memory_order_relaxed),
        r.kind.load(std::memory_order_relaxed) == 1 ? "drain" : "collect",
        (unsigned long long)r.freed.load(std::memory_order_relaxed),
        (unsigned long long)r.freedRcZero.load(std::memory_order_relaxed),
        (unsigned long long)r.freedRcPositive.load(std::memory_order_relaxed),
        (unsigned long long)r.gracedCount.load(std::memory_order_relaxed),
        (unsigned long long)r.keptAliveCount.load(std::memory_order_relaxed),
        (unsigned long long)r.verdictAmbiguous.load(std::memory_order_relaxed),
        (long long)r.rootsMs.load(std::memory_order_relaxed), (long long)r.markMs.load(std::memory_order_relaxed),
        (long long)r.sweepMs.load(std::memory_order_relaxed), (long long)r.adjustMs.load(std::memory_order_relaxed),
        (long long)r.reapMs.load(std::memory_order_relaxed), (long long)r.verifyMs.load(std::memory_order_relaxed),
        (long long)r.drainMs.load(std::memory_order_relaxed), (long long)r.totalMs.load(std::memory_order_relaxed),
        (unsigned long long)r.sharedNodes.load(std::memory_order_relaxed),
        (unsigned long long)r.pages.load(std::memory_order_relaxed));
      lang::vm::CrashEmitStr(buf);
    }
  }
  const uint64_t bustEnd = gSlabBustIdx.load(std::memory_order_relaxed);
  const uint64_t bustStart = bustEnd > 8 ? bustEnd - 8 : 0;
  if (bustStart == bustEnd) {
    lang::vm::CrashEmitStr("[CRASH] slab busts: none recorded\n");
  } else {
    lang::vm::CrashEmitStr("[CRASH] slab busts (integrity guards, oldest first):\n");
    for (uint64_t i = bustStart; i < bustEnd; ++i) {
      const SlabBustRec &r = gSlabBusts[i & 7];
      std::snprintf(buf, sizeof(buf), "[CRASH]  bust=%s bucket=%llu node=0x%016llx t=%lldms\n",
                    SlabBustName(r.kind.load(std::memory_order_relaxed)),
                    (unsigned long long)r.bucket.load(std::memory_order_relaxed),
                    (unsigned long long)r.node.load(std::memory_order_relaxed),
                    (long long)r.steadyMs.load(std::memory_order_relaxed));
      lang::vm::CrashEmitStr(buf);
    }
  }
  // Global recent-frees ring (oldest first, newest 16): where the busted
  // node's memory was released, cross-thread - the per-thread slab-op ring
  // only shows the faulting thread's own operations.
  const uint64_t freeEnd = gFreeRingIdx.load(std::memory_order_relaxed);
  const uint64_t freeStart = freeEnd > 16 ? freeEnd - 16 : 0;
  if (freeStart == freeEnd) {
    lang::vm::CrashEmitStr("[CRASH] recent frees: (none recorded)\n");
  } else {
    lang::vm::CrashEmitStr("[CRASH] recent frees (oldest first):\n");
    for (uint64_t i = freeStart; i < freeEnd; ++i) {
      const FreeRec &r = gFreeRing[i & 63];
      std::snprintf(buf, sizeof(buf), "[CRASH]  free node=0x%016llx path=%s frame=%s code=%u pc=%zu t=%lldms\n",
                    (unsigned long long)r.node.load(std::memory_order_relaxed),
                    r.path.load(std::memory_order_relaxed) == 1 ? "sweep" : "rc",
                    r.hasFrame.load(std::memory_order_relaxed) != 0 ? "frame" : "native",
                    r.code.load(std::memory_order_relaxed), static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
                    (long long)r.steadyMs.load(std::memory_order_relaxed));
      lang::vm::CrashEmitStr(buf);
    }
  }
}

void EmitCycleIslandCrashTrace() {
  char buf[256];
  // Cycle-island verdict ring (oldest first, newest 8): the trial-deletion
  // rounds' reclamation decisions with the per-namespace liveness math - a
  // wrongful reclamation of a live module graph is visible here directly.
  const uint64_t islEnd = gCycleIslandIdx.load(std::memory_order_relaxed);
  const uint64_t islStart = islEnd > 8 ? islEnd - 8 : 0;
  if (islStart == islEnd) {
    lang::vm::CrashEmitStr("[CRASH] cycle islands: (none reclaimed)\n");
    return;
  }
  // Both ring states share the "cycle islands:" prefix: the marker is an
  // ingest contract for dump consumers (the forensics self-sufficiency guard
  // greps it), so the header must not depend on whether the ring has content.
  lang::vm::CrashEmitStr("[CRASH] cycle islands: (oldest first)\n");
  for (uint64_t i = islStart; i < islEnd; ++i) {
    const CycleIslandRec &r = gCycleIslands[i & 7];
    std::snprintf(buf, sizeof(buf), "[CRASH]  island t=%lldms members=%llu verdict=%s namespaces=%llu\n",
                  (long long)r.steadyMs.load(std::memory_order_relaxed),
                  (unsigned long long)r.members.load(std::memory_order_relaxed),
                  r.freed.load(std::memory_order_relaxed) != 0 ? "FREED" : "dropped",
                  (unsigned long long)r.nsSeen.load(std::memory_order_relaxed));
    lang::vm::CrashEmitStr(buf);
    for (int k = 0; k < 3; ++k) {
      char name[41];
      for (int b = 0; b < 5; ++b) {
        uint64_t w = r.nsName[k][b].load(std::memory_order_relaxed);
        std::memcpy(name + b * 8, &w, 8);
      }
      name[40] = '\0';
      if (name[0] == '\0') {
        break;
      }
      std::snprintf(buf, sizeof(buf), "[CRASH]    ns '%s' rc=%lld internalIn=%lld claimed=%lld\n", name,
                    (long long)r.nsRc[k].load(std::memory_order_relaxed),
                    (long long)r.nsInternalIn[k].load(std::memory_order_relaxed),
                    (long long)r.nsClaimed[k].load(std::memory_order_relaxed));
      lang::vm::CrashEmitStr(buf);
    }
  }
}

namespace memdbg {

void RecordCycleIsland(int64_t steadyMs, uint64_t members, bool freed, const CycleIslandNs *nss, size_t nsCount) {
  const uint64_t seq = gCycleIslandIdx.fetch_add(1, std::memory_order_relaxed) + 1;
  CycleIslandRec &rec = gCycleIslands[(seq - 1) & 7];
  rec.steadyMs.store(steadyMs, std::memory_order_relaxed);
  rec.members.store(members, std::memory_order_relaxed);
  rec.freed.store(freed ? 1 : 0, std::memory_order_relaxed);
  size_t recorded = nss != nullptr ? nsCount : 0;
  rec.nsSeen.store(recorded, std::memory_order_relaxed);
  if (recorded > 3) {
    recorded = 3;
  }
  for (size_t k = 0; k < 3; ++k) {
    uint64_t zero[5] = {0, 0, 0, 0, 0};
    for (int b = 0; b < 5; ++b) {
      rec.nsName[k][b].store(zero[b], std::memory_order_relaxed);
    }
    rec.nsRc[k].store(0, std::memory_order_relaxed);
    rec.nsInternalIn[k].store(0, std::memory_order_relaxed);
    rec.nsClaimed[k].store(0, std::memory_order_relaxed);
  }
  for (size_t k = 0; k < recorded; ++k) {
    char nameBuf[40] = {0};
    const size_t len = std::strlen(nss[k].name);
    std::memcpy(nameBuf, nss[k].name, len < 40 ? len : 40);
    for (int b = 0; b < 5; ++b) {
      uint64_t w = 0;
      std::memcpy(&w, nameBuf + b * 8, 8);
      rec.nsName[k][b].store(w, std::memory_order_relaxed);
    }
    rec.nsRc[k].store(nss[k].rc, std::memory_order_relaxed);
    rec.nsInternalIn[k].store(nss[k].internalIn, std::memory_order_relaxed);
    rec.nsClaimed[k].store(nss[k].claimed != 0 ? 1 : 0, std::memory_order_relaxed);
  }
  rec.seq.store(seq, std::memory_order_relaxed);  // published last
}

void RecordGcRound(const GcRoundAccounting &acc, uint64_t sharedNodes, uint64_t pages) {
  // GC round ring: the crash dump replays the last 32 rounds so the
  // allocator's recent history (freed volume, shared-freelist residency,
  // page growth, phase split) is visible at the fault site, not only in
  // pre-crash logs.
  const uint64_t seq = gGcRoundIdx.fetch_add(1, std::memory_order_relaxed) + 1;
  GcRoundRec &rec = gGcRounds[(seq - 1) & 31];
  rec.steadyMs.store(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(),
    std::memory_order_relaxed);
  rec.kind.store(acc.kind, std::memory_order_relaxed);
  rec.freed.store(acc.freedTotal, std::memory_order_relaxed);
  rec.freedRcZero.store(acc.freedRcZero, std::memory_order_relaxed);
  rec.freedRcPositive.store(acc.freedRcPositive, std::memory_order_relaxed);
  rec.gracedCount.store(acc.gracedCount, std::memory_order_relaxed);
  rec.keptAliveCount.store(acc.keptAliveCount, std::memory_order_relaxed);
  rec.verdictAmbiguous.store(acc.verdictAmbiguous, std::memory_order_relaxed);
  rec.rootsMs.store(acc.rootsMs, std::memory_order_relaxed);
  rec.markMs.store(acc.markMs, std::memory_order_relaxed);
  rec.sweepMs.store(acc.sweepMs, std::memory_order_relaxed);
  rec.adjustMs.store(acc.adjustMs, std::memory_order_relaxed);
  rec.reapMs.store(acc.reapMs, std::memory_order_relaxed);
  rec.verifyMs.store(acc.verifyMs, std::memory_order_relaxed);
  rec.drainMs.store(acc.drainMs, std::memory_order_relaxed);
  rec.pruneMs.store(acc.pruneMs, std::memory_order_relaxed);
  rec.candidates.store(acc.candidates, std::memory_order_relaxed);
  rec.cycleVisited.store(acc.cycleVisited, std::memory_order_relaxed);
  rec.cycleIsland.store(acc.cycleIsland, std::memory_order_relaxed);
  rec.censusNamed.store(acc.censusNamed, std::memory_order_relaxed);
  rec.censusSaved.store(acc.censusSaved, std::memory_order_relaxed);
  rec.pinReleases.store(acc.pinReleases, std::memory_order_relaxed);
  rec.totalMs.store(acc.totalMs, std::memory_order_relaxed);
  rec.sharedNodes.store(sharedNodes, std::memory_order_relaxed);
  rec.pages.store(pages, std::memory_order_relaxed);
  rec.seq.store(seq, std::memory_order_relaxed);  // published last
}

void RecordFree(uint64_t node) {
  FreeRec &rec = gFreeRing[gFreeRingIdx.fetch_add(1, std::memory_order_relaxed) & 63];
  rec.steadyMs.store(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(),
    std::memory_order_relaxed);
  rec.path.store(tRecordFreePath, std::memory_order_relaxed);
  rec.hasFrame.store(tRecordFreeFrame.hasFrame ? 1 : 0, std::memory_order_relaxed);
  rec.code.store(tRecordFreeFrame.code, std::memory_order_relaxed);
  rec.pc.store(tRecordFreeFrame.pc, std::memory_order_relaxed);
  rec.node.store(node, std::memory_order_relaxed);  // published last
}

void SetRecordFreeFrame(uint32_t code, uint32_t pc, bool hasFrame) {
  tRecordFreeFrame.code = code;
  tRecordFreeFrame.pc = pc;
  tRecordFreeFrame.hasFrame = hasFrame;
}

void SetRecordFreePath(uint8_t path) { tRecordFreePath = path; }

void RecordSweepLive(uint64_t node, uint64_t count, const char *className) {
  SweepLiveRec &rec = gSweepLiveRing[gSweepLiveIdx.fetch_add(1, std::memory_order_relaxed) & 15];
  rec.steadyMs.store(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(),
    std::memory_order_relaxed);
  rec.count.store(count, std::memory_order_relaxed);
  uint64_t words[2] = {0, 0};
  if (className != nullptr) {
    char buf[16] = {};
    size_t i = 0;
    for (; i < 15 && className[i] != '\0'; ++i) {
      buf[i] = className[i];
    }
    buf[i] = '\0';
    std::memcpy(words, buf, sizeof(words));
  }
  rec.classNameWords[0].store(words[0], std::memory_order_relaxed);
  rec.classNameWords[1].store(words[1], std::memory_order_relaxed);
  rec.node.store(node, std::memory_order_relaxed);  // published last
}

// Native-site stamp (see memdbg.h): thread-local, nested guards restore the
// previous id on unwind. Declared before RecordRefOp (which reads it).
thread_local uint8_t tNativeRefSite{0};

// Slot-identity stamp for slot-driven ref ops (see memdbg.h SetRefSlotCtx).
thread_local const void *tRefSlotCtx{nullptr};

void SetRefSlotCtx(const void *slotAddr) { tRefSlotCtx = slotAddr; }

const void *TakeRefSlotCtx() {
  const void *s = tRefSlotCtx;
  tRefSlotCtx = nullptr;
  return s;
}

const void *PeekRefSlotCtx() { return tRefSlotCtx; }

// The ring index RecordRefOp wrote for this thread (thread-local: two ops on
// different threads never share an entry).
thread_local uint64_t tLastRefRingIdx{0};

void RecordRefRc(uint64_t rcAfter) {
  gRefRing[tLastRefRingIdx & (kRefRingSize - 1)].rcAfter.store(rcAfter, std::memory_order_relaxed);
}

uint8_t CurrentNativeRefSite() { return tNativeRefSite; }

void RecordRefOp(bool unref, uint64_t node) {
  // Capture the callers first thing: RA(0) is the immediate caller (GcRef /
  // SlotDestroySlow out-of-line bodies). The deeper frames (RA(1) sees
  // through those helpers to the function that actually copied/destroyed the
  // Slot) come from the unwinder, NOT from the frame-pointer chain: LTO
  // clones the ref helpers (.part/.lto_priv) and omits frame pointers on
  // Linux x86_64 -O3, so a RA(1)/RA(2) chain walk dereferences garbage -
  // SIGSEGV at the very first ref op of VM construction. backtrace() unwinds
  // via CFI and handles FP-less frames; REFREC is forensic state, so the
  // bounded unwind cost is acceptable (the same backtrace() the OVERUNREF
  // capture uses). The deep frames are best effort: a tail call between
  // frames drops them (anchor miss -> null), and the symbolizer renders
  // nulls as (unknown).
  //
  // MSVC only exposes the immediate return address (_ReturnAddress); the
  // deeper frames stay null there and the symbolizer renders them as
  // (unknown), same as its treatment of garbage addresses.
  //
  // -Wframe-address is promoted to error by -Werror in Release gcc/clang
  // builds, hence the local suppression.
#if defined(_MSC_VER)
  void *callerRa = _ReturnAddress();
  void *callerRa1 = nullptr;
  void *callerRa2 = nullptr;
#else
  void *callerRa = __builtin_return_address(0);
  void *callerRa1 = nullptr;
  void *callerRa2 = nullptr;
  {
    // frames[0] is the PC inside this function where backtrace was called;
    // frames[anchor] == callerRa (RA(0)) anchors the mapping, so the two
    // deeper entries are RA(1)/RA(2) regardless of any skipped frame before
    // the anchor. An anchor miss (unwinder skipped a tail-called frame)
    // degrades to RA(0)-only - never a crash, which is the property the old
    // chain walk lacked.
    void *bt[6] = {};
    const int btN = backtrace(bt, 6);
    int anchor = -1;
    for (int i = 0; i < btN; ++i) {
      if (bt[i] == callerRa) {
        anchor = i;
        break;
      }
    }
    if (anchor >= 0 && anchor + 2 < btN) {
      callerRa1 = bt[anchor + 1];
      callerRa2 = bt[anchor + 2];
    }
  }
#endif
  // Calling-frame identity via the same accessor the frame recorder's dump
  // uses (VM::CurrentThreadExec + the executor's top frame). Threads outside
  // a VM slice (native teardown, GC-only threads) record no frame; the
  // replay prints path/frame=native for those entries, plus the thread-local
  // native-site stamp when the caller wrapped itself in a site guard.
  uint32_t code = 0;
  uint32_t pc = 0;
  bool inFrame = false;
  VMExec *e = VM::CurrentThreadExec();
  // The depth bound check matters: park/DONE windows reset frameDepth_ and
  // frame_ together, but a stale depth (points past a shrunk frameStack_)
  // would make frame_ read the vector's poisoned capacity region.
  if (e != nullptr && e->frameDepth_ > 0 && static_cast<size_t>(e->frameDepth_) <= e->frameStack_.size() &&
      e->frame_ != nullptr) {
    code = static_cast<uint32_t>(e->frame_->code);
    pc = static_cast<uint32_t>(e->frame_->pc);
    inFrame = true;
  }
  const uint64_t ringIdx = gRefRingIdx.fetch_add(1, std::memory_order_relaxed);
  tLastRefRingIdx = ringIdx;
  RefRec &rec = gRefRing[ringIdx & (kRefRingSize - 1)];
  rec.rcAfter.store(UINT64_MAX, std::memory_order_relaxed);  // "not yet published"
  rec.steadyMs.store(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(),
    std::memory_order_relaxed);
  rec.unref.store(unref ? 1 : 0, std::memory_order_relaxed);
  rec.hasFrame.store(inFrame ? 1 : 0, std::memory_order_relaxed);
  rec.code.store(code, std::memory_order_relaxed);
  rec.pc.store(pc, std::memory_order_relaxed);
  rec.nativeSite.store(inFrame ? 0 : tNativeRefSite, std::memory_order_relaxed);
  rec.slot.store(reinterpret_cast<uint64_t>(PeekRefSlotCtx()), std::memory_order_relaxed);
  rec.caller.store(reinterpret_cast<uint64_t>(callerRa), std::memory_order_relaxed);
  rec.caller2.store(reinterpret_cast<uint64_t>(callerRa1), std::memory_order_relaxed);
  rec.caller3.store(reinterpret_cast<uint64_t>(callerRa2), std::memory_order_relaxed);
  rec.node.store(node, std::memory_order_relaxed);  // published last
  RecordNodeOp(unref, node, reinterpret_cast<uint64_t>(callerRa), reinterpret_cast<uint64_t>(callerRa1),
               rec.steadyMs.load(std::memory_order_relaxed), reinterpret_cast<uint64_t>(callerRa2));
  if (RefNodeTraceOn()) {
    TraceRefNodeOp(unref, node, callerRa, callerRa1, callerRa2, inFrame ? 0 : tNativeRefSite, code, pc, inFrame);
  }
}

// Per-op node tracer (see memdbg.h): prints [REFNODE] for every ref op on a
// node whose class name contains the AL_REFNODE_TRACE substring. The refcount
// read is the PRE-op value (the trace runs beside RecordRefOp, before the
// owning fetch_add/fetch_sub) - enough to order ops and spot the unmatched
// site when combined with the RA histogram.
void TraceRefNodeOp(bool unref, uint64_t node, void *ra0, void *ra1, void *ra2, uint32_t site, uint32_t code,
                    uint32_t pc, bool inFrame) {
  static const char *substr = [] {
    const char *v = std::getenv("AL_REFNODE_TRACE");
    if (v == nullptr || v[0] == '\0') {
      return static_cast<const char *>(nullptr);
    }
#if defined(__APPLE__)
    // One-time module map: the RA chains of ref ops frequently land in native
    // module dylibs (their slides differ from the main image's), and without
    // the per-module bases the symbolization guesses the wrong file.
    for (uint32_t i = 0; i < _dyld_image_count(); ++i) {
      const char *name = _dyld_get_image_name(i);
      if (name != nullptr && std::strstr(name, "output/") != nullptr) {
        std::fprintf(stderr, "[REFNODE] module %s base=%llx slide=%llx\n", name,
                     (unsigned long long)(_dyld_get_image_header(i) != nullptr
                                            ? reinterpret_cast<uint64_t>(_dyld_get_image_header(i))
                                            : 0),
                     (unsigned long long)_dyld_get_image_vmaddr_slide(i));
      }
    }
#endif
    return v;
  }();
  if (substr == nullptr || node == 0) {
    return;
  }
  const auto *h = reinterpret_cast<const GcHeader *>(node);
  const char *cls = "?";
  const int type = static_cast<int>(h->type);
  if (type == static_cast<int>(GcType_Object)) {
    cls = reinterpret_cast<const Object *>(node)->className.c_str();
  } else if (type == static_cast<int>(GcType_List)) {
    cls = "List";
  } else if (type == static_cast<int>(GcType_Dict)) {
    cls = "Dict";
  } else if (type == static_cast<int>(GcType_Set)) {
    cls = "Set";
  } else if (type == static_cast<int>(GcType_HeapFrame)) {
    cls = "HeapFrame";
  } else if (type == static_cast<int>(GcType_Iterator)) {
    cls = "Iterator";
  } else if (type == static_cast<int>(GcType_String)) {
    cls = "String";
  } else if (type == static_cast<int>(GcType_Bytes)) {
    cls = "Bytes";
  }
  if (std::strcmp(cls, "?") == 0 || std::strstr(cls, substr) == nullptr) {
    return;
  }
  std::fprintf(stderr, "[REFNODE] op=%c node=%p rc=%d ra=%llx/%llx/%llx site=%u frame=%u/%u slot=%p\n",
               unref ? 'U' : 'R', reinterpret_cast<const void *>(node), h->refcount.load(std::memory_order_relaxed),
               (unsigned long long)(reinterpret_cast<uint64_t>(ra0) & 0xFFFFFFFFFFFFULL),
               (unsigned long long)(reinterpret_cast<uint64_t>(ra1) & 0xFFFFFFFFFFFFULL),
               (unsigned long long)(reinterpret_cast<uint64_t>(ra2) & 0xFFFFFFFFFFFFULL), site, code, pc,
               PeekRefSlotCtx());
  // Frameless refs are the refbalance family's smoking gun (in-frame copies
  // pair up cleanly). Capture the full native backtrace for the first ones -
  // the RA chain is unreliable past RA1 (tail calls), the real stack is not.
  // POSIX only: MSVC has no backtrace() and its CaptureStackBackTrace needs
  // a different include set - the AL_REFNODE_TRACE capture stays off there.
#if !defined(_MSC_VER)
  static thread_local uint32_t btBudget = 200000;
  if (btBudget > 0) {
    --btBudget;
    void *frames[12] = {0};
    const int n = ::backtrace(frames, 12);
    if (n > 0) {
      std::fprintf(stderr, "[REFNODE-BT] op=%c node=%p rc=%d\n", unref ? 'U' : 'R',
                   reinterpret_cast<const void *>(node), h->refcount.load(std::memory_order_relaxed));
      for (int i = 1; i < n && i < 12; ++i) {
        std::fprintf(stderr, "  bt[%d]=%llx\n", i,
                     (unsigned long long)(reinterpret_cast<uint64_t>(frames[i]) & 0xFFFFFFFFFFFFULL));
      }
    }
  }
#endif
}

NativeRefSiteGuard::NativeRefSiteGuard(NativeRefSite site) : prev_(tNativeRefSite) {
  tNativeRefSite = static_cast<uint8_t>(site);
}

NativeRefSiteGuard::~NativeRefSiteGuard() { tNativeRefSite = prev_; }

// Refcount balance report (AL_REF_BALANCE_REPORT, see the main.cc call
// site): every ledger node whose ref and unref op counts diverge, with the
// GcHeader's type read defensively (the node may have been freed and reused
// since its last op - the header read can race a concurrent free; a torn
// type byte costs a mislabeled row at worst). Hot nodes (>= 100 ops) with
// ANY imbalance carry a lost reference: the invariant the refbalance churn
// test asserts.
void DumpRefBalanceReport() {
  char buf[192];
#if defined(__APPLE__)
  std::fprintf(stderr, "[REFBALANCE] image slide: 0x%llx\n", (unsigned long long)_dyld_get_image_vmaddr_slide(0));
#endif
  uint32_t hotNodes = 0;
  uint32_t imbalanced = 0;
  for (size_t i = 0; i < kNodeRecSize; ++i) {
    NodeRefRec &rec = gNodeRecs[i];
    const uint64_t node = rec.node.load(std::memory_order_relaxed);
    if (node == 0) {
      continue;
    }
    const uint32_t refs = rec.refOps.load(std::memory_order_relaxed);
    const uint32_t unrefs = rec.unrefOps.load(std::memory_order_relaxed);
    // AL_REF_BALANCE_COLD=1 (forensic): include cold nodes - the rc=1
    // orphan hunt needs every node whose ref/unref counts diverge, not just
    // high-traffic ones. Default keeps the 100-op floor (exit-time holders
    // legitimately skew cold nodes).
    static const bool coldOn = std::getenv("AL_REF_BALANCE_COLD") != nullptr;
    if (refs < (coldOn ? 1u : 100u)) {
      continue;
    }
    ++hotNodes;
    if (refs == unrefs) {
      continue;
    }
    // Interned strings are pool-owned: their creation ref is written by the
    // pool without a recorded GcRef, and the pool/registry teardown unrefs
    // them without a matching recorded op - the ledger shows a permanent
    // delta=-1 artifact that says nothing about mutator balance. The rc
    // accounting invariant only applies to mutator-managed nodes.
    if (IsInterned(reinterpret_cast<const GcHeader *>(node))) {
      continue;
    }
    ++imbalanced;
    const char *cls = "?";
    int type = -1;
    {
      const auto *h = reinterpret_cast<const GcHeader *>(node);
      type = static_cast<int>(h->type);
      if (type == static_cast<int>(GcType_Object)) {
        cls = reinterpret_cast<const Object *>(node)->className.c_str();
      } else if (type == static_cast<int>(GcType_List)) {
        cls = "List";
      } else if (type == static_cast<int>(GcType_Dict)) {
        cls = "Dict";
      } else if (type == static_cast<int>(GcType_Set)) {
        cls = "Set";
      } else if (type == static_cast<int>(GcType_HeapFrame)) {
        cls = "HeapFrame";
      } else if (type == static_cast<int>(GcType_Iterator)) {
        cls = "Iterator";
      } else if (type == static_cast<int>(GcType_String)) {
        cls = "String";
      } else if (type == static_cast<int>(GcType_Bytes)) {
        cls = "Bytes";
      }
    }
    const int delta = static_cast<int>(refs) - static_cast<int>(unrefs);
    // Small positive residuals on long-lived VM objects (module namespaces,
    // the script frame) are teardown bookkeeping: their last pins (import
    // bindings, the module-cache pin) release during ~VM wholesale teardown,
    // after this report. They are printed as notes, not findings - a real
    // lost reference on a churn node accumulates per iteration and grows
    // far past this band (the channel delta=366 face). Over-releases
    // (delta <= 0) always stay findings: they are the premature-free family.
    const char *tag = (delta > 0 && delta <= 3) ? "[REFBALANCE-NOTE]" : "[REFBALANCE]";
    std::snprintf(buf, sizeof(buf),
                  "%s node=%p type=%d cls=%s refOps=%u unrefOps=%u delta=%d lastRef=%llx/%llx "
                  "lastUnref=%llx/%llx\n",
                  tag, reinterpret_cast<void *>(node), type, cls, refs, unrefs, delta,
                  (unsigned long long)(rec.lastRefCaller.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL),
                  (unsigned long long)(rec.lastRefCaller2.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL),
                  (unsigned long long)(rec.lastUnrefCaller.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL),
                  (unsigned long long)(rec.lastUnrefCaller2.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL));
    std::fputs(buf, stderr);
    if (tag[11] == ']') {  // finding rows carry the over-unref site
      const uint64_t ou1 = rec.firstOverUnrefCaller.load(std::memory_order_relaxed);
      if (ou1 != 0) {
        std::snprintf(
          buf, sizeof(buf), "[REFBALANCE]   over-unref first at %llx/%llx/%llx\n",
          (unsigned long long)(ou1 & 0xFFFFFFFFFFFFULL),
          (unsigned long long)(rec.firstOverUnrefCaller2.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL),
          (unsigned long long)(rec.firstOverUnrefCaller3.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL));
        std::fputs(buf, stderr);
      }
    }
    // AL_REF_BALANCE_COLD forensics: scan the global ring for this node's
    // last recorded REF op and print its VM frame (code, pc) - the leaking
    // +1's ALang statement. The ring is the only surface that carries the
    // frame context; the per-node table keeps caller addresses only.
    if (coldOn) {
      // Full op history for the diverging node, oldest first: the unpaired
      // +1 names the leaking site, the paired ops show the lifecycle.
      const size_t ringCap = kRefRingSize;
      const uint64_t head = gRefRingIdx.load(std::memory_order_relaxed);
      for (uint64_t fwd = ringCap; fwd > 0; --fwd) {
        const RefRec &rr = gRefRing[(head - fwd) & (ringCap - 1)];
        if (rr.node.load(std::memory_order_relaxed) != node) {
          continue;
        }
        const uint64_t rcAfter = rr.rcAfter.load(std::memory_order_relaxed);
        if (rr.hasFrame.load(std::memory_order_relaxed) != 0) {
          std::snprintf(
            buf, sizeof(buf), "[REFBALANCE]   op %s rc=%llu frame code=%u pc=%u slot=%llx caller=%llx/%llx\n",
            rr.unref.load(std::memory_order_relaxed) != 0 ? "-1" : "+1",
            rcAfter == UINT64_MAX ? 0ULL : (unsigned long long)rcAfter, rr.code.load(std::memory_order_relaxed),
            rr.pc.load(std::memory_order_relaxed), (unsigned long long)rr.slot.load(std::memory_order_relaxed),
            (unsigned long long)(rr.caller.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL),
            (unsigned long long)(rr.caller2.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL));
        } else {
          std::snprintf(buf, sizeof(buf), "[REFBALANCE]   op %s rc=%llu frameless site=%u caller=%llx/%llx\n",
                        rr.unref.load(std::memory_order_relaxed) != 0 ? "-1" : "+1",
                        rcAfter == UINT64_MAX ? 0ULL : (unsigned long long)rcAfter,
                        rr.nativeSite.load(std::memory_order_relaxed),
                        (unsigned long long)(rr.caller.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL),
                        (unsigned long long)(rr.caller2.load(std::memory_order_relaxed) & 0xFFFFFFFFFFFFULL));
        }
        std::fputs(buf, stderr);
      }
    }
  }
  // Debug: the top-5 by refOps (temporarily unconditional) to verify the
  // ledger population.
  {
    uint64_t topNode[5] = {0, 0, 0, 0, 0};
    uint32_t topRefs[5] = {0, 0, 0, 0, 0};
    uint32_t totalEntries = 0;
    for (size_t i = 0; i < kNodeRecSize; ++i) {
      NodeRefRec &rec = gNodeRecs[i];
      const uint64_t node = rec.node.load(std::memory_order_relaxed);
      if (node == 0) {
        continue;
      }
      ++totalEntries;
      const uint32_t refs = rec.refOps.load(std::memory_order_relaxed);
      for (int k = 0; k < 5; ++k) {
        if (refs > topRefs[k]) {
          for (int k2 = 4; k2 > k; --k2) {
            topNode[k2] = topNode[k2 - 1];
            topRefs[k2] = topRefs[k2 - 1];
          }
          topNode[k] = node;
          topRefs[k] = refs;
          break;
        }
      }
    }
    std::fprintf(stderr, "[REFBALANCE] summary: hot=%u imbalanced=%u entries=%u top=[%llu/%u %llu/%u %llu/%u]\n",
                 hotNodes, imbalanced, totalEntries, (unsigned long long)topNode[0], topRefs[0],
                 (unsigned long long)topNode[1], topRefs[1], (unsigned long long)topNode[2], topRefs[2]);
  }
}

// Full-ring scan for one node (see memdbg.h): every recorded ref/unref of the
// dead-object victim, oldest first, so the bust names the site that released
// the last pin. Plain relaxed reads, signal-context safe like the other ring
// emitters.
void EmitVictimRefHistory(uint64_t node) {
  char buf[160];
  const uint64_t end = gRefRingIdx.load(std::memory_order_relaxed);
  const uint64_t start = end > kRefRingSize ? end - kRefRingSize : 0;
  if (start == end) {
    CrashEmitStr("[CRASH] victim ref history: (ring empty)\n");
    return;
  }
  int matches = 0;
  for (uint64_t i = start; i < end; ++i) {
    const RefRec &r = gRefRing[i & (kRefRingSize - 1)];
    if (r.node.load(std::memory_order_relaxed) != node) {
      continue;
    }
    if (matches == 0) {
      CrashEmitStr("[CRASH] victim ref history (full ring, oldest first):\n");
    }
    const bool frame = r.hasFrame.load(std::memory_order_relaxed) != 0;
    if (frame) {
      std::snprintf(buf, sizeof(buf), "[REFREC] %s node=%p slot=%p rc=%llu path/frame=frame code=%u pc=%zu t=%llums\n",
                    r.unref.load(std::memory_order_relaxed) != 0 ? "unref" : "ref", reinterpret_cast<void *>(node),
                    reinterpret_cast<void *>(r.slot.load(std::memory_order_relaxed)),
                    (unsigned long long)r.rcAfter.load(std::memory_order_relaxed),
                    r.code.load(std::memory_order_relaxed), static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
                    (unsigned long long)r.steadyMs.load(std::memory_order_relaxed));
    } else {
      std::snprintf(
        buf, sizeof(buf),
        "[REFREC] %s node=%p slot=%p rc=%llu path/frame=native site=%u caller=0x%011llx/0x%011llx/0x%011llx "
        "code=%u pc=%zu t=%llums\n",
        r.unref.load(std::memory_order_relaxed) != 0 ? "unref" : "ref", reinterpret_cast<void *>(node),
        reinterpret_cast<void *>(r.slot.load(std::memory_order_relaxed)),
        (unsigned long long)r.rcAfter.load(std::memory_order_relaxed),
        static_cast<unsigned>(r.nativeSite.load(std::memory_order_relaxed)),
        (unsigned long long)(r.caller.load(std::memory_order_relaxed)),
        (unsigned long long)(r.caller2.load(std::memory_order_relaxed)),
        (unsigned long long)(r.caller3.load(std::memory_order_relaxed)), r.code.load(std::memory_order_relaxed),
        static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
        (unsigned long long)r.steadyMs.load(std::memory_order_relaxed));
    }
    CrashEmitStr(buf);
    ++matches;
  }
  if (matches == 0) {
    CrashEmitStr("[CRASH] victim ref history: node not in the ref ring (window exhausted)\n");
  }
  // Per-node last-op table: ALWAYS emitted (not just on ring miss) - the
  // global ring rolls over in milliseconds under churn, and the ledger's
  // refOps/unrefOps counts plus the last callers expose a ref imbalance even
  // when the per-op window is gone.
  {
    size_t slot = (node * 0x9E3779B97F4A7C15ull >> 47) & (kNodeRecSize - 1);
    for (size_t probe = 0; probe < 16; ++probe) {
      NodeRefRec &rec = gNodeRecs[(slot + probe) & (kNodeRecSize - 1)];
      if (rec.node.load(std::memory_order_relaxed) != node) {
        continue;
      }
      std::snprintf(buf, sizeof(buf),
                    "[CRASH] victim node-op summary: refOps=%u lastRef caller=0x%011llx/0x%011llx t=%lldms | "
                    "unrefOps=%u lastUnref caller=0x%011llx/0x%011llx t=%lldms\n",
                    rec.refOps.load(std::memory_order_relaxed),
                    (unsigned long long)(rec.lastRefCaller.load(std::memory_order_relaxed)),
                    (unsigned long long)(rec.lastRefCaller2.load(std::memory_order_relaxed)),
                    (long long)rec.lastRefMs.load(std::memory_order_relaxed),
                    rec.unrefOps.load(std::memory_order_relaxed),
                    (unsigned long long)(rec.lastUnrefCaller.load(std::memory_order_relaxed)),
                    (unsigned long long)(rec.lastUnrefCaller2.load(std::memory_order_relaxed)),
                    (long long)rec.lastUnrefMs.load(std::memory_order_relaxed));
      CrashEmitStr(buf);
      return;
    }
    CrashEmitStr("[CRASH] victim node-op summary: node not in the table (evicted or recording off)\n");
  }
}

// Tail dump for generic crashes (SIGSEGV/abort paths): the last 64 ref ops
// across all nodes. A wild-pointer face of the ref-imbalance family has no
// victim identity (the faulting value is garbage), so the node-scoped replay
// never fires - the tail still shows which native site released what last.
void EmitRefRingTail() {
  char buf[192];
  const uint64_t end = gRefRingIdx.load(std::memory_order_relaxed);
  const uint64_t start = end > 64 ? end - 64 : 0;
  if (start == end) {
    CrashEmitStr("[CRASH] ref ring tail: (ring empty)\n");
    return;
  }
  CrashEmitStr(RefRecOn() ? "[CRASH] ref recording: on\n"
                          : "[CRASH] ref recording: OFF (AL_REF_REC unset at first call)\n");
  CrashEmitStr("[CRASH] ref ring tail (last 64, oldest first):\n");
  for (uint64_t i = start; i < end; ++i) {
    const RefRec &r = gRefRing[i & (kRefRingSize - 1)];
    const uint64_t node = r.node.load(std::memory_order_relaxed);
    if (node == 0) {
      continue;  // slot not yet written
    }
    const bool frame = r.hasFrame.load(std::memory_order_relaxed) != 0;
    if (frame) {
      std::snprintf(buf, sizeof(buf), "[REFREC] %s node=%p slot=%p rc=%llu path/frame=frame code=%u pc=%zu t=%llums\n",
                    r.unref.load(std::memory_order_relaxed) != 0 ? "unref" : "ref", reinterpret_cast<void *>(node),
                    reinterpret_cast<void *>(r.slot.load(std::memory_order_relaxed)),
                    (unsigned long long)r.rcAfter.load(std::memory_order_relaxed),
                    r.code.load(std::memory_order_relaxed), static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
                    (unsigned long long)r.steadyMs.load(std::memory_order_relaxed));
    } else {
      std::snprintf(
        buf, sizeof(buf),
        "[REFREC] %s node=%p slot=%p rc=%llu path/frame=native site=%u caller=0x%011llx/0x%011llx/0x%011llx "
        "code=%u pc=%zu t=%llums\n",
        r.unref.load(std::memory_order_relaxed) != 0 ? "unref" : "ref", reinterpret_cast<void *>(node),
        reinterpret_cast<void *>(r.slot.load(std::memory_order_relaxed)),
        (unsigned long long)r.rcAfter.load(std::memory_order_relaxed),
        static_cast<unsigned>(r.nativeSite.load(std::memory_order_relaxed)),
        (unsigned long long)(r.caller.load(std::memory_order_relaxed)),
        (unsigned long long)(r.caller2.load(std::memory_order_relaxed)),
        (unsigned long long)(r.caller3.load(std::memory_order_relaxed)), r.code.load(std::memory_order_relaxed),
        static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
        (unsigned long long)r.steadyMs.load(std::memory_order_relaxed));
    }
    CrashEmitStr(buf);
  }
}

#if defined(LANG_ASAN_ACTIVE)
// ASan death hook (poisoned-read attribution): a use-after-poison abort
// inside the interpreter dies through the ASan report handler BEFORE the VM
// crash path runs, so the per-ref ring was never dumped and the freed node's
// last holder stayed unattributed. Registered at static init, no startup
// wiring elsewhere. The body sticks to the crash-emit discipline: static
// rings, plain relaxed reads, no allocation, no locks, gated behind the same
// AL_REF_REC bool that feeds the ring (silent when recording is off).
void DumpRefRingTailForAsanDeath() {
  char buf[160];
  // Free-ring tail first: RecordFree fills this ring whenever AL_MEM_DEBUG is
  // on (independent of AL_REF_REC), and its entries carry the path plus the
  // destroying-frame stamp - exactly what an ASan-death abort needs to name
  // when and where the victim's memory was released.
  if (MemDebugOn()) {
    std::fprintf(stderr, "[ASANDEATH] free ring tail (last 64, oldest first):\n");
    const uint64_t freeEnd = gFreeRingIdx.load(std::memory_order_relaxed);
    const uint64_t freeStart = freeEnd > 64 ? freeEnd - 64 : 0;
    for (uint64_t i = freeStart; i < freeEnd; ++i) {
      const FreeRec &r = gFreeRing[i & 63];
      if (r.node.load(std::memory_order_relaxed) == 0) {
        continue;  // slot not yet written (fewer records than the tail window)
      }
      std::snprintf(buf, sizeof(buf), "[ASANDEATH] free node=0x%016llx path=%s frame=%s code=%u pc=%zu t=%lldms\n",
                    (unsigned long long)r.node.load(std::memory_order_relaxed),
                    r.path.load(std::memory_order_relaxed) == 1 ? "sweep" : "rc",
                    r.hasFrame.load(std::memory_order_relaxed) != 0 ? "frame" : "native",
                    r.code.load(std::memory_order_relaxed), static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
                    (long long)r.steadyMs.load(std::memory_order_relaxed));
      std::fprintf(stderr, "%s", buf);
    }
  }
  if (!RefRecOn()) {
    return;
  }
  std::fprintf(stderr, "[ASANDEATH] ref ring tail (last 64, oldest first):\n");
  const uint64_t end = gRefRingIdx.load(std::memory_order_relaxed);
  const uint64_t start = end > 64 ? end - 64 : 0;
  for (uint64_t i = start; i < end; ++i) {
    const RefRec &r = gRefRing[i & (kRefRingSize - 1)];
    const uint64_t node = r.node.load(std::memory_order_relaxed);
    if (node == 0) {
      continue;  // slot not yet written (fewer records than the tail window)
    }
    const bool frame = r.hasFrame.load(std::memory_order_relaxed) != 0;
    if (frame) {
      std::snprintf(buf, sizeof(buf), "[REFREC] %s node=%p slot=%p rc=%llu path/frame=frame code=%u pc=%zu t=%llums\n",
                    r.unref.load(std::memory_order_relaxed) != 0 ? "unref" : "ref", reinterpret_cast<void *>(node),
                    reinterpret_cast<void *>(r.slot.load(std::memory_order_relaxed)),
                    (unsigned long long)r.rcAfter.load(std::memory_order_relaxed),
                    r.code.load(std::memory_order_relaxed), static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
                    (unsigned long long)r.steadyMs.load(std::memory_order_relaxed));
    } else {
      std::snprintf(
        buf, sizeof(buf),
        "[REFREC] %s node=%p slot=%p rc=%llu path/frame=native site=%u caller=0x%011llx/0x%011llx/0x%011llx "
        "code=%u pc=%zu t=%llums\n",
        r.unref.load(std::memory_order_relaxed) != 0 ? "unref" : "ref", reinterpret_cast<void *>(node),
        reinterpret_cast<void *>(r.slot.load(std::memory_order_relaxed)),
        (unsigned long long)r.rcAfter.load(std::memory_order_relaxed),
        static_cast<unsigned>(r.nativeSite.load(std::memory_order_relaxed)),
        (unsigned long long)(r.caller.load(std::memory_order_relaxed)),
        (unsigned long long)(r.caller2.load(std::memory_order_relaxed)),
        (unsigned long long)(r.caller3.load(std::memory_order_relaxed)), r.code.load(std::memory_order_relaxed),
        static_cast<size_t>(r.pc.load(std::memory_order_relaxed)),
        (unsigned long long)r.steadyMs.load(std::memory_order_relaxed));
    }
    std::fprintf(stderr, "%s", buf);
  }
  DumpCurrentThreadFrameRec("asandeath");
  std::fflush(stderr);
}

// Death-callback registrar: ASan invokes the hook once, on the faulting
// thread, right before the report aborts the process.
struct AsanDeathHookRegistrar {
  AsanDeathHookRegistrar() { __asan_set_death_callback(&DumpRefRingTailForAsanDeath); }
};
const AsanDeathHookRegistrar gAsanDeathHookRegistrar;
#endif  // LANG_ASAN_ACTIVE

}  // namespace memdbg

}  // namespace vm
}  // namespace lang
