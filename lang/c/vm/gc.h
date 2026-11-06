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

#include "vm/gc_weak.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if !defined(_WIN32)
#include <pthread.h>
#include <sys/mman.h>
#endif
#include "common/tsan_annotate.h"
#include "common/utf8.h"
#include "vm/crash_dump.h"
#include "vm/memdbg.h"
#ifdef __linux__
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace lang {
namespace vm {

class GcCollector;
struct CallableExt;
class VM;  // Forward declaration (defined in vm.h)

// Minimal thread identity for slab diagnostics (GetTidStr lives behind
// coro_internal.h, which cannot be included from here).
inline unsigned long long SlabDiagTid() {
#ifdef _WIN32
  return 0;
#else
  // pthread_t is an opaque pointer type on Apple platforms but an unsigned
  // long integer on Linux, so neither cast family fits both: go numeric on
  // integer pthread_t platforms and reinterpret on pointer ones.
#if defined(__APPLE__)
  return reinterpret_cast<unsigned long long>(pthread_self());
#else
  return static_cast<unsigned long long>(pthread_self());
#endif
#endif
}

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
  // Mark bit: written by the barrier collector (ClearAllMarks / mark walk /
  // sweep clear, all barrier-thread) and by GcNew on the allocating thread
  // before the object is published to the all-objects list. Atomic because
  // the registering thread's store and a concurrent barrier walk's plain
  // read of a neighboring header are otherwise an unsynchronized pair the
  // race detector flags (TSan race family, gc ref-op audits); relaxed
  // ordering suffices - the register mutex provides the publication edge
  // for the list itself, and the mark bit is only ever advisory here.
  std::atomic<bool> marked;
  // Sweep grace (bits 0..30): rounds an unmarked object with a live refcount
  // already survived. Such an object is either an RC cycle (collected once
  // the grace expires) or held by C++ memory the root walk cannot trace
  // (freeing it under that holder is the premature-sweep UAF family). Bit 31
  // doubles as the round-active destroy claim: GcUnref sets it (relaxed)
  // before the owning fetch_sub whenever a barrier GC round is in flight -
  // the destroy that reaches zero is deferred into EndSweep, and the sweep
  // walk skips rc==0 objects whose destroy another thread already claimed.
  // The fetch_sub's acq_rel release publishes the claim to a walk that
  // acquires rc==0. Atomic because the claim writer runs on arbitrary
  // threads while the sweep (single barrier thread) counts the low bits.
  std::atomic<uint32_t> sweepGrace{0};
  GcHeader *prev;
  GcHeader *next;
};

static constexpr int kInternedFlag = 0x40000000;
// GcHeader::sweepGrace bit 31: a barrier-round destroy claim (see GcUnref).
static constexpr uint32_t kDestroyDeferredFlag = 0x80000000u;
// Mask of the FULL-mode grace counter bits. The counter occupies bits 0..1
// ONLY (values 0..2 - the grace branch stops incrementing at 2): the old
// encoding let the counter borrow the whole low half of the word, and the
// keep stamp (the value 100 = 0x64) then set kPendingPinFlag (0x20) as a
// side effect. A data child stamped that way carried a phantom pending-pin
// bit: its wrapper's death defer hit the dedup early-return, never queued a
// release entry, and the deferred pin unit wedged the child's refcount at 1
// forever while the verdict loop silently skipped the stamped object every
// round (the FULL-gate grace accumulation: ~38k stuck Lists in the
// nested-container churn scenario).
static constexpr uint32_t kSweepGraceCounterMask = 0x00000003u;
// Keep-alive stamp for grace-expired objects the island verdict proved alive
// (a marked holder, or a holder-less node whose reference lives in C++
// memory). A dedicated flag bit ABOVE every other sweepGrace flag so that
// stamping can never synthesise a pending-pin / pending-registration /
// candidate bit, and so the stamp's own check cannot be fooled by flag
// combinations. The proof does not expire: only the rc path frees the
// object, the round its real holder releases it.
static constexpr uint32_t kSweepKeepFlag = 0x00000100u;
// Cycle-collector mode reuses the sweepGrace word for per-round node state
// (the 2-round grace counter is a mark-sweep concept and unused there):
// bits 0..1 = trial-deletion color (0 white / 1 grey / 2 black),
// bit 2 = birth pin (newborn net, see GcNew), bit 3 = temp-root pin.
static constexpr uint32_t kColorMask = 0x00000003u;
static constexpr uint32_t kColorGrey = 0x00000001u;
static constexpr uint32_t kColorBlack = 0x00000002u;
static constexpr uint32_t kBirthPinFlag = 0x00000004u;
static constexpr uint32_t kTempRootPinFlag = 0x00000008u;
// sweepGrace bit 4: the header is in the candidate buffer (dedup key and
// round-time liveness filter - FreeObject clears it, so an entry whose
// object died before the round is recognized and skipped).
static constexpr uint32_t kCandidateFlag = 0x00000010u;
// sweepGrace bit 5: the header has a pending deferred data-child release
// (DeferDataChildRelease). Same liveness-filter discipline as the candidate
// flag: FreeObject clears it, so a drain entry whose object was collected
// by the same round's sweep/verdict is recognized and skipped instead of
// unrefing freed memory.
static constexpr uint32_t kPendingPinFlag = 0x00000020u;
// sweepGrace bit 6: the header's all-objects registration is PARKED in
// pendingRegistrations_ (allocated mid-sweep, spliced at EndSweep) - its
// prev/next are NOT yet list links (stale slab memory). FreeObject checks
// this before the unlink: a parked object freed before its splice must skip
// the unlink (null/garbage prev would fault at +0x18) and let EndSweep's
// splice skip it too; EndSweep clears the flag for entries it actually
// splices so later frees unlink normally.
static constexpr uint32_t kPendingRegFlag = 0x00000040u;
// sweepGrace bit 7: the object is a MODULE NAMESPACE (source import, entry
// script, native module). Namespaces live for the whole VM lifetime and are
// the roots of the module graphs - the trial-deletion collector must treat
// them as structural anchors exactly like interned strings: never buffered
// as candidates, never visited into the scanned subgraph, never islanded.
// The historical liveness anchors ("moduleCache_ and GC tracing") only cover
// CACHED imports - pairCount>0 imports and namespaces whose only real refs
// sit inside GC nodes (frames, other namespaces' attrs) were collectable,
// and one wrong verdict reclaimed the whole import graph (the 748-object
// island wave: live UAFs at attr loads and declares after a cycle round).
static constexpr uint32_t kModuleNsFlag = 0x00000080u;
// sweepGrace bit 9: the header is CONDEMNED - its last refcount unit was
// released and the destroy cascade owns it. Set synchronously in the
// destroy path before the weak-registry clear, and at FreeObject for the
// collector-driven frees (island members, sweep victims) whose refcount is
// still positive. The weak upgrade checks it under the target's shard lock:
// a condemned target never hands out a unit. Cleared by FreeObject's flag
// cleanup so a recycled slot does not inherit the bit.
static constexpr uint32_t kWeakDyingFlag = 0x00000200u;
// sweepGrace bit 10: the header has (or once had) at least one weak
// referer. Set at Attach, never cleared while alive - a stale bit costs one
// empty registry lookup on the death path. Lets FreeObject skip the shard
// lock entirely for objects nobody ever weak-referenced.
static constexpr uint32_t kWeakReferedBit = 0x00000400u;
// Registered-object stamp: RegisterObject writes this into the GcHeader
// padding byte at offset 9 (between `marked` and `sweepGrace` - the canary
// remnants observed there prove nothing else touches it on live objects).
// The AL_MARK_VERIFY push check rejects mark pushes of memory that never was
// a registered object: a raw SlabAlloc container buffer pushed as a "header"
// gets its marked=true write landed on the buffer's second slot, corrupting
// a live slot payload (the +1 misaligned-pointer crash family), and a freed
// slot's canary paint overwrites the stamp, catching stale pushes too.
inline constexpr uint8_t kRegisteredStamp = 0x5A;
// Candidate-entry generation: lives in the GcHeader padding at offsets
// 10..11 (between `marked` and `sweepGrace`; placement-new preserves it).
// FreeObject bumps it on every free, so a candidate entry carrying
// generation G can only still name the SAME object while its slot was never
// freed. The cycle round compares entry generation vs header generation to
// retire entries whose object was eagerly un-pinned and freed (see
// GcUnrefImpl's candidate-pin floor): the registered stamp alone cannot
// detect a freed-then-REUSED slot - the free-site canary exists only in
// forensic builds and a re-registered occupant re-stamps 0x5A.
inline uint16_t CandidateGenOf(const GcHeader *h) {
  uint16_t gen;
  std::memcpy(&gen, reinterpret_cast<const uint8_t *>(h) + 10, sizeof(gen));
  return gen;
}

inline bool IsInterned(const GcHeader *h) {
  return h != nullptr && (h->refcount.load(std::memory_order_relaxed) & kInternedFlag) != 0;
}

inline void SetInterned(GcHeader *h) {
  if (h != nullptr) {
    h->refcount.fetch_or(kInternedFlag, std::memory_order_relaxed);
  }
}

// ========== GcRef / GcUnref ==========

// Collector mode selector, fixed at process start (AL_GC_MODE). Literal
// values are primary; the numeric aliases 0/1/2 mirror the AL_VM_WATCHDOG
// on/1 precedent.
//
//   rc (default, alias 0) - pure refcounting. Candidate capture and both
//     collectors are off; every requested round runs as a drain-only round
//     (newborn prune + allocator drains). RC is the reclamation main path
//     and the newborn net (birth pin + prune) still saves abandoned
//     half-built temporaries. A refcount-positive island is retained until
//     exit - the AL_GC_STATS report/preserve/strict diagnostics surface it
//     instead of reclaiming it.
//   cycle (alias 1) - production cycle collector. RC stays the main path;
//     the collector runs candidate capture + trial deletion and reclaims
//     refcount-positive islands only (gc_cycle.cc).
//   full (alias 2) - the forensic global mark-sweep (gc_full.cc). The
//     mem_suite leak verdicts pin this mode: everything reachable from the
//     roots survives and everything else is reclaimed, so the RSS-slope /
//     live-floor verdicts measure true application retention.
//
// The newborn net and the temp-root pins gate on "not full" rather than
// "cycle": they belong to the RC reclamation path (an abandoned newborn
// would otherwise never die), while the candidate buffer and the trial
// deletion are collector machinery. Unknown values fail fast - a silently
// mis-selected collector invalidates every memory verdict a session
// produces.
enum class GcMode { kRc, kCycle, kFull };

inline GcMode GcCollectorMode() {
  static const GcMode mode = [] {
    const char *v = std::getenv("AL_GC_MODE");
    if (v == nullptr || v[0] == '\0') {
      return GcMode::kRc;
    }
    if (std::strcmp(v, "rc") == 0 || std::strcmp(v, "0") == 0) {
      return GcMode::kRc;
    }
    if (std::strcmp(v, "cycle") == 0 || std::strcmp(v, "1") == 0) {
      return GcMode::kCycle;
    }
    if (std::strcmp(v, "full") == 0 || std::strcmp(v, "2") == 0) {
      return GcMode::kFull;
    }
    std::fprintf(stderr, "alang: AL_GC_MODE='%s' is not one of rc|cycle|full (aliases 0|1|2)\n", v);
    std::abort();
  }();
  return mode;
}

// Dead-object ref probe: defined after GcCollector (needs the slab). The
// early-declared inline keeps the GcRef hot path a single cached-bool branch
// in forensics builds and nothing in release.
inline void GcRefDeadProbe(GcHeader *h);
// Implemented after GcCollector (needs the singleton for the destroy path);
// forward-declared so the collector's own pin helpers can call it.
inline void GcUnrefImpl(GcHeader *h, bool trackCandidate);
inline void GcUnrefNoCandidate(GcHeader *h);
// Newborn-net first-reference release (see GcRef): out-of-line in gc.cc
// (GcRef sits before the GcCollector definition). Erases the registry entry
// and releases the birth pin's refcount unit under the registry mutex.
void GcReleaseNewbornPin(GcHeader *h);

inline void GcRef(GcHeader *h) {
  if (h != nullptr) {
    // Dead-object guard (forensic builds): mirrors the unref-side probe. A
    // Slot copy/retain reaching a freed slot fetch_adds the freelist linkage
    // at offset 0 - the allocator chain corrupts silently and every later
    // allocation from that chain faults in unrelated code. Bust immediately
    // with the full attribution chain instead: the ref ring already recorded
    // this op (slot stamp + rc trajectory), the live backtrace names the
    // copying site.
    GcRefDeadProbe(h);
    // Per-ref history hook (AL_REF_REC): recorded immediately before the
    // fetch_add so the bust replay's timestamps order the ref with the
    // count change it produced. The resulting count is stored in the entry
    // (rcAfter) so the replay shows the refcount trajectory directly.
    if (memdbg::RefRecOn()) {
      memdbg::RecordRefOp(false, reinterpret_cast<uint64_t>(h));
    }
    const uint64_t after = h->refcount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (memdbg::RefRecOn()) {
      memdbg::RecordRefRc(after);
    }
    // Newborn-net first-reference signal (rc and cycle modes): every object
    // is born
    // holding ONE collector-owned pin (the birth pin, part of its refcount)
    // and a registry entry. The registry entry keeps a raw pointer, so it
    // MUST NOT outlive the object - and it would, if the entry stayed after
    // the object's death (the prune then dereferences a freed header: the
    // ASan-proven use-after-poison in PruneNewborns, and worse, a prune
    // running against a REUSED slot drops a random live object's refcount -
    // the premature-free family). The pin's refcount unit is exclusively the
    // prune's: the mutator never unrefs it. Instead the first real reference
    // records the pointer in a released-batch, and the prune (a) drops
    // batch-named entries WITHOUT dereferencing them, (b) releases the pin's
    // unit for referenced entries so normal RC reclamation resumes. Between
    // the first ref and the next prune the object carries the extra pin
    // unit; garbage from that window is reclaimed by the prune itself
    // (release drops rc to its real count, freeing unreferenced objects).
    // Gated on kBirthPinFlag: the flag is set exactly while the pin unit is
    // outstanding, so an after==2 bump on a pin-free object (any second
    // reference created on a live single-ref object - operand-stack pushes,
    // argument passing) skips the registry mutex + erase probe entirely.
    // A cleared flag on a registered ABANDONED newborn (the prune's leak-until-
    // teardown branch clears the flag but keeps the entry) delays that late
    // first reference's pin release to the next prune's referenced-newborn
    // branch - over-retention only, never a missed release: the prune's
    // erase+release consumes the pin exactly once.
    if (after == 2 && GcCollectorMode() != GcMode::kFull &&
        (h->sweepGrace.load(std::memory_order_relaxed) & kBirthPinFlag) != 0) {
      GcReleaseNewbornPin(h);
    }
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

// ========== GcCollector ==========

class GcCollector {
 public:
  // Retired-buffer (deferred slab free) volume that requests a drain-only
  // safepoint round: the deferred list drains only at a collection quorum,
  // and string-payload/container churn retires buffers without any GcNew
  // (in-place appends realloc through SlabAlloc directly), so without this
  // bypass an allocation-heavy window ratchets RSS linearly with the
  // allocation rate between coalesced rounds. Drain-only rounds are cheap
  // (no mark/sweep), so the cap is intentionally low.
  static constexpr size_t kDeferredBytesPressureCap = 64u * 1024u * 1024u;
  // Floor interval between guarded-region round requests (the collector-side
  // throttle that keeps VM::HandleGcThreshold's mutex off the allocation hot
  // path; the VM request path re-coalesces on top of this).
  static constexpr int64_t kGcRequestIntervalFloorMs = 100;
  // Timestamp of the last guarded-region round request (steady-clock ms):
  // collector-side throttle for OnAlloc's guarded trip, see above.
  std::atomic<int64_t> lastDeferredRequestMs_{0};

  // Volume-driven round request from the slab's deferred-free path (see
  // kDeferredBytesPressureCap). No-op before Run() binds vm_. Out-of-line:
  // VM is incomplete here.
  void RequestDeferredPressureRound();

  static GcCollector &instance() {
    // Deliberately leaked: the collector must outlive every embedder-side
    // owner (apy's DALangPy singleton etc.). A function-local static is
    // destroyed at module unload BEFORE those owners tear their VMs down,
    // and any later GcNew/FreeObject then locks a destroyed registerMutex_
    // ("mutex lock failed: Invalid argument" at interpreter exit).
    static GcCollector *gc = new GcCollector();
    return *gc;
  }

  // Collector mode, fixed at process start from the environment (see the
  // GcCollectorMode contract at the top of this header):
  //   - rc (default): RC is the only reclamation path; every requested
  //     round degrades to the drain-only body (newborn prune + allocator
  //     drains) and islands are retained until exit.
  //   - cycle: RC is the reclamation main path; the GC runs a trial-deletion
  //     cycle collector over candidate objects only (gc_cycle.cc).
  //   - full: the forensic global mark-sweep (gc_full.cc) - the mem_suite
  //     leak-verdict mode.
  static GcMode Mode() { return GcCollectorMode(); }
  // Host-teardown gate: set once the last VM starts destructing. From that
  // point the heap is being torn down wholesale - candidate buffering, the
  // newborn registry and TLS-batched detaches must bypass their thread-local
  // batches, whose destructors may already have run by the time ~VM's slot
  // releases fire (the exit()-window crash class).
  void SetEmbedTeardown() { embedTeardown_.store(true, std::memory_order_release); }
  bool EmbedTeardown() const { return embedTeardown_.load(std::memory_order_acquire); }

  // Move the calling thread's deferred-batch residue into pendingDataReleases_
  // (runs at every drain and at worker-loop exit). Public: the worker-loop
  // exit path flushes its own batch before the thread terminates.
  void FlushThreadDataReleaseBatch();

  // Publish a freshly allocated object onto the all-objects list.
  // The mutex keeps list splices atomic once GcNew may run on multiple
  // scheduler threads. During a barrier GC round the publication is parked
  // in pendingRegistrations_ instead: the round's walks traverse the list
  // raw, so a concurrent splice would corrupt the traversal; parked objects
  // carry marked=true (the GcNew guard) and are invisible to the round by
  // construction. EndSweep publishes them while the barrier still holds.
  void RegisterObject(GcHeader *obj) {
    // Registered stamp (see kRegisteredStamp): written before the pending
    // branch so mid-sweep parkers carry it too.
    *(reinterpret_cast<uint8_t *>(obj) + 9) = kRegisteredStamp;
    liveCount_.fetch_add(1, std::memory_order_relaxed);
    if (sweeping_.load(std::memory_order_acquire)) {
      // Parked registration: the object is NOT on the all-objects list yet
      // (EndSweep splices it) - mark it so a same-round destroy (deferred
      // into EndSweep's drain) skips the unlink, and the splice skips
      // entries that died before publication.
      obj->sweepGrace.fetch_or(kPendingRegFlag, std::memory_order_relaxed);
      std::lock_guard<std::mutex> lock(pendingRegMutex_);
      pendingRegistrations_.push_back(obj);
      return;
    }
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

  // Number of objects on the all-objects list. Maintained incrementally by
  // RegisterObject (+1) and FreeObject (-1) - every list member is registered
  // exactly once and freed exactly once, so the counter is exact without a
  // mutex walk. Diagnostic (the ASan ALLOC_TRACE leak signal keys on live
  // growth, not reserved-page ratchet).
  size_t LiveObjectCount() { return static_cast<size_t>(liveCount_.load(std::memory_order_relaxed)); }

  // Reset every object's mark bit to false at the start of the mark phase so
  // objects marked=true by GcNew don't bypass tracing. Under registerMutex_:
  // an inline destroy (a claim race landing just before BeginSweep) unlinks
  // under the same mutex, so the mark walk cannot traverse a node being
  // unlinked and destroyed.
  void ClearAllMarks() {
    std::lock_guard<std::mutex> lock(registerMutex_);
    for (GcHeader *c = sentinel_.next; c != &sentinel_; c = c->next) {
      c->marked.store(false, std::memory_order_relaxed);
    }
  }

  // Walk every object still on the all-objects list. Forensic use only (the
  // sweep-live island scan): one call is a full heap pass. During SweepPhase
  // the island scan must ALSO walk sweepScanExtra_ (the current toFree set):
  // victims are unlinked before the scan runs, so an island held together by
  // other victims (pair list -> event chains) looks EXTERNAL without them.
  template <typename F>
  void ForEachHeapObject(F fn) {
    for (GcHeader *c = sentinel_.next; c != &sentinel_; c = c->next) {
      fn(c);
    }
    if (sweepScanExtra_ != nullptr) {
      for (GcHeader *c : *sweepScanExtra_) {
        fn(c);
      }
    }
  }

  // Set by SweepPhase around victim collection so the island scan sees the
  // full candidate set (live objects + this round's victims). Null outside
  // the sweep.
  std::vector<GcHeader *> *sweepScanExtra_{nullptr};

  // RC-free-held probe (forensic, AL_RC_FREE_HELD=1): FreeObject runs
  // VM::ScanExecFramesForPtr on dying objects while the budget lasts; the
  // budget refills per sweep so the probe cannot grind a churn-heavy free
  // path. On by default in forensics capture sessions only.
  bool rcFreeHeldProbeOn_{[] {
    const char *v = std::getenv("AL_RC_FREE_HELD");
    return v != nullptr && *v != '\0' && *v != '0';
  }()};
  int rcFreeHeldBudget_{0};

  // Weak-registry probe (forensic, AL_RAWHOLDER_PROBE=1): FreeObject runs
  // VM::ScanWeakRegistriesForPtr on dying objects while the budget lasts.
  // Every C++ registry that holds a GC object by RAW pointer (stdout/stdin
  // park lists, scheduler queues, sync payloads, native module cache, the
  // native-held handout registry) is checked at the moment the RC path
  // decides the object is dead - a hit names the exact holder whose mark
  // roots kept it alive in the sweeping collector but whose reference the
  // refcount path never saw (the premature-free family that blocks the
  // cycle-collector default flip). try_lock per registry: a destroy running
  // INSIDE a registry critical section (prune/detach paths) must skip
  // instead of self-deadlocking on the non-recursive mutex.
  bool weakHolderProbeOn_{[] {
    const char *v = std::getenv("AL_RAWHOLDER_PROBE");
    return v != nullptr && *v != '\0' && *v != '0';
  }()};
  int weakHolderProbeBudget_{256};

  // Declared here, defined in gc.cc (needs full type definitions)
  void FreeObject(GcHeader *obj);
  void Collect();
  // Drain-only safepoint round: retired container buffers and trapped pages
  // return to circulation without any mark/sweep. Runs at the same barrier
  // (the deferred-free contract needs a quiesced heap) but skips every heap
  // walk - allocator churn must not demand full collections.
  void DrainOnlyRound();

  // ==================== FULL mark-sweep only (gc_full.cc) ====================
  // Everything in this section is the forensic collector (AL_GC_MODE=full):
  // global-root marking, the all-objects sweep with grace/verdict, and the
  // mark-phase crash forensics. The production round path (cycle collector)
  // and the RC destroy path never call any of it.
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
  // Mark-phase corruption forensics: when a fatal signal lands mid-mark (the
  // stale-referenced-object crash family), emit the trail ring of recently
  // processed mark-stack objects plus the pending frontier. The trail's most
  // recent entry is the object whose processing faulted; the entries before
  // it name the parent chain that reached the dead object. No-op outside a
  // mark drain.
  void DumpMarkTrailIfActive();
  void MarkProcessOne(GcHeader *obj);
  // ================== end FULL mark-sweep only (gc_full.cc) ==================

  // Shared by the RC destroy path and the forensic sweep: release every GC
  // child the object's slots own (GcUnref + slot clear), and drop any keep
  // stamp its rc-0 data structs still carry.
  void UnrefChildSlots(GcHeader *obj);

  // Capture the calling VM frame (code index + pc) into the memdbg free
  // records; called from the GcUnref destroy branch before the free cascade.
  void NoteRcDestroyFrame();
  void ClearChildSlots(GcHeader *obj);
  void DecRefChildStrings(GcHeader *obj);
  void CallFinalizer(GcHeader *obj);
  // Orphan side of the grace lockstep: the parent's child-clearing paths null
  // the data-struct fields; drop the keep stamp so the orphaned struct
  // collects on the next sweep instead of leaking forever.
  static void ResetDataChildGrace(GcHeader *child);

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
  static thread_local std::vector<GcHeader *> t_deferredTempRoots;
  static int DisableDepth() { return t_gcDisableCount; }
  // Instruction-scoped temp root: roots `h` for the mark and defers the
  // removal to the next instruction boundary (DrainDeferredTempRoots, called
  // by the dispatch loop). For values whose journey from a C++ helper to the
  // operand stack spans a possible safepoint arrival - a return pair built
  // inside an intrinsic is held only by invisible C++ locals in that window,
  // and a mark running there graded it sweep-live (the dead-object family).
  // Not exception-safe by itself: the drain runs unconditionally at every
  // instruction boundary, so a throw simply keeps the root until the loop's
  // next dispatch.
  void DeferTempRootRelease(GcHeader *h);
  void DrainDeferredTempRoots();
  void DisableGC() { ++t_gcDisableCount; }
  void EnableGC();  // Defined in gc.cc (needs full VM type)

  // Temporary GC roots: an object created in C++ but not yet reachable from
  // VM roots (stack/frames/modules) can be registered here so GcMarkRoots
  // traces it during a sweep that fires while the C++ code is mid-operation.
  // This replaces a full GcGuard for the list/set/dict intrinsics: the object
  // is rooted the moment it exists, so GC may run freely (and collect orphaned
  // containers) instead of being deferred for the whole intrinsic body.
  //
  // The registry is SHARED across threads (mutex-protected), not thread_local:
  // a safepoint-barrier collection runs on whichever executor arrives last
  // (or claims the quorum handoff), so a registration made by the thread that
  // is parked mid-callback (e.g. a sorted() key comparator arriving through
  // the nested dispatch loop) must be visible to the collecting thread. With
  // a thread_local registry the collector saw only its own list, the parked
  // thread's rooted temporaries looked unreachable and were swept under it
  // (use-after-poison on the sort result). GcMarkRoots reads the registry via
  // SnapshotTempRoots(); all ALang-executing threads are parked at the barrier
  // while the collection runs, so the snapshot is stable for the whole round.
  void AddTempRoot(GcHeader *h) {
    // rc and cycle modes: pin every rooted object (balanced pair with
    // RemoveTempRoot). A temp-rooted half-built container may safepoint
    // (sorted() key comparator, nested callbacks) - without the pin the
    // barrier prune would treat its birth-pin-only newborn as abandoned and
    // destroy it under the still-running creator. FULL mode is unchanged:
    // there the registry is a mark-root snapshot and marked=true already
    // covers newborns.
    if (GcCollectorMode() != GcMode::kFull && h != nullptr) {
      GcRef(h);
    }
    std::lock_guard<std::mutex> lock(tempRootsMutex_);
    tempRoots_.push_back(h);
  }
  std::vector<GcHeader *> SnapshotTempRoots() {
    std::lock_guard<std::mutex> lock(tempRootsMutex_);
    return tempRoots_;
  }
  // Registry size for diagnostics ([CENSUSDBG]/[GCSTATS]): the temp-root
  // registry pins every registered object (cycle mode), so an accumulating
  // registry is a live-floor ratchet - the census names exactly its members.
  size_t TempRootsSize() {
    std::lock_guard<std::mutex> lock(tempRootsMutex_);
    return tempRoots_.size();
  }
  // Whether the candidate buffer still holds queued entries (the scheduler's
  // continuation-request gate after a sliced round). Lock-free read of the
  // pending counter - the epilogue calls this under the scheduler mutex, so
  // an accessor that took candidateMutex_ would be a lock-ordering hazard.
  bool HasQueuedCandidates();
  // Whether the queued-candidate backlog crossed kCycleBacklogPressure (the
  // arrival gate's pacing bypass). Lock-free for the same reason.
  bool BacklogOverPressure();
  // Reclamation census: RC-driven destroys (the eager zero path, the
  // candidate-pin floor claim, the round-deferred drain) counted for the
  // round trace's rcFreed figure; the cycle island's freedTotal is the
  // counterpart numerator. Together they measure how much reclamation
  // actually flows through the cycle collector versus plain RC. Public
  // because the inline GcUnrefImpl free function notes every RC death.
  std::atomic<uint64_t> rcDeathCount_{0};
  uint64_t rcDeathEmitted_{0};  // EmitStatsTrace only (register mutex held)
  void NoteRcDeath() { rcDeathCount_.fetch_add(1, std::memory_order_relaxed); }
  void RemoveTempRoot(GcHeader *h) {
    if (GcCollectorMode() != GcMode::kFull && h != nullptr) {
      // No-candidate: dropping the collector's own pin is bookkeeping, not a
      // mutator decrement. The unref may drive rc to zero (an abandoned
      // newborn whose birth pin the first-ref ticket already released) - the
      // destroy then runs on the thread removing the root, which is the
      // normal RC path.
      GcUnrefNoCandidate(h);
    }
    std::lock_guard<std::mutex> lock(tempRootsMutex_);
    for (size_t i = tempRoots_.size(); i > 0; --i) {
      if (tempRoots_[i - 1] == h) {
        tempRoots_.erase(tempRoots_.begin() + (i - 1));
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
  // Root-walk timing handover from the scheduler's collection body (the only
  // site that wraps GcMarkRoots); consumed by Collect's round accounting.
  void SetRootsMs(int64_t ms) { pendingRootsMs_.store(ms, std::memory_order_relaxed); }
  // Newborn registry (cycle mode): GcNew registers every birth here; the
  // barrier prune releases pins of referenced newborns and keeps truly
  // abandoned ones (leak until teardown). Thread-local batches splice into
  // the global deque.
  void RegisterNewborn(GcHeader *h);
  // First-reference release (see GcRef): erases the registry entry and
  // releases the birth pin's refcount unit in one critical section. Public
  // so the free-function hot path (GcReleaseNewbornPin) can reach it.
  void ReleaseNewbornPin(GcHeader *h);
  // Cycle-candidate capture (purple buffer): called from GcUnrefImpl BEFORE
  // the decrement, while the caller still holds the reference it is about to
  // release - the screen, flag, pin and enqueue cannot race a concurrent
  // destroy/free of the object. Thread-local batches splice into the global
  // deque; volume past the cap requests a round.
  void BufferCandidate(GcHeader *h);
  // Barrier prune: release birth pins of referenced newborns (reclaiming
  // referenced-then-dropped objects through the normal rc path), keep
  // never-referenced ones until teardown. Every deque entry's object is
  // alive by construction (the pin's refcount unit is prune-exclusive);
  // batch-named entries are dropped by pointer match without deref. Runs
  // inside the sweeping gate (BeginSweep..EndSweep).
  void PruneNewborns();
  // The production cycle round: newborn prune + trial deletion over the
  // candidate buffer + island reclamation. Defined in gc_cycle.cc.
  void CycleRound();
  // Round-local scan state for cycle rounds, reused across rounds: an
  // open-addressing flat table replaces the per-round unordered_map (a node
  // allocation plus rehash churn per visited object dominated the round's
  // cost) and the child arena replaces the per-node children vectors.
  //
  // Deliberately NO GcHeader change, and the header stays off-limits for
  // round state: the 32-byte layout is load-bearing forensics - the
  // registered stamp byte (offset 9) backs the AL_MARK_VERIFY push check,
  // the candidate generation (offsets 10..11) is the ONLY defense against
  // the freed-then-reused slot ABA (re-checked against the live header
  // every round entry validation), and raw-offset probes read the header
  // qwords directly - so the header can neither be extended nor have any
  // of its bytes dual-purposed. If round state ever needs to live in the
  // header, sweepGrace bits 9..30 (free above the flags, below the
  // destroy-claim bit 31) are the only compliant carrier; a slot-index memo
  // placed there is deliberately NOT built - the table indirection below
  // measured fast enough once every per-edge probe was restructured away.
  struct CycleSlot {
    GcHeader *h = nullptr;    // nullptr = empty bucket
    int32_t rc = 0;           // refcount snapshot at visit (pin-adjusted)
    int32_t internalIn = 0;   // edges counted as internal
    uint32_t childStart = 0;  // cycleChildren_ range [childStart, +childCount)
    uint32_t childCount = 0;
    uint32_t entryCount = 0;  // snapshot entries naming this node (diagnostic)
    uint32_t usedPos = 0;  // insertion ordinal in cycleUsed_ (stable: growth rebuilds that vector in insertion order)
    bool alive = false;
    bool claimed = false;
  };
  std::vector<CycleSlot> cycleTable_;
  // Occupied table indices in EMPLACE (insertion) order - the stable handle
  // for post-visit access. Table growth rehashes buckets (any CycleSlot
  // reference or bucket index dangles across an emplace), but a slot's
  // position here never changes and the slot carries that position
  // (usedPos), so {cycleTable_[cycleUsed_[usedPos]]} addresses a node at
  // any time without a probe.
  std::vector<uint32_t> cycleUsed_;
  // Counted-edge arena: per-node contiguous runs of usedPos ordinals (one
  // entry per internal edge, in visit order) - half the footprint of a
  // pointer arena and probe-free for the propagation fixpoint.
  std::vector<uint32_t> cycleChildren_;
  // Drop all round state: reset the occupied buckets (or grow the table when
  // wantEntries exceeds the previous high-water mark) and clear the arena.
  void CycleTableReset(size_t wantEntries);
  // Probe-and-insert; grows (rehash) when the 0.7 load factor is exceeded.
  // *fresh (when non-null) reports whether a new slot was created - the
  // merged form replaces the find-then-emplace double probe per visit.
  CycleSlot &CycleSlotEmplace(GcHeader *h, bool *fresh = nullptr);
  void GrowCycleTable();
  static size_t CycleHash(GcHeader *h);
  // Deferred data-child pin releases (see Object::SetDataChild): SetDataChild
  // detaches push the outgoing child here; every safepoint round drains the
  // list barrier-quiesced (GcUnrefNoCandidate - bookkeeping, not a mutator
  // decrement). Borrows over the child's entries buffers stay valid until
  // the drain, matching the orphan-sweep lifetime model the sweep always
  // provided.
  void DeferDataChildRelease(GcHeader *h);
  void DrainPendingDataReleases();
  // True when the pending list or the calling thread's TLS batch still holds
  // deferred data-child releases (nested structures cascade one level per
  // drain - the ledger report loops on this until the books are closed).
  bool HasPendingDataReleases();
  // Mutex-consistent size of the deferred data-child release queue (the
  // barrier-request pressure signal; see HandleGcThreshold's bypass) - true
  // once the volume passes the drain-request cap.
  bool PendingDataReleasePressure();
  // Splice this thread's newborn batch into the collector-side pending list
  // (called at safepoint arrivals and thread exits; the barrier prune
  // classifies the spliced entries).
  void FlushNewbornBatch();
  void SetThreshold(int threshold) {
    gcThreshold_ = threshold;
    fixedMode_ = true;  // SetThreshold forces fixed-threshold mode
  }
  int threshold() const { return gcThreshold_; }
  int allocCount() const { return allocCount_.load(std::memory_order_relaxed); }
  // Collector progress tick: monotone counter bumped every ~1024 objects
  // through the mark drain and the sweep walks/frees (see the member
  // comment). The sysmon watchdog reads it while a collection is in flight.
  uint64_t CollectProgress() const { return collectProgress_.load(std::memory_order_relaxed); }

  SlabAllocator &slab() { return slab_; }
  size_t PageCount() const { return slab_.PageCount(); }
  // Receiver-sanity probe for dispatch-site guards - see
  // SlabAllocator::AddrPlausible for the span argument.
  bool ObjectAddrPlausible(const void *p) const { return slab_.AddrPlausiblePublic(p); }

#ifdef ALANG_GC_DEBUG
  void DumpDiagnostics() const;  // defined in memdbg.cc
#endif

  // Sampling dump for the AL_GC_STATS leak probe: one "[GCSTATS]" stderr
  // line with live object counts per GcType plus the GC heap's OS footprint
  // (slab pages + live malloc-fallback bytes). Defined in gc.cc.
  void EmitStatsTrace();
  // Shared gate for the stats sampling (memdbg forensics on + AL_GC_STATS
  // set); used by Collect and the cycle round.
  static bool GcStatsOn();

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
    // The slab's verify walk ticks the collector's progress counter: the
    // sysmon collect-budget logic keys on counter movement, and a long
    // verify window is honest progress, not a wedge.
    slab_.SetProgressTick(&collectProgress_);
    InitThreshold();
  }

  void InitThreshold() {
    // Default: adaptive mode with growth factor 2.0
    growthFactor_ = 2.0;
    gcThreshold_ = 100000;  // Initial threshold (same as the fixed default)
    fixedMode_ = false;
    // If AL_GC_THRESHOLD is set, use fixed-threshold mode. Non-throwing
    // parsing: this runs inside the collector's one-time init, where an
    // escaping exception would terminate the process at first GC use.
    const char *env = std::getenv("AL_GC_THRESHOLD");
    if (env != nullptr && env[0] != '\0') {
      char *end = nullptr;
      const long long parsed = std::strtoll(env, &end, 10);
      if (end != env && *end == '\0') {
        gcThreshold_ = static_cast<size_t>(parsed);
        fixedMode_ = true;
      } else {
        std::fprintf(stderr, "[gc] invalid AL_GC_THRESHOLD '%s', ignoring\n", env);
      }
    }
    // If AL_GC_GROWTH is set, override growth factor (adaptive mode)
    const char *growthEnv = std::getenv("AL_GC_GROWTH");
    if (growthEnv != nullptr && growthEnv[0] != '\0') {
      char *end = nullptr;
      const double parsed = std::strtod(growthEnv, &end);
      if (end != growthEnv && *end == '\0') {
        growthFactor_ = parsed;
      } else {
        std::fprintf(stderr, "[gc] invalid AL_GC_GROWTH '%s', ignoring\n", growthEnv);
      }
    }
    // Adaptive-mode cap on the per-round allocation budget. liveCount x
    // growthFactor lets a sustained burst accumulate garbage proportional
    // to the live set every round: a large buffer rebuild (live ~3M
    // objects) ratchets the heap to multi-GB and the round's sweep then
    // stalls the VM thread past the watchdog. The cap bounds the garbage
    // per round; AL_GC_MAX_THRESHOLD overrides it (fixed mode via
    // AL_GC_THRESHOLD is unaffected).
    gcMaxThreshold_ = 4000000;
    const char *maxEnv = std::getenv("AL_GC_MAX_THRESHOLD");
    if (maxEnv != nullptr && maxEnv[0] != '\0') {
      char *end = nullptr;
      const long long parsed = std::strtoll(maxEnv, &end, 10);
      if (end != maxEnv && *end == '\0') {
        gcMaxThreshold_ = static_cast<size_t>(parsed);
      } else {
        std::fprintf(stderr, "[gc] invalid AL_GC_MAX_THRESHOLD '%s', ignoring\n", maxEnv);
      }
    }
  }

  void AdjustThreshold();

  GcHeader sentinel_;
  SlabAllocator slab_;
  VM *vm_{nullptr};
  // GC deferral lives on the executing thread (see the DisableGC comment
  // above); temp roots are shared - see the AddTempRoot comment.
  static thread_local int t_gcDisableCount;
  static thread_local bool t_gcDeferred;
  // Atomic so cross-thread GcNew keeps the threshold trigger
  // correct. Collection itself still runs on the VM thread (safepoint GC
  // moves it to coordinated stops in a later phase).
  std::atomic<int> allocCount_{0};
  // Exact live-object count (see LiveObjectCount): RegisterObject increments,
  // FreeObject decrements. Relaxed loads suffice - the value steers the
  // adaptive threshold and diagnostics only.
  std::atomic<int> liveCount_{0};
  // Root-walk wall time handed over by the scheduler's collection body (the
  // only site that can time GcMarkRoots); consumed and cleared by Collect.
  std::atomic<int64_t> pendingRootsMs_{0};
  // Current round's accounting snapshot (victim classes + phase timings);
  // published into the memdbg round ring at the end of Collect /
  // DrainOnlyRound.
  memdbg::GcRoundAccounting roundAcc_;
  // Collector progress tick for the sysmon watchdog. During a collection
  // the sweep runs on the VM thread with every other executor parked: the
  // heartbeat is stale by design and SIGURG cannot interrupt the C++
  // region, so "no heartbeat" cannot separate a healthy long collect from
  // a wedged one. The counter advances through the mark drain, the sweep's
  // all-objects walk and the free loop; the watchdog aborts a collection
  // whose counter froze past its budget.
  std::atomic<uint64_t> collectProgress_{0};
  int gcThreshold_;
  int gcMaxThreshold_{4000000};
  double growthFactor_;
  bool fixedMode_;
  // Grace-expired unmarked objects with a live refcount, parked during the
  // sweep walk and decided by the holder-island verdict after the walk (the
  // verdict needs the walk's marks intact and the full toFree set visible).
  // Cleared (not freed) at the start of each sweep, like sweepBuffer_.
  std::vector<GcHeader *> sweepVerdictBuffer_;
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
  // Mark-trail forensics (see DumpMarkTrailIfActive): ring of the most
  // recent kMarkTrailLen objects popped off the mark stack, plus the
  // drain-active flag. The ring is written unconditionally (one store per
  // pop) so a fault anywhere inside MarkProcessOne still has its trail.
  static constexpr size_t kMarkTrailLen = 64;
  GcHeader *markTrail_[kMarkTrailLen]{};
  size_t markTrailIdx_{0};
  bool markPhaseActive_{false};
  // Push provenance ring: every MarkPush records (pushed object, the object
  // being processed at that moment). The pop-time bust reads it back to name
  // the exact pusher - which parent's slot/field reached the dead object.
  static constexpr size_t kMarkPushRingLen = 64;
  GcHeader *markPushRingObj_[kMarkPushRingLen]{};
  GcHeader *markPushRingBy_[kMarkPushRingLen]{};
  size_t markPushRingIdx_{0};
  GcHeader *markCurrentObj_{nullptr};
  // AL_MARK_VERIFY pop-time stale-reference detector and its bust path.
  void CheckMarkedObjectAlive(GcHeader *obj);
  void ReportMarkDead(GcHeader *obj, const char *reason);
  void DumpMarkTrail();
  // Grace-lockstep for the rc-0 data-struct children (see SweepPhase): while
  // an unmarked parent survives a sweep via grace or the island verdict, keep
  // its listData/dictData/setData alive with the same keep stamp.
  void KeepDataChildrenAlive(GcHeader *parent);
  // Serializes RegisterObject splices once GcNew runs on multiple threads.
  std::mutex registerMutex_;
  // Shared temporary-root registry (see the AddTempRoot comment). Guarded by
  // tempRootsMutex_; GcMarkRoots reads it through SnapshotTempRoots() so any
  // barrier collector sees every thread's registrations.
  std::mutex tempRootsMutex_;
  std::vector<GcHeader *> tempRoots_;
  // Sweep-phase cross-thread free deferral (see BeginSweep/EndSweep).
  std::atomic<bool> sweeping_{false};
  std::mutex deferMutex_;
  std::vector<GcHeader *> deferredFrees_;
  // All-objects publications parked while a barrier round runs (see
  // RegisterObject); EndSweep splices them back once the walks are done.
  std::mutex pendingRegMutex_;
  std::vector<GcHeader *> pendingRegistrations_;

  // ---------- Cycle-collector state (cycle mode only; see CycleModeOn) ----------
  //
  // Newborn registry: GcNew births carry one collector-owned pin (a real
  // refcount unit) and a registry entry, inserted DIRECTLY under
  // newbornMutex_ before the object is published. The pin's refcount unit is
  // released EXACTLY ONCE, by whoever removes the entry:
  //   - the object's first real reference (GcRef's after==2 path) erases the
  //     entry and releases the pin - from that moment the object is a normal
  //     RC citizen (eager reclamation, no pin latency);
  //   - the barrier prune (PruneNewborns) releases pins of referenced
  //     entries it finds (an in-flight first reference between the rc bump
  //     and the erase) and keeps never-referenced entries for re-evaluation
  //     (the exception-path abandonment leak, bounded and rare - a native
  //     borrow window may take the object's first reference rounds later,
  //     which then erases and releases properly).
  // The soundness invariant: A REGISTRY ENTRY EXISTS ONLY WHILE THE BIRTH
  // PIN'S UNIT IS OUTSTANDING. Every removal pairs the erase with the
  // release, and the birth's insert precedes publication - so no entry can
  // name a freed object and the prune's dereferences are always safe. The
  // mutex orders erasures against the prune's classification pass; releases
  // run outside it (a release may cascade into a destroy whose child
  // releases re-enter the mutex). Entries carry the registry epoch so stale
  // state across a VM teardown is discarded wholesale.
  //   Candidate buffer (purple set): GcUnrefImpl records every surviving
  //   decrement into the shared candidate deque (direct push under the
  //   mutex - a round must see every candidate, including the last one
  //   buffered before the barrier; TLS batching made true-cycle collection
  //   depend on batch-volume flushes). Each entry is PINNED (one more
  //   collector refcount unit) and carries the slot's generation: the pin
  //   keeps a live object intact for the round's walks, the generation
  //   identifies the entry against freed-then-reused slots at round time.
  //   The candidate FLAG is the pin's ownership token - whoever clears it
  //   owns exactly one unit to release: the round's tail (survivors), or
  //   GcUnrefImpl's acyclic eager-death floor (a decrement that leaves the
  //   pin as the sole unit - provably acyclic garbage, destroyed
  //   immediately, no round dependency). FreeObject clears the flag
  //   wholesale (the unit dies with the object). The round subtracts the
  //   pin from the rc snapshots and releases surviving pins at the end.
  //   Overflow past the candidate cap requests a cycle round, which runs
  //   trial deletion over at most kCycleCandidateSlicePerRound buffered
  //   candidates (the rest stay queued; the scheduler requests paced
  //   continuation rounds), with the closure walk bounded by
  //   kCycleVisitedBudgetPerRound.
  static constexpr size_t kNewbornPruneThreshold = 4096;
  // Candidate volume that requests a cycle round.
  static constexpr size_t kCandidateRoundThreshold = 4096;
  // Per-round candidate slice: one cycle round consumes at most this many
  // buffered candidates; the rest stay queued (pins held, flags set) for the
  // paced continuation rounds the scheduler requests. Bounds the
  // stop-the-world cost of a single round - one ordinary container drop can
  // purple tens of thousands of adopted members at once, and an unbounded
  // snapshot walks their whole closure in one parked window (seconds at
  // editor scale).
  static constexpr size_t kCycleCandidateSlicePerRound = 4096;
  // Per-round visited-node budget: the closure walk's per-child visit check
  // stops admitting new nodes once the round's visited set reaches this
  // size, so even ONE container with a huge fanout (a search index, a
  // terminal line buffer) cannot blow a single walkChildren call past the
  // budget - the pre-check between BFS expansions alone left the in-walk
  // remainder unbounded. Truncation stays alive-biased (internal edges can
  // only be undercounted - any referrer outside the visited set contributes
  // external margin), so it can leak a doubtful island to a later round but
  // never frees a live object. Entries the budget cut are requeued.
  static constexpr size_t kCycleVisitedBudgetPerRound = 65536;
  // Queued-candidate backlog above which a paced continuation round skips
  // the inter-round interval: sustained purple production outrunning the
  // paced drain rate would ratchet the pinned backlog (RSS) without bound,
  // the same trade the retired-buffer deferredPressure bypass makes.
  static constexpr size_t kCycleBacklogPressure = 32768;
  static_assert(kCycleCandidateSlicePerRound <= kCycleVisitedBudgetPerRound,
                "candidate slice must fit the visited budget or every round "
                "truncates its own entries");
  // Data-child release batch flush (see DeferDataChildRelease).
  static constexpr size_t kDataReleaseBatchFlush = 128;
  // Registration entries carry the epoch at insert time: entries spliced
  // after a VM teardown (impossible today - registration is synchronous -
  // but the epoch check keeps the prune honest if that ever changes) are
  // discarded by epoch.
  using NetEntry = std::pair<GcHeader *, uint64_t>;
  // A buffered candidate: header + the registry epoch at buffer time (VM
  // teardown entries are discarded wholesale) + the slot's candidate
  // generation at buffer time (CandidateGenOf - freed-then-reused slot
  // identity at round time; see the eager-death floor).
  struct CandidateEntry {
    GcHeader *h;
    uint64_t epoch;
    uint16_t gen;
  };
  std::mutex newbornMutex_;
  // TLS-batch newborn registration (the erase-on-release hash registry is
  // gone): a birth pushes {header, generation} into the birthing thread's
  // batch with no lock; the first reference releases the birth pin purely by
  // the kBirthPinFlag arbitration (exactly one clearer owns the unit); the
  // arriving thread splices its batch into newbornPendingList_ at safepoint
  // arrivals (one lock per rotation, not per allocation) and the barrier
  // prune classifies them with plain stamp/generation reads (slab pages stay
  // mapped for the process lifetime, so a freed slot's header bytes are safe
  // to read). ReleaseAll clears the pending list and bumps the epoch.
  struct NewbornRec {
    GcHeader *h;
    uint16_t gen;
  };
  struct NewbornBatchWrap {
    std::vector<NewbornRec> batch;
    ~NewbornBatchWrap();
  };
  static NewbornBatchWrap &NewbornBatch() {
    static thread_local NewbornBatchWrap batch;
    return batch;
  }
  std::vector<NewbornRec> newbornPendingList_;
  std::atomic<size_t> newbornPending_{0};  // approximate outstanding volume
  std::atomic<uint64_t> newbornEpoch_{1};
  std::mutex candidateMutex_;
  std::deque<CandidateEntry> candidateDeque_;
  std::atomic<size_t> candidatePending_{0};
  // Host-teardown gate (see SetEmbedTeardown). Sticky: embedders that create
  // another VM afterwards run with candidacy disabled - degraded, safe.
  std::atomic<bool> embedTeardown_{false};
  // Abandoned newborns (prune kept their birth pins - see PruneNewborns).
  std::atomic<uint64_t> abandonedNewborns_{0};
  // Deferred data-child pin releases (see DeferDataChildRelease). Capped by
  // request volume (kPendingDataReleaseCap): each pending child is also a
  // live object for the adaptive threshold, so unbounded growth would feed
  // back into round starvation.
  static constexpr size_t kPendingDataReleaseCap = 512;
  // Thread-local detach batch (see DeferDataChildRelease). The wrapper's
  // destructor flushes the residue into the collector's pending list: a
  // thread that exits (worker teardown, pool thread) without a later drain
  // would otherwise silently drop its deferred child pins - the dropped
  // struct stays unreachable-but-pinned (rc=1 birth pin, no GC holder for
  // the island verdict), its element pins leak, and the verdict machinery
  // re-scans it every round (the RSS-drift and SWEEPKEEP families).
  struct DataReleaseBatchWrap {
    std::vector<GcHeader *> batch;
    ~DataReleaseBatchWrap();
  };
  static DataReleaseBatchWrap &DataReleaseBatch() {
    static thread_local DataReleaseBatchWrap batch;
    return batch;
  }
  std::mutex dataReleaseMutex_;
  std::vector<GcHeader *> pendingDataReleases_;
  // Round bookkeeping: prune/scan timings for the round accounting.
  int64_t pendingPruneMs_{0};
  int64_t pendingCycleMs_{0};
  int64_t pendingCandidates_{0};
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

  void deallocate(T *p, std::size_t n) noexcept { GcCollector::instance().slab().DeferFree(p, n * sizeof(T)); }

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
inline size_t CountCodepoints(std::string_view str, bool *hasInvalid = nullptr) {
  size_t count = 0;
  size_t i = 0;
  if (hasInvalid != nullptr) {
    *hasInvalid = false;
  }
  while (i < str.size()) {
    size_t l = ValidSeqLenAt(str, i);
    if (hasInvalid != nullptr && l == 1 && static_cast<unsigned char>(str[i]) >= 0x80) {
      // ValidSeqLenAt collapses every bad byte (lone continuation, invalid
      // lead, truncated sequence, overlong, surrogate) to a 1-byte step;
      // flag the buffer as carrying raw invalid bytes. Callers need this to
      // decide trusted-concat soundness: raw bytes from adjacent pieces can
      // join into a valid sequence, making the pieces' codepoint counts
      // non-additive over the join.
      *hasInvalid = true;
    }
    ++count;
    i += l;
  }
  return count;
}

// True when appending another string after `a` cannot merge a truncated
// UTF-8 sequence across the seam: count(a + b) == count(a) + count(b) holds
// only then (the per-byte bad-byte policy is otherwise additive). `a` ends
// seam-clean when its last byte is ASCII, an invalid lead byte (consumes
// nothing), or the tail continuation run completes the sequence its lead
// byte announced - or when the run reaches the string start (no lead
// precedes it). A truncated tail lead - exactly the readRaw byte-at-a-time
// accumulation shape - merges with the next append and must rewalk.
inline bool ConcatCountSafe(std::string_view a) {
  if (a.empty()) {
    return true;
  }
  size_t i = a.size();
  size_t cont = 0;
  while (i > 0 && (static_cast<unsigned char>(a[i - 1]) & 0xC0) == 0x80) {
    --i;
    ++cont;
  }
  if (cont == 0) {
    unsigned char last = static_cast<unsigned char>(a[a.size() - 1]);
    return last < 0x80 || last < 0xC2 || last > 0xF4;  // ASCII or invalid lead
  }
  if (i == 0) {
    return true;  // the tail run starts the string: no lead precedes it
  }
  unsigned char lead = static_cast<unsigned char>(a[i - 1]);
  size_t expected = 0;
  if (lead >= 0xC2 && lead <= 0xDF) {
    expected = 2;
  } else if (lead >= 0xE0 && lead <= 0xEF) {
    expected = 3;
  } else if (lead >= 0xF0 && lead <= 0xF4) {
    expected = 4;
  }
  return expected == 0 || cont + 1 == expected;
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
  // True when `data` contains at least one invalid UTF-8 sequence (raw
  // external bytes, e.g. a readRaw result). Concat must not use the trusted
  // count sum over such pieces: raw bytes from adjacent pieces can join
  // into a valid sequence, so the joined buffer re-decodes to fewer
  // codepoints than the sum and len()/s[i] would disagree with ==/ord.
  // Declared before codepointCount: the validating constructors compute the
  // count with a walk that also writes this flag, so the flag must be
  // initialized first (member init order follows declaration order).
  bool hasInvalidBytes;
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
      : data(str.data(), str.size(), SlabCharAlloc()),
        hasInvalidBytes(false),
        codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  explicit GcString(std::string &&str)
      : data(str.data(), str.size(), SlabCharAlloc()),
        hasInvalidBytes(false),
        codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  explicit GcString(const char *str)
      : data(str != nullptr ? str : "", str != nullptr ? std::char_traits<char>::length(str) : 0, SlabCharAlloc()),
        hasInvalidBytes(false),
        codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  explicit GcString(const GcStrData &str)
      : data(str), hasInvalidBytes(false), codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  explicit GcString(GcStrData &&str)
      : data(std::move(str)), hasInvalidBytes(false), codepointCount(CountCodepoints(data, &hasInvalidBytes)) {}
  // Trusted-count construction: the buffer is assembled from already
  // validated pieces (string+string concat of fully valid operands,
  // codepoint-aligned single-char slices, repeats of a validated string,
  // ASCII renderings). UTF-8 validity and codepoint counts are additive over
  // concatenation - valid + valid is valid, and the counts sum - so
  // rewalking the whole buffer is redundant there (O(len) per append made
  // incremental string building O(n^2)). A wrong count silently breaks
  // len()/s[i], so only pass counts derived from the pieces' own
  // codepointCount values; buffers born from raw external bytes keep the
  // validating constructors above.
  GcString(GcStrData &&str, size_t trustedCodepoints)
      : data(std::move(str)), hasInvalidBytes(false), codepointCount(trustedCodepoints) {}
  GcString(std::string &&str, size_t trustedCodepoints)
      : data(str.data(), str.size(), SlabCharAlloc()), hasInvalidBytes(false), codepointCount(trustedCodepoints) {}
  GcString() : data(), hasInvalidBytes(false), codepointCount(0) {}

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

inline void GcRefDeadProbe(GcHeader *h) {
  if (memdbg::MemDebugOn() &&
      GcCollector::instance().slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
    GcCollector::instance().slab().BustDeadRefPublic(h, h->refcount.load(std::memory_order_relaxed));
  }
  // Canary variant (AL_DEAD_REF, release builds): the same bust keyed on the
  // free-site canary instead of ASan poisoning.
  if (memdbg::DeadRefOn()) {
    uint64_t loaded = 0;
    if (GcCollector::instance().slab().DeadRefCanaryHitFast(h, &loaded)) {
      GcCollector::instance().slab().BustDeadRefPublic(h, loaded);
    }
  }
  // Deferred-destroy guard (unconditional - correctness, not forensics): a
  // reference reaching an object whose rc hit zero inside a sweep window
  // (destroy parked for the EndSweep drain, kDestroyDeferredFlag set) is a
  // dead ref. Honoring it resurrects the object; the next unref defers the
  // destroy a SECOND time and the drain frees the slot twice - the second
  // entry then reads poisoned memory (the EndSweep use-after-poison family).
  // The slot is still intact here (not yet freed), so the freed-slot probes
  // above stay silent; bust on the flag pair instead. The birth-pin term
  // excludes the newborn window (full-sweep-mode objects are born at rc==0;
  // cycle-mode newborns carry the pin until their first real reference).
  if (h->refcount.load(std::memory_order_relaxed) == 0) {
    const uint32_t grace = h->sweepGrace.load(std::memory_order_relaxed);
    if ((grace & kDestroyDeferredFlag) != 0 && (grace & kBirthPinFlag) == 0) {
      GcCollector::instance().slab().BustDeadRefPublic(h, 0);
    }
  }
}

inline void GcUnref(GcHeader *h);

// GcUnref variant that skips cycle-candidate buffering: used for pin
// releases performed by the collector itself (birth-pin drops, temp-root
// releases, prune drops) - the released pin is bookkeeping, not a mutator
// decrement, and must not manufacture candidates.
inline void GcUnrefNoCandidate(GcHeader *h);

inline void GcUnrefImpl(GcHeader *h, bool trackCandidate) {
  if (h == nullptr) {
    return;
  }
  // Dead-object guard (forensic builds): a freed slab slot carries the
  // free-path poison over [8..size) and its offset-0 qword IS the freelist
  // linkage - an unref reaching a freed object silently fetch_sub's the
  // freelist pointer (freelist corruption, the refill wild-AV class) or
  // runs a finalizer on dead memory (the use-after-poison capture). Probe
  // before any access; on a hit the bust either aborts (AL_DEAD_REF_ACTION=
  // abort) or returns in skip mode - either way the decrement is withheld
  // (the phantom refcount unit leaks on the already-freed object instead of
  // corrupting the allocator).
  if (memdbg::MemDebugOn() &&
      GcCollector::instance().slab().AsanProbeRangePublic(reinterpret_cast<char *>(h) + 8, sizeof(uint64_t))) {
    GcCollector::instance().slab().BustDeadUnrefPublic(h, h->refcount.load(std::memory_order_relaxed));
    return;
  }
  // Canary variant (AL_DEAD_REF, release builds): see GcRefDeadProbe.
  if (memdbg::DeadRefOn()) {
    uint64_t loaded = 0;
    if (GcCollector::instance().slab().DeadRefCanaryHitFast(h, &loaded)) {
      GcCollector::instance().slab().BustDeadUnrefPublic(h, loaded);
      return;
    }
  }
  // Guarded release: a count <= 0 owns nothing (protects against unbalanced
  // unrefs exactly as the pre-atomic code did). The fetch_sub itself is the
  // ownership transfer; acq_rel pairs with the ref in GcRef and orders the
  // finalizer/free path below against concurrent observers.
  if (h->refcount.load(std::memory_order_relaxed) <= 0) {
    // Honest over-release signal (the ledger-skew capture is biased by
    // unrecorded birth pins - this fires only on a real unbalanced destroy
    // attempt, the premature-free family's precursor).
    if (memdbg::RefRecOn()) {
      memdbg::RecordRealOverUnref(reinterpret_cast<uint64_t>(h));
    }
    return;
  }
  // Per-ref history hook (AL_REF_REC): recorded after the dead-object guard,
  // immediately before the fetch_sub, so the bust replay's last unref entry
  // is the release attempt that preceded the bust.
  if (memdbg::RefRecOn()) {
    memdbg::RecordRefOp(true, reinterpret_cast<uint64_t>(h));
  }
  auto &gc = GcCollector::instance();  // Round-active destroy claim: while a barrier GC round runs (mark + sweep,
  // BeginSweep..EndSweep), the round's walks traverse the all-objects list
  // raw and its toFree passes clear/free victims. A destroy racing the walk
  // unlinks a node the walk may be holding. Flag the header BEFORE the
  // owning fetch_sub so the walk (which acquires rc) sees the claim and
  // leaves the object to EndSweep; the destroy itself defers into the
  // EndSweep drain below.
  bool destroyClaimSet = false;
  if (gc.SweepInProgress()) {
    h->sweepGrace.fetch_or(kDestroyDeferredFlag, std::memory_order_relaxed);
    destroyClaimSet = true;
  }
  // Candidate capture moved BEFORE the decrement: the shape screen, the flag
  // RMW, the collector pin and the enqueue all touch the header while THIS
  // unref still holds its reference, so a concurrent last-reference release
  // can run neither the destroy cascade nor the slab free under them (the
  // worker-frame teardown x module-mirror race read CanBeCycleMember and
  // fetch_add'ed the flag on freed memory when the capture ran after the
  // sub). The pre-read is informational only - the real safety comes from
  // the pin itself: a concurrent sub that lands between the load and the
  // pin finds a pinned (alive) object, and its floor claim consumes the pin
  // exactly as for any other buffered candidate. A skipped capture (the
  // load said 1) is re-evaluated by the next purple decrement - a skip is
  // never sticky. Entries pushed before the sub are conservative for the
  // round's snapshots (the not-yet-subtracted real reference reads as an
  // extra external ref) and retired generation-checked as always.
  if (trackCandidate && GcCollectorMode() == GcMode::kCycle && !gc.EmbedTeardown() && !IsInterned(h) &&
      h->type != GcType_String && h->type != GcType_Bytes &&
      (h->sweepGrace.load(std::memory_order_relaxed) & (kBirthPinFlag | kModuleNsFlag)) == 0) {
    const uint64_t rcBefore = h->refcount.load(std::memory_order_relaxed);
    if (rcBefore > 1 && rcBefore < 0x000FFFFF) {
      gc.BufferCandidate(h);
    }
  }
  const uint64_t prevRc = h->refcount.fetch_sub(1, std::memory_order_acq_rel);
  if (prevRc != 1 && destroyClaimSet) {
    // The speculative claim above only matters when this decrement actually
    // defers the destroy (rc reaching zero inside the round); a surviving
    // decrement must clear it again or the flag persists forever and
    // poisons every later cycle-round safety check (an island with a
    // claimed member is abandoned for the round, so one poisoned survivor
    // turns every later round into a permanent leak). Gated on the LOCAL
    // set marker, not on a SweepInProgress re-check: the marker is true
    // whenever THIS decrement set the flag, so the clear still happens
    // when the round ENDED between the speculative set and this point (the
    // original stuck-flag race - the set happens under a live sweep, the
    // sub lands after EndSweep). A decrement that never set the flag owes
    // no clear: every setter pairs its own set with a clear-or-consume
    // (prevRc==1 defers into EndSweep's drain, which frees the header), so
    // no foreign claim is left stuck by skipping the clear. The flag's
    // only consumer is the walk's rc==0 skip; even when two racing
    // decrementers share the bit, a surviving clearer's fetch_and erases
    // both sets exactly as the unconditional version did, and the EndSweep
    // drain absorbs a lost deferred-destroy claim via the swept-set
    // pointer match. Outside rounds the surviving path now costs zero
    // RMWs instead of one per unref.
    h->sweepGrace.fetch_and(~kDestroyDeferredFlag, std::memory_order_relaxed);
  }
  if (memdbg::RefRecOn()) {
    memdbg::RecordRefRc(prevRc - 1);
  }
  if (prevRc == 1) {
    if (gc.SweepInProgress()) {
      // The round started (or was already running): park the whole destroy
      // cascade (finalizer + child unrefs + unlink/free) for the EndSweep
      // drain, which runs barrier-quiesced. A late claim whose object the
      // sweep already collected is absorbed: the sweep pinned toFree
      // refcounts, and EndSweep skips entries whose object joined toFree.
      gc.NoteRcDeath();
      // Weak-clear before the deferred destroy: the drain frees later, and
      // the dying flag stops any upgrade from landing a unit in between.
      h->sweepGrace.fetch_or(kWeakDyingFlag, std::memory_order_acq_rel);
      WeakRegistry::ClearTarget(h);
      gc.DeferFree(h);
      return;
    }
    // Capture the destroying frame before the cascade: the free ring is tiny
    // and the ref ring rolls over under churn, so the dead-object bust must
    // always be able to name the frame that drove this rc to zero.
    gc.NoteRcDeath();
    gc.NoteRcDestroyFrame();
    // Weak-clear before the cascade: the dying flag plus the cleared nodes
    // make every concurrent upgrade decline under the shard lock, and the
    // upgrade's rc==0 check closes the pre-flag window (a get() holding the
    // shard lock either sees the flag, sees rc zero, or adds its unit while
    // this decrement still reads as a surviving one - all three orderings
    // leave the object either dead-and-unreferenced or alive-with-a-unit).
    h->sweepGrace.fetch_or(kWeakDyingFlag, std::memory_order_acq_rel);
    WeakRegistry::ClearTarget(h);
    gc.CallFinalizer(h);
    gc.UnrefChildSlots(h);
    // No manual unlink here: FreeObject unlinks under the register mutex.
    // The old unlink-then-FreeObject pair double-unlinked - harmless
    // single-threaded (the second pass touched only the node's own stale
    // pointers) but corrupting once workers freed concurrently.
    gc.FreeObject(h);
    return;
  }
  // Acyclic eager death at the candidate-pin floor: the decrement removed
  // the last REAL reference and the sole surviving unit is the collector's
  // candidate pin (candidate flag set, no other pin bits live). Such an
  // object is provably acyclic garbage - a cycle member would still carry
  // internal references beyond the pin. Un-pin and destroy NOW: deferring
  // to the next round would make every formerly-buffered object's
  // reclamation round-dependent (the destroy-callback starvation family -
  // the native-iterator churn leaked 210/210 iterators until teardown). The
  // candidate flag is the pin's ownership token: whoever clears it owns
  // exactly one unit to release. The buffered entry is retired generation-
  // checked at round time (FreeObject bumped the slot's generation).
  if (GcCollectorMode() == GcMode::kCycle && prevRc == 2) {
    const uint32_t pins = h->sweepGrace.load(std::memory_order_relaxed);
    if ((pins & kCandidateFlag) != 0 && (pins & (kBirthPinFlag | kTempRootPinFlag | kPendingPinFlag)) == 0) {
      // The CAS decides the claim WITHOUT touching the flag first: clearing
      // the flag before the CAS opened a window in which a concurrent
      // decrement saw no candidacy and buffered a SECOND entry (with its
      // own pin) while the failed claim restored the flag - two entries on
      // one object, the round's snapshot subtracted both pins, the
      // cross-check mismatched and whole islands were dropped every round
      // while the tail leaked the surplus pins onto live refcounts (the
      // island-discard family). With the flag left set through the claim,
      // BufferCandidate's fetch_or dedup holds from buffering until the
      // round's tail - one entry, one pin, exact math.
      int expect = 1;
      if (h->refcount.compare_exchange_strong(expect, 0, std::memory_order_acq_rel)) {
        // Claim won: the remaining unit is the pin's own (the decrement
        // above consumed the last real reference). Clear the flag: this
        // context owned exactly the one unit the pin held, and the queued
        // entry is retired by the round's flag check.
        h->sweepGrace.fetch_and(~kCandidateFlag, std::memory_order_acq_rel);
        gc.NoteRcDeath();
        if (gc.SweepInProgress()) {
          // The claim marks the destroy; EndSweep's barrier-quiesced drain
          // runs the cascade (memory stays intact for the round's snapshot
          // walks).
          gc.DeferFree(h);
        } else {
          gc.NoteRcDestroyFrame();
          gc.CallFinalizer(h);
          gc.UnrefChildSlots(h);
          gc.FreeObject(h);
        }
      }
      // CAS lost: a reference arrived mid-claim and the object is alive
      // with its real refs plus the still-standing pin - the flag stays
      // set, no unit changed hands beyond the decrement above, and the
      // next decrement to the floor retries the claim.
      return;
    }
  }
  // No post-decrement capture here: the candidate capture moved above the
  // fetch_sub (see the pre-decrement block), so no header touch survives on
  // a decrement this thread no longer owns a reference across. The
  // prevRc==2 floor above covers the buffered case exactly as before: the
  // candidate flag implies a live collector pin, so prevRc==2 with the flag
  // set always means "our reference plus the pin" - no concurrent
  // destroyer can exist, and the claim CAS consumes the pin's unit.
}

inline void GcUnref(GcHeader *h) { GcUnrefImpl(h, true); }

inline void GcUnrefNoCandidate(GcHeader *h) { GcUnrefImpl(h, false); }

// ========== GcTypeFor primary template ==========

template <typename T>
struct GcTypeFor;

// ========== GcNew template ==========

// Process-global candidate-generation sequence: every freshly constructed
// object takes the next value (see GcNew's re-seed below). Relaxed: the
// counter only needs uniqueness per handout, not ordering.
inline std::atomic<uint16_t> gGcCandidateGenSeq{1};

template <typename T, typename... Args>
T *GcNew(Args &&...args) {
  auto &gc = GcCollector::instance();
  void *mem = gc.slab().Alloc(sizeof(T));
  auto *obj = ::new (mem) T(std::forward<Args>(args)...);
  auto *header = reinterpret_cast<GcHeader *>(obj);
  // Candidate-generation re-seed: the generation lives in the GcHeader
  // padding (offsets 10..11), and construction may have ZEROED it - arg-less
  // GcNew calls spell T(), which value-initializes the whole object (zero
  // first, then the constructor) for every non-trivially-constructible T.
  // Without the re-seed a freed-then-reused slot always reads gen 0, the
  // round's stamp+gen identity check accepts a PREVIOUS occupant's stale
  // entry as the new object (same slot, same gen), the duplicate pin then
  // mismatches the island cross-check and every round drops its islands
  // conservatively - rc>0 garbage is never reclaimed and the live set grows
  // without bound (the stress_heavy unbounded-growth leak). The re-seed
  // completes the same post-construction pattern the registered stamp
  // already uses (RegisterObject re-stamps offset 9; this re-seeds 10..11).
  {
    const uint16_t gen = gGcCandidateGenSeq.fetch_add(1, std::memory_order_relaxed);
    std::memcpy(reinterpret_cast<uint8_t *>(header) + 10, &gen, sizeof(gen));
  }
  // Relaxed stores: the object is not yet visible to any other thread; the
  // register mutex below provides the publication edge.
  if (GcCollectorMode() != GcMode::kFull) {
    // Newborn net (rc and cycle modes): every object is born holding ONE
    // pin owned
    // by the collector and registered in the newborn registry. The first
    // real reference releases the pin (GcRef's ticket path), a newborn
    // never referenced is destroyed by the barrier prune - so a half-built
    // temporary abandoned by a throw can no longer leak, and no rc==0
    // object ever exists outside the register window.
    header->refcount.store(1, std::memory_order_relaxed);
    header->sweepGrace.fetch_or(kBirthPinFlag, std::memory_order_relaxed);
    gc.RegisterNewborn(header);
  } else {
    // Forensic mark-sweep: born at rc=0 with marked=true - the GcNew guard
    // keeps the same-round sweep from collecting the not-yet-stored object.
    header->refcount.store(0, std::memory_order_relaxed);
  }
  header->type = GcTypeFor<T>::value;
  header->marked.store(true, std::memory_order_relaxed);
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