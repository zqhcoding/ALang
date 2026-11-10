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

#ifndef __VM_MEMDBG_H__
#define __VM_MEMDBG_H__

// Slab forensics shared surface (memory-problem writer localization: the
// premature-free and native-holder detector family). Layering contract:
//
//   - memdbg.h (this file): the hot-path inline pieces every alloc/free pays
//     for - the per-thread slab-op ring - plus declarations whose bodies and
//     backing rings live in memdbg.cc. No business logic here.
//   - memdbg.cc: the out-of-line forensics bodies (integrity walks, bust
//     emitters, trap quarantine, canary seal/check, crash-trace and stats
//     emitters, the GC-round and bust rings). They remain SlabAllocator /
//     GcCollector member functions - gc.h declares them, this translation
//     unit defines them - so the forensic code never interleaves with the
//     allocator's business flow.
//   - gc.h / gc.cc: only the thin hot-path hooks (RecordSlabOp calls, the
//     [SLABDBL]/stale-write probes, canary paint, poison/unpoison at the
//     lifecycle transitions) and the declarations.
//
// Every piece is switchable; the master switch is AL_MEM_DEBUG and the
// individual switches (AL_SLAB_POISON / AL_SLAB_VERIFY / AL_SLAB_TRAP /
// AL_SLAB_DEPTH / AL_GC_STATS / AL_GC_ALLOC_TRACE_MS) refine within it. The
// crash-dump emitters run unconditionally because they only execute when the
// process is already dying.

#ifndef LANG_ASAN_ACTIVE
#if defined(__SANITIZE_ADDRESS__)
#define LANG_ASAN_ACTIVE 1
#elif defined(__clang__) && defined(__has_feature)
#if __has_feature(address_sanitizer)
#define LANG_ASAN_ACTIVE 1
#endif
#endif
#endif  // LANG_ASAN_ACTIVE

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lang {
namespace vm {
namespace memdbg {

// Master switch for the whole memory-forensics layer. Default follows the
// build type: on in ASan and debug builds (crash hunting is the point of
// those builds), off in release builds (the hot paths pay one predictable
// branch). AL_MEM_DEBUG=1 / AL_MEM_DEBUG=0 overrides the build-type default
// explicitly, so a release binary can be sent to a downstream user with the
// full detector suite enabled, and an ASan binary can be soaked with the
// forensics stripped. Release detection keys on __OPTIMIZE__/NDEBUG: the
// project's release flags (lang/CMakeLists.txt CMAKE_CXX_FLAGS_RELEASE
// override) do not define NDEBUG, so __OPTIMIZE__ carries the distinction.
inline bool MemDebugOn() {
  static const bool on = [] {
    const char *v = std::getenv("AL_MEM_DEBUG");
    if (v != nullptr && v[0] != '\0') {
      return v[0] != '0';
    }
#if defined(LANG_ASAN_ACTIVE)
    return true;  // ASan build: forensics on
#elif defined(NDEBUG) || defined(__OPTIMIZE__)
    return false;  // release build (optimized, non-ASan): forensics off
#else
    return true;  // debug build: forensics on
#endif
  }();
  return on;
}

// Dead-object canary guard switch (AL_DEAD_REF): paints the free-site canary
// on every slab free and makes the GcRef/GcUnref dead-object probes key on
// it, WITHOUT the rest of the MemDebug layer (poisoning, ref rings, frame
// invariants). The canary is a single store per free and one safe load per
// ref op, so a ref op touching freed memory busts at the exact call site -
// the per-slot complement to the page-granular AL_SLAB_TRAP quarantine
// (the trap covers fully-freed pages; the canary covers slots whose page
// still hosts live objects). Default follows the build type: on in ASan and
// debug builds (the stale-ref capture the premature-free family needs), off
// in release builds (opt-in tool for timing-sensitive reproductions the
// full MemDebug layer would hide). AL_DEAD_REF=0/1 overrides the default.
inline bool DeadRefOn() {
  static const bool on = [] {
    const char *v = std::getenv("AL_DEAD_REF");
    if (v != nullptr && v[0] != '\0') {
      return v[0] != '0';
    }
    return MemDebugOn();
  }();
  return on;
}

// First-over-release stderr trace switch (AL_OVERUNREF_TRACE): prints the
// native backtrace of the first over-release seen per ledger entry, plus the
// [OVERUNREF-REAL] honest unbalanced-destroy captures (the rc<=0 guard).
// Default follows the build type (on in ASan/debug, off in release);
// AL_OVERUNREF_TRACE=0/1 overrides. Emissions stay bounded: the ledger print
// gates on firstOverUnrefCaller==0 per entry, so churn reuses entries without
// unbounded output.
inline bool OverUnrefTraceOn() {
  // Env-opt-in only, even in forensic builds: the print lands on stderr,
  // which in pty-hosted apps IS the terminal - the lines corrupt the
  // rendered frame and break e2e frame assertions. The capture itself
  // (firstOverUnrefCaller chains and the counters) is unconditional and
  // replays in every bust dump, so the print adds no attribution.
  static const bool on = [] {
    const char *v = std::getenv("AL_OVERUNREF_TRACE");
    return v != nullptr && v[0] != '\0' && v[0] != '0';
  }();
  return on;
}

// Dead-object bust action (AL_DEAD_REF_ACTION): "throw" (default) converts a
// dead-object hit into a catchable RuntimeError - an application-level data
// race must surface as a language-level exception, not a process abort.
// "abort" restores the dump-then-_Exit behavior. The UNREF side never throws:
// GcUnref runs in destructor contexts where throwing is undefined - there the
// skip-and-diagnose mode applies regardless of this gate (the decrement is
// withheld, which leaks a phantom refcount unit on an already-freed object
// instead of corrupting the freelist: bounded leak over unbounded damage).
inline const char *DeadRefAction() {
  static const char *action = [] {
    const char *v = std::getenv("AL_DEAD_REF_ACTION");
    if (v != nullptr && v[0] != '\0') {
      return v;
    }
    return "throw";
  }();
  return action;
}

// GC diagnostics token domain (AL_GC_STATS): a comma-separated token list,
// one token per diagnostics surface. Absorbs the separate observability
// variables (AL_GC_FANOUT_DEBUG / AL_GC_CENSUS_DEBUG / AL_GC_SWEEP_DEBUG -
// removed) and the census A/B escape hatch (AL_GC_CENSUS=0 -> "nocensus").
// Unknown tokens and the mutually exclusive preserve/strict pair fail fast:
// a silently mis-configured diagnostics session invalidates every memory
// verdict it produces.
//
//   1        - the [GCSTATS]/[GCPAGES]/[GCROUND]/[SLABLIVE] per-round
//              sampling
//   report   - write one report line per found island to the dump directory
//              (the AL_CRASH_DUMP_DIR channel, not stderr - a pty host
//              renders stderr onto the terminal)
//   preserve - report + keep the island (drop the verdict; the CPython
//              DEBUG_SAVEALL flavor) - heap-inspection sessions
//   strict   - report + full crash dump + abort (dev/CI leak gate)
//   fanout   - the [GCFANOUT] breadcrumb for budget-truncated cycle walks
//   census   - the [CENSUSDBG] per-round root-census histogram
//   sweep    - the data-release pipeline census and the full-sweep walk
//              census
//   nocensus - disable the root-anchor census override (pure rc arithmetic;
//              the A/B seam for census-verdict investigations)
//   ins-check - creation-site cycle check (dev): at every container
//              put/add/insert and object attr store, DFS from the new value
//              (bounded budget) looking for the receiving host; a hit means
//              the store would close a reference cycle and raises a
//              catchable RuntimeError naming the site. Over-budget graphs
//              stay silent (under-reporting is the safe direction).
struct GcStatsTokens {
  bool stats{false};
  bool report{false};
  bool preserve{false};
  bool strict{false};
  bool fanout{false};
  bool census{false};
  bool sweep{false};
  bool nocensus{false};
  bool insCheck{false};
};

inline const GcStatsTokens &GcStatsConfig() {
  static const GcStatsTokens cfg = [] {
    GcStatsTokens t{};
    const char *v = std::getenv("AL_GC_STATS");
    if (v == nullptr || v[0] == '\0') {
      return t;
    }
    const char *p = v;
    while (*p != '\0') {
      const char *start = p;
      while (*p != '\0' && *p != ',') {
        ++p;
      }
      const size_t len = static_cast<size_t>(p - start);
      if (len == 1 && start[0] == '1') {
        t.stats = true;
      } else if (len == 6 && std::memcmp(start, "report", 6) == 0) {
        t.report = true;
      } else if (len == 8 && std::memcmp(start, "preserve", 8) == 0) {
        t.preserve = true;
        t.report = true;
      } else if (len == 6 && std::memcmp(start, "strict", 6) == 0) {
        t.strict = true;
        t.report = true;
      } else if (len == 6 && std::memcmp(start, "fanout", 6) == 0) {
        t.fanout = true;
      } else if (len == 6 && std::memcmp(start, "census", 6) == 0) {
        t.census = true;
      } else if (len == 5 && std::memcmp(start, "sweep", 5) == 0) {
        t.sweep = true;
      } else if (len == 8 && std::memcmp(start, "nocensus", 8) == 0) {
        t.nocensus = true;
      } else if (len == 9 && std::memcmp(start, "ins-check", 9) == 0) {
        t.insCheck = true;
      } else {
        std::fprintf(stderr,
                     "alang: AL_GC_STATS token '%.*s' is not one of "
                     "1|report|preserve|strict|fanout|census|sweep|nocensus|ins-check\n",
                     static_cast<int>(len), start);
        std::abort();
      }
      if (*p == ',') {
        ++p;
      }
    }
    if (t.preserve && t.strict) {
      std::fprintf(stderr, "alang: AL_GC_STATS tokens preserve and strict are mutually exclusive\n");
      std::abort();
    }
    return t;
  }();
  return cfg;
}

// Per-thread crash forensics: the calling thread's recent slab operations
// (stale by design, same contract as the event loop's gDispatchingTimer*).
// Read by the SEGV handler ON the faulting thread, so plain TLS reads are
// coherent. Recorded BEFORE the freelist linkage is touched so the trace
// always names the operation that dereferenced a wild node. Fixed 16-entry
// ring: the same store volume as a single-slot trace, but the crash dump can
// replay the last 16 ops (the alloc/free sequence that preceded a bust).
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

constexpr size_t kOpRingSize = 16;

inline SlabOpTrace *OpRing() {
  static thread_local SlabOpTrace ring[kOpRingSize];
  return ring;
}

inline uint32_t &OpRingSeq() {
  static thread_local uint32_t seq{0};
  return seq;
}

// Per-bucket live-slot accounting (AL_GC_STATS=1): alloc events
// (CachePop / RefillShared / RefillCarve - the three handout paths) count
// up, FreePush counts down, so the delta is the slots currently handed out
// from each size class. A bucket whose live delta climbs while the VM's
// object census stays flat names a leaking native-side buffer allocation -
// the object freed but its SlabAlloc-backed payload never deallocated.
// The counters live in memdbg.cc (the slab ops already route through
// RecordSlabOp, so the hook is one call); printed by [SLABLIVE] next to
// every [GCSTATS] sample.
constexpr size_t kSlabBucketCount = 12;
void RecordSlabLive(uint64_t op, uint64_t bucket);
void EmitSlabLiveTrend();
void EmitSlabLive(const uint64_t *sharedFreelistLen, const uint64_t *cacheLens, size_t deferredBytes);

// Shared-freelist residency scan (AL_SLAB_FREELIST_SCAN=1): [SLABLIVE] walks
// every bucket's shared freelist to print its node count. The walk is
// O(shared nodes) under pageMutex_ per [GCSTATS] sample - on churny heaps
// (fs_finalize's bucket-1 freelist reached ~1.3M nodes x 440 rounds) it
// dominated wall time, so it is opt-in and OFF under plain AL_GC_STATS; the
// handout-delta counters above stay cheap and always-on with stats.
inline bool SlabFreelistScanOn() {
  static const bool on = [] {
    const char *v = std::getenv("AL_SLAB_FREELIST_SCAN");
    return v != nullptr && v[0] != '\0' && v[0] != '0';
  }();
  return on;
}

inline bool SlabThreadTraceOn() {
  static const bool on = [] {
    const char *v = std::getenv("AL_SLAB_THREAD_TRACE");
    return v != nullptr && v[0] != '\0' && v[0] != '0';
  }();
  return on;
}

inline void RecordSlabOp(SlabOp op, uint64_t bucket, uint64_t node, uint64_t reqSize) {
  if (GcStatsConfig().stats) {
    RecordSlabLive(static_cast<uint64_t>(op), bucket);
  }
  if (!MemDebugOn()) {
    return;
  }
  SlabOpTrace &t = OpRing()[OpRingSeq()++ % kOpRingSize];
  t.op = op;
  t.bucket = bucket;
  t.node = node;
  t.reqSize = reqSize;
}

// Per-ref history ring switch (AL_REF_REC): every GcRef / GcUnref appends
// (op, node, steady ms, calling VM frame code+pc) to a bounded cross-thread
// ring so a dead-object bust can attribute WHICH site released the last pin -
// the free ring names only the release event, with no ref/unref history. Off
// by default: the gate is a single cached env bool, so the ref/unref hot path
// pays one relaxed load + branch when AL_REF_REC is unset. The ring and the
// record/replay bodies live in memdbg.cc (the record path reads the calling
// thread's executor top frame, which needs vm.h).
inline bool RefRecOn() {
  // Default-on under the forensics gate (debug/ASan builds): env-driven
  // recording proved flaky to inherit across the pty-spawn chains the FA
  // soak uses, and a dead-object capture without the ring is blind. An
  // explicit AL_REF_REC=0 still disables (perf-sensitive local runs).
  static const int mode = [] {
    const char *v = std::getenv("AL_REF_REC");
    if (v != nullptr && v[0] == '0' && v[1] == '\0') {
      return 0;
    }
    if (v != nullptr) {
      return 1;
    }
    return MemDebugOn() ? 2 : 0;  // 2 = forensics-build default
  }();
  return mode != 0;
}

// Record one ref (unref == false) / unref (unref == true) of `node`; the
// caller gates on RefRecOn(). Frame identity: code index + pc of the calling
// thread's current top frame via the frame recorder's accessor; no frame
// (native caller) records code=pc=0 and the replay prints path/frame=native.
void RecordRefOp(bool unref, uint64_t node);

// Per-op node tracer (AL_REFNODE_TRACE=<class substr>): when set, every ref
// op on a node whose class name contains the substring prints one
// [REFNODE] line with the op, pre-op refcount and the captured caller chain
// (RA0/RA1/RA2, image-relative). Debug attribution for the refbalance
// imbalance family: the per-site ref/unref histograms immediately expose
// which copy site has no matching destroy site. Called from RecordRefOp
// (which already gated on RefRecOn() and captured the caller chain).
inline bool RefNodeTraceOn() {
  static const bool on = std::getenv("AL_REFNODE_TRACE") != nullptr;
  return on;
}
// Reset the ledger entry bound to `node` (called from FreeObject): ledger
// slots are keyed by address, so without the clear a freed node's counters
// bleed into the next object allocated at the same address (the interned-
// string teardown unrefs surfaced as phantom delta=-1 rows on innocent
// later tenants).
void ClearNodeLedger(uint64_t node);

// Honest over-release capture: called from the GcUnrefImpl rc<=0 guard - an
// unref attempt on a node whose count is already at/below zero. Unlike the
// ledger-skew capture (biased by unrecorded birth pins), this only fires on
// a real unbalanced destroy attempt (the premature-free family's precursor).
// Env-gated (AL_OVERUNREF_TRACE prints the full native backtrace).
void RecordRealOverUnref(uint64_t node);
void TraceRefNodeOp(bool unref, uint64_t node, void *ra0, void *ra1, void *ra2, uint32_t site, uint32_t code,
                    uint32_t pc, bool inFrame);

// Slot-identity stamp for ref ops driven by a concrete Slot (copy/destroy):
// SlotRetainSlow/SlotDestroySlow set it around their GcRef/GcUnref call so
// RecordRefOp can store WHICH slot performed the op. A double-destroy of the
// same slot (or a copy whose ref was consumed by a different slot's destroy)
// then shows directly in the ring tail as the same slot= address appearing
// twice with unref ops. Null clears the stamp (native/direct ops).
void SetRefSlotCtx(const void *slotAddr);

// Current slot-identity stamp WITHOUT consuming it (the RC-free-held probe
// skips the slot a destroy is releasing - it trivially still holds the
// pointer while being cleared).
const void *PeekRefSlotCtx();

// Store the resulting refcount of the just-recorded op into the ring entry
// RecordRefOp wrote for THIS thread (the replay prints rc= per op, exposing
// the exact trajectory that dropped a still-referenced object to zero).
void RecordRefRc(uint64_t rcAfter);

// Native ref-site identity (AL_REF_REC): frameless GcRef/GcUnref callers are
// otherwise indistinguishable in the replay (all print path/frame=native),
// which is exactly the blind spot when a dead-object bust needs to name WHICH
// native teardown over-released. A site wraps its ref ops in a scoped guard
// that stamps a thread-local id; RecordRefOp stores it for frameless entries.
// Sites not wrapped keep 0 (untagged native) - wrapping is incremental.
enum class NativeRefSite : uint8_t {
  None = 0,
  IteratorCreate = 1,    // CreateIterator / SourceIteratorFromSlot container pins
  IteratorRelease = 2,   // UnrefChildSlots iterator case / explicit iterator teardown
  SweepRelease = 3,      // sweep-path UnrefChildSlots / grace / EndSweep drains
  ModuleApiPin = 4,      // ConvertVmSlotToLangSlot / ApiMake* handout pins
  ModuleApiRelease = 5,  // ConsumeLangSlotGCRef / CleanupLangSlotArgs / ApiReleaseObject
  ChannelOp = 6,         // channel send/recv/select slot pins
  CoroLifeCycle = 7,     // coro spawn/park/resume/finish slot transfers
  EventLoopTimer = 8,    // event-loop timer/post teardown slot releases
  ReleaseAll = 9,        // ReleaseAll / EmergencyReleaseAll
};

// Scoped native-site stamp: set on construction, restore the previous id on
// destruction (sites nest - a sweep release inside a module-api teardown must
// not inherit the outer tag).
class NativeRefSiteGuard {
 public:
  explicit NativeRefSiteGuard(NativeRefSite site);
  ~NativeRefSiteGuard();
  NativeRefSiteGuard(const NativeRefSiteGuard &) = delete;
  NativeRefSiteGuard &operator=(const NativeRefSiteGuard &) = delete;

 private:
  uint8_t prev_;
};

// Current thread's site stamp (0 = none); RecordRefOp reads it for
// frameless entries.
uint8_t CurrentNativeRefSite();

// Dead-object bust replay: full ring scanned for `node`, oldest first,
// mirrored to stderr and the crash dump file (see SlabAllocator::BustDeadUnref).
void EmitVictimRefHistory(uint64_t node);

// Generic-crash tail: last 64 ref ops across all nodes (site-tagged). Fired
// from the SIGSEGV/abort crash paths where no victim identity exists.
void EmitRefRingTail();
// Refcount balance report (AL_REF_BALANCE_REPORT=1): every ledger node with
// >= 100 ref ops whose unref count diverges - the deterministic invariant
// for the lost-reference family (the refbalance churn test asserts an
// empty report). Defined in memdbg.cc.
void DumpRefBalanceReport();

// Constant-pointer audit (forensic builds, AL_CONST_AUDIT): StabilizeConstants
// registers every VM-stable constant string pointer; InstLoadConst's raw
// Intern fallback checks membership so a pointer that bypassed stabilization
// busts with its (code, offset) identity BEFORE ASan aborts inside strlen.
void ConstAuditAdd(const void *str);
bool ConstAuditOn();
bool ConstAuditLive(const void *str);
void BustConstantDangle(uint32_t codeIdx, uint32_t constIdx, const void *str);

// Per-round accounting snapshot (built by the collector; see RecordGcRound).
// kind: 0 = full collect round, 1 = drain-only round (deferred frees +
// trapped-page release, no mark/sweep).
struct GcRoundAccounting {
  uint8_t kind = 0;
  // Victim classification (collect rounds): unmarked objects freed with
  // refcount already 0 (acyclic garbage the rc path missed - transient
  // windows only), freed with rc > 0 (true cycles / verdict-condemned), kept
  // on grace this round, kept by the holder-island verdict.
  uint64_t freedTotal = 0;
  uint64_t freedRcZero = 0;
  uint64_t freedRcPositive = 0;
  uint64_t gracedCount = 0;
  uint64_t keptAliveCount = 0;
  // FULL-mode victims kept WITHOUT a proven-alive verdict (batch edge-cap
  // overflow): left uncached, re-verdicted next round.
  uint64_t verdictAmbiguous = 0;
  // Phase wall times (steady-clock ms; 0 when not measured).
  int64_t rootsMs = 0;
  int64_t markMs = 0;
  int64_t sweepMs = 0;
  int64_t adjustMs = 0;
  int64_t reapMs = 0;
  int64_t verifyMs = 0;
  int64_t drainMs = 0;
  // Cycle-collector rounds: newborn-prune time, candidate snapshot size,
  // visited subgraph size, reclaimed island size.
  int64_t pruneMs = 0;
  uint64_t candidates = 0;
  uint64_t cycleVisited = 0;
  uint64_t cycleIsland = 0;
  // Cycle rounds where the conservative cross-check dropped the island:
  // how many members carried a destroy claim vs an rc snapshot mismatch at
  // check time (non-exclusive; zero both when the island was reclaimed).
  uint64_t islandDropClaimed = 0;
  uint64_t islandDropRcMismatch = 0;
  // Cumulative newborn-prune abandonments: objects still carrying their
  // birth pin at prune time with rc==1 (pin unit only, no holder took a
  // first reference). The prune keeps the unit outstanding by design -
  // native handout windows may borrow the object without a refcount edge -
  // so these stay allocated until teardown. A nonzero cumulative count on
  // a pure-allocation churn workload (no exceptions, no native handouts)
  // means the abandon path fires on a non-exception shape, and the
  // "bounded and rare" premise behind the leak-until-teardown verdict no
  // longer holds for that shape.
  uint64_t abandonedNewborns = 0;
  // Snapshot entries naming an address already visited this round (the
  // per-entry pin subtraction then applies twice to one node).
  uint64_t islandDupEntries = 0;
  // Root-anchor census (cycle rounds): visited nodes directly named by a C++
  // root structure, and how many of them the math would have killed (the
  // census saved). Nonzero saved counts name live anchor-accounting drift -
  // every event is a trial-deletion math failure the census caught.
  uint64_t censusNamed = 0;
  uint64_t censusSaved = 0;
  // Candidate snapshot pins released at the round tail (processed entries
  // whose flag was still set). Compared against `candidates`, this is the
  // pin-latency ledger: releases lagging buffering = pinned live-floor ratchet.
  uint64_t pinReleases = 0;
  int64_t totalMs = 0;
};

// GC round ring push (called from GcCollector::Collect; the ring and the
// crash-dump replay emitter live in memdbg.cc).
void RecordGcRound(const GcRoundAccounting &acc, uint64_t sharedNodes, uint64_t pages);

// One module-namespace island member's verdict inputs, captured by value at
// record time (the header is freed right after - no pointers may survive).
struct CycleIslandNs {
  char name[40];  // className prefix, NUL-padded
  int64_t rc = 0;
  int64_t internalIn = 0;
  int64_t claimed = 0;
};

// Cycle-collector island verdict ring push (called from CycleRound when the
// round selected a non-empty island). ALWAYS ON - once-only crashes must find
// the verdict math in their dump, not depend on an env flag that was off when
// the fault happened. Records the member count, the reclamation verdict and
// up to three module-namespace members with their exact liveness-math inputs.
void RecordCycleIsland(int64_t steadyMs, uint64_t members, bool freed, const CycleIslandNs *nss, size_t nsCount);

// Global recent-frees ring (forensic builds): every slab Free records the
// released node so a dead-object bust can replay WHEN the memory was freed
// across all threads - the per-thread slab-op ring only ever shows the
// faulting thread's own view. Backed by a fixed ring in memdbg.cc.
// SetRecordFreePath tags the calling free path (0 = refcount destroy path,
// 1 = GC sweep) so the ring can attribute each free; the sweep marks the
// window around its FreeObject pass, nested refcount frees inside that
// window are not possible (finalizer refcounts are pinned first).
void RecordFree(uint64_t node);
void SetRecordFreePath(uint8_t path);

// Stamp the destroying frame into the free records: the GcUnref destroy
// branch captures the calling VM frame (code index + pc) through the same
// accessor RecordRefOp uses, so a dead-object bust names the freeing frame
// even when the per-ref ring has rolled over before the free. hasFrame ==
// false prints `native` (threads outside a VM slice; sweep windows clear the
// stamp when they open so their frees are not mislabeled with a stale
// mutator frame).
void SetRecordFreeFrame(uint32_t code, uint32_t pc, bool hasFrame);

// Sweep-live ring (forensic builds): SweepPhase records every unmarked
// non-string object it frees whose refcount is still positive. A positive
// count on a swept object is either a reference cycle (legitimate - mark-
// sweep exists to collect those) or a live holder invisible to the mark
// roots (the stale-slot bug class: the sweep frees the object, the holder's
// later slot op unrefs freed memory). The ring lets a subsequent dead-object
// bust tell the two apart by naming which nodes were swept with live counts.
void RecordSweepLive(uint64_t node, uint64_t count, const char *className);

}  // namespace memdbg
}  // namespace vm
}  // namespace lang

#endif  // __VM_MEMDBG_H__
