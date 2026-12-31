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

#ifndef __VM_GC_COLLECTOR_H__
#define __VM_GC_COLLECTOR_H__

#include "vm/gc_rc.h"
#include "vm/gc_slab.h"

#include <chrono>
#include <unordered_set>

namespace lang {
namespace vm {

// ========== GcLastCollect: explicit-collect result surface ==========

// Result record of the most recent EXPLICIT collect (the upcoming gc module's
// stats surface reads it; nothing automatic writes here). Written by the
// request-registration path (refused / deferred) and the collection epilogue
// (completed / truncated), read under lastCollectMutex_.
struct GcLastCollect {
  enum class State {
    kNone,       // no explicit collect recorded yet
    kCompleted,  // the convergence loop finished: the last round reclaimed
                 // nothing and every queue was empty
    kTruncated,  // the round cap fired while rounds still reclaimed or queues
                 // still held work (ambiguous-verdict shapes
                 // keep a full round busy forever)
    kDeferred,   // registered inside a GcGuard window - the guard holder never
                 // reaches a safepoint until the guard ends, so the round
                 // waits; the state overwrites to completed/truncated when
                 // the convergence loop finishes
    kRefused     // no scheduler (pre-Run construction) or teardown: nothing
                 // was requested
  };
  static const char *StateName(State s) {
    switch (s) {
      case State::kCompleted:
        return "completed";
      case State::kTruncated:
        return "truncated";
      case State::kDeferred:
        return "deferred";
      case State::kRefused:
        return "refused";
      case State::kNone:
        break;
    }
    return "none";
  }
  State state = State::kNone;
  GcRoundKind kind = GcRoundKind::kDrain;
  int rounds = 0;          // rounds the convergence loop ran (0 for refused)
  uint64_t freed = 0;      // objects reclaimed across those rounds
  int64_t startedMs = 0;   // steady-clock ms at registration
  int64_t durationMs = 0;  // registration -> convergence end (0 for refused)
};

// ========== Diagnostic rounds (the gc module's read-only surface) ==========

// Operations a diagnostic round can run. All are read-only: the round
// observes the quiesced heap at the barrier and reports; nothing is
// reclaimed (findCycles records the island groups the trial-deletion verdict
// found instead of freeing them).
enum class GcDiagOp { kNone, kAudit, kFindCycles, kRetainers, kSnapshot, kDiff, kAuditObject, kRcAudit };

// One (type, class) histogram bucket.
struct GcDiagTypeCount {
  int type = 0;           // GcType
  std::string className;  // objects: the instance's class name; else ""
  uint64_t count = 0;
};

// One referencing site named by retainers/auditObject.
struct GcDiagHolder {
  std::string kind;    // "frame" / "heap" / "native" / "upvalue" / "argument"
  std::string detail;  // coro/function/pc, holder type+class, registry site
};

// One island group (findCycles).
struct GcDiagIsland {
  uint64_t members = 0;
  std::vector<GcDiagTypeCount> byType;
};

// The round's report, handed back to the requesting thread.
struct GcDiagResult {
  GcDiagOp op = GcDiagOp::kAudit;
  bool ok = false;
  std::string error;
  // kAudit / kSnapshot / kDiff: the unreachable-retained (audit) or live
  // (snapshot/diff) histogram, plus the unreachable total.
  uint64_t unreachable = 0;
  std::vector<GcDiagTypeCount> histogram;
  // kFindCycles
  uint64_t islandCount = 0;
  std::vector<GcDiagIsland> islands;
  // kRetainers / kAuditObject
  uint64_t refcount = 0;
  int64_t expectedIn = -1;
  std::vector<GcDiagHolder> holders;
  // kSnapshot: the archive id (kDiff's argument).
  uint64_t snapshotId = 0;
  // kRcAudit: the ledger diff over every non-interned, non-namespace heap
  // object - rc minus the enumerable strong units (root slots, heap child
  // edges, collector pins). rc > expected names a non-enumerable C++ holder
  // (the dangling-unit signal); rc < expected names bookkeeping damage.
  // rc <= 0 objects skip (destroy claims in flight own their edges).
  uint64_t rcAudited = 0;
  uint64_t rcUnaccounted = 0;
  uint64_t rcCorrupt = 0;
  uint64_t rcEdges = 0;                        // total enumerable units counted (informational)
  std::vector<GcDiagTypeCount> rcCorruptHist;  // (type, class) of the corrupt set
  // The first unaccounted objects with their named holders (bounded; the
  // calibration surface - each row is {type, class, rc, expected, holders}).
  struct RcAuditSample {
    int type = 0;
    std::string className;
    int64_t rc = 0;
    int64_t expected = 0;
    uint32_t flags = 0;  // sweepGrace bits at sample time (pin arbitration state)
    std::vector<std::string> holders;
  };
  std::vector<RcAuditSample> rcUnaccountedSamples;
  std::vector<RcAuditSample> rcCorruptSamples;  // bounded mirror for the corrupt set
};

// An archived live-set histogram (gc.snapshot / gc.diff).
struct GcDiagSnapshot {
  uint64_t id = 0;
  uint64_t total = 0;
  std::vector<GcDiagTypeCount> histogram;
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
  // Explicit-collect convergence bound: how many pipeline-drain passes one
  // collect runs before leftover chain links wait for the next round. Deep
  // data-child chains beyond the bound self-heal exactly as they did before
  // the convergence existed.
  static constexpr int kExplicitCollectDrainPasses = 8;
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
    if (obj->type < GcType_Count) {
      liveByType_[static_cast<size_t>(obj->type)].fetch_add(1, std::memory_order_relaxed);
    }
    // Allocation-site tracking (AL_GC_SITES, off in production): one cached
    // tier load on the skip path. The site context (frame code/pc or the
    // caller's RA) is read inside.
    RecordAllocSite(obj);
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

  // O(1) per-type live count (see liveByType_). Out-of-range reads 0.
  uint64_t LiveCountOfType(GcType type) const {
    return type < GcType_Count ? liveByType_[static_cast<size_t>(type)].load(std::memory_order_relaxed) : 0;
  }

  // --- per-class live counters (see classCounterId on Object) ---
  //
  // Classes get a dense id at definition time (InstDefineClass ->
  // RegisterClassCounterId); instance creation stamps it onto the Object and
  // bumps the counter, FreeObject drops it again. Counters live in chunks of
  // atomics published through atomic slots, so the increment path (hot: every
  // instance creation) reads its chunk without a lock; only chunk creation
  // serializes. Id 0 is the unclassified bucket - it is never counted, so
  // native/module-namespace/adapter objects stay out of the per-class surface.
  static constexpr size_t kClassCounterChunkSize = 256;
  static constexpr size_t kClassCounterMaxChunks = 64;  // 16384-class cap
  struct ClassCounterChunk {
    std::array<std::atomic<uint64_t>, kClassCounterChunkSize> v{};
  };

  // Allocate the next dense class-counter id. 0 when the cap is hit (the
  // class stays unclassified; a one-time warning names the limit). The class
  // name rides along for the growth alarm's report.
  uint32_t RegisterClassCounterId(const std::string &className) {
    const uint32_t id = classIdAlloc_.fetch_add(1, std::memory_order_relaxed) + 1;
    if (id > kClassCounterMaxChunks * kClassCounterChunkSize) {
      WarnClassCounterCap();
      return 0;
    }
    const size_t chunkIdx = (id - 1) / kClassCounterChunkSize;
    if (classCounterChunks_[chunkIdx].load(std::memory_order_acquire) == nullptr) {
      std::lock_guard<std::mutex> lock(classCounterChunkMutex_);
      if (classCounterChunks_[chunkIdx].load(std::memory_order_relaxed) == nullptr) {
        classCounterChunks_[chunkIdx].store(new ClassCounterChunk(), std::memory_order_release);
      }
      classCounterNames_[id] = className;
    }
    return id;
  }

  // One-time cap warning (defined in gc.cc; headers stay logger-free).
  void WarnClassCounterCap();

  // Counter increment (instance creation; id != 0 guaranteed by the stamp
  // sites). The chunk is published by RegisterClassCounterId before any
  // instance of the class can exist.
  void AddClassLive(uint32_t id) {
    auto *chunk = classCounterChunks_[(id - 1) / kClassCounterChunkSize].load(std::memory_order_acquire);
    chunk->v[(id - 1) % kClassCounterChunkSize].fetch_add(1, std::memory_order_relaxed);
  }

  // Counter decrement (FreeObject, before the Object destructor runs).
  void ReleaseClassLive(uint32_t id) {
    auto *chunk = classCounterChunks_[(id - 1) / kClassCounterChunkSize].load(std::memory_order_acquire);
    chunk->v[(id - 1) % kClassCounterChunkSize].fetch_sub(1, std::memory_order_relaxed);
  }

  // Current live count for a class id (0 for the unclassified id).
  uint64_t ClassLiveCount(uint32_t id) const {
    if (id == 0) {
      return 0;
    }
    auto *chunk = classCounterChunks_[(id - 1) / kClassCounterChunkSize].load(std::memory_order_acquire);
    return chunk->v[(id - 1) % kClassCounterChunkSize].load(std::memory_order_relaxed);
  }

  // --- AL_GC_WATCH per-round delta print (see EmitClassWatch) ---
  struct GcClassWatchEntry {
    std::string name;
    uint32_t id{0};  // resolved lazily at the first emit; 0 = unresolved
    uint64_t last{0};
    bool warned{false};
  };
  // Per-round per-class delta print for the AL_GC_WATCH class list. Called at
  // the same round-epilogue funnels as EmitStatsTrace; env-gated inside.
  void EmitClassWatch();

  // --- steady-state growth alarm (AL_GC_GROWTH_ALARM=on, default off) ---
  //
  // Sliding window over the per-class counters at round boundaries: when a
  // class's live count grew monotonically (non-decreasing across every
  // consecutive round in the window) by at least kGrowthAlarmMinDelta over
  // kGrowthWindowRounds rounds, emit a one-shot [GCGROWTH] line. The fired
  // set keeps each class silent after its first warning (ring + one-shot
  // discipline; the alarm is a leak detector, not a progress bar).
  static constexpr size_t kGrowthWindowRounds = 10;
  static constexpr uint64_t kGrowthAlarmMinDelta = 100;
  // Round-boundary window maintenance + one-shot emission. Called at the
  // same funnels as EmitClassWatch; a no-op unless the env gate is on.
  void EmitGrowthAlarm();

  // --- exit leak canary (see gc_canary.cc) ---
  //
  // Teardown census over the residual heap on the normal-completion path:
  // enabled by AL_GC_LEAKCANARY=1, armed when VM::Run completes normally,
  // and run by ReleaseAll between the deferred drains and the registry
  // invalidation. Panic/error exits (EmergencyReleaseAll) never arm it.
  // The report lands in the crash dump dir (alang_gc_leakcanary.log); the
  // format is frozen (version field in the header) - the CI fingerprint
  // gate diffs it.
  //
  // ~VM must capture the native-held registry BEFORE clearing it (the
  // clears precede ReleaseAll); the census classifies the remaining heap
  // into cycle islands / dangling-rooted components (rc > internal edges -
  // the non-enumerable C++ holder signal) / by-design retained sets
  // (interned, module namespaces, everything reachable from either).
  void CaptureLeakCanaryNativeHeld();  // ~VM, before the registry clears
  void ArmLeakCanary();                // VM::Run normal completion
  void RunLeakCanaryCensus();          // ReleaseAll, gated on armed
  // Embedder switches (VM::SetGcLeakCanary / SetGcLeakCanaryReportPath):
  // enable the census without the env var and override the report file
  // path (empty = the crash dump dir default). Serialized so an embedder
  // thread can flip them while the teardown census reads.
  void EnableLeakCanary(bool on) {
    std::lock_guard<std::mutex> lock(leakCanaryCfgMutex_);
    leakCanaryEmbed_ = on;
  }
  void SetLeakCanaryReportPath(const std::string &path) {
    std::lock_guard<std::mutex> lock(leakCanaryCfgMutex_);
    leakCanaryReportPath_ = path;
  }
  // Effective gate: env default OR the embedder switch.
  bool LeakCanaryWanted();

  // --- allocation-site tracking (see gc_sites.cc) ---
  //
  // Three tiers (AL_GC_SITES=full|sample|off, default off - production runs
  // no recording and pays one cached-tier load per allocation):
  //   full   - every allocation records its creation site (dev sessions;
  //            a mutex-guarded map insert per allocation),
  //   sample - 1/N allocations record (AL_GC_SITES_N, default 256; per-
  //            thread counter, no cross-thread state on the skip path),
  //   off    - no recording.
  // Sites: ALang allocations key on the creating frame's (codeIndex, pc) -
  // the report resolves them to source lines; C++ allocations key on the
  // GcNew call's return address (function-level granularity). The per-object
  // map is bounded by the live set (entries erase at free); the site
  // registry is dedup'd and capped (overflow aggregates into one bucket).
  void RecordAllocSite(GcHeader *h);                       // RegisterObject, gated tiers
  void EraseAllocSite(GcHeader *h);                        // FreeObject, gated tiers
  uint32_t AllocSiteOf(GcHeader *h);                       // 0 = unknown
  std::string DescribeAllocSite(uint32_t siteId, VM *vm);  // "file:line" / "native+0x.."
  void InitAllocSiteTracking();                            // ctor-time env parse

  // Canary holder probes: C++ registry membership for the dangling-root
  // report (see gc_canary.cc NameDanglingHolders).
  bool CandidateRegistryContains(GcHeader *h) {
    std::lock_guard<std::mutex> lock(candidateMutex_);
    for (const auto &e : candidateDeque_) {
      if (e.h == h) {
        return true;
      }
    }
    return false;
  }
  bool NewbornRegistryContains(GcHeader *h) {
    std::lock_guard<std::mutex> lock(newbornMutex_);
    for (const auto &e : newbornPendingList_) {
      if (e.h == h) {
        return true;
      }
    }
    return false;
  }

  // Live-counter accessors for the gc module's stats surface.
  // Abandoned newborns: prune kept their birth pins (running total).
  uint64_t AbandonedNewbornCount() const { return abandonedNewborns_.load(std::memory_order_relaxed); }
  // Pending data-child pin releases currently queued (see DeferDataChildRelease).
  size_t PendingDataReleaseCount() {
    std::lock_guard<std::mutex> lock(dataReleaseMutex_);
    return pendingDataReleases_.size();
  }

  // --- explicit collect result surface (see GcLastCollect) ---
  // Registration note (RequestExplicitCollect): resets the record; a request
  // born inside a GcGuard window is deferred by construction.
  void NoteExplicitCollectRegistered(GcRoundKind kind, bool deferred) {
    std::lock_guard<std::mutex> lock(lastCollectMutex_);
    lastCollect_ = GcLastCollect{};
    lastCollect_.state = deferred ? GcLastCollect::State::kDeferred : GcLastCollect::State::kNone;
    lastCollect_.kind = kind;
    lastCollect_.startedMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
  }
  // Refusal note: no scheduler (pre-Run construction) or teardown - nothing
  // was requested, no round can ever follow.
  void NoteExplicitCollectRefused(GcRoundKind kind) {
    std::lock_guard<std::mutex> lock(lastCollectMutex_);
    lastCollect_ = GcLastCollect{};
    lastCollect_.state = GcLastCollect::State::kRefused;
    lastCollect_.kind = kind;
  }
  // Epilogue note, once per convergence round (the collector's own barrier
  // thread). Accumulates the counters; the STATE is only written when the
  // loop ENDS (truncated here, completed via NoteExplicitCollectConverged) -
  // an intermediate round must not flash "completed" at an observer while
  // more rounds are still pending.
  void NoteExplicitCollectRoundDone(GcRoundKind kind, int rounds, uint64_t freedThisRound, bool truncated) {
    std::lock_guard<std::mutex> lock(lastCollectMutex_);
    lastCollect_.kind = kind;
    lastCollect_.rounds = rounds;
    lastCollect_.freed += freedThisRound;
    if (truncated) {
      lastCollect_.state = GcLastCollect::State::kTruncated;
      lastCollect_.durationMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count() -
        lastCollect_.startedMs;
    }
  }
  // The convergence loop finished within the cap: the last round reclaimed
  // nothing and every queue drained.
  void NoteExplicitCollectConverged(GcRoundKind kind, int rounds) {
    std::lock_guard<std::mutex> lock(lastCollectMutex_);
    lastCollect_.state = GcLastCollect::State::kCompleted;
    lastCollect_.kind = kind;
    lastCollect_.rounds = rounds;
    lastCollect_.durationMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count() -
      lastCollect_.startedMs;
  }
  GcLastCollect SnapshotLastCollect() const {
    std::lock_guard<std::mutex> lock(lastCollectMutex_);
    return lastCollect_;
  }
  // Freed volume of the MOST RECENT round and its kept-without-verdict
  // count (the explicit collect's convergence progress signal; read by the
  // barrier's collector thread right after EndSweep - same thread that
  // wrote roundAcc_, so no synchronization is needed).
  uint64_t LastRoundFreedTotal() const { return roundAcc_.freedTotal; }
  uint64_t LastRoundVerdictAmbiguous() const { return roundAcc_.verdictAmbiguous; }
  // Graced count of the MOST RECENT round: unmarked rc>0 objects kept on
  // the two-round sweep grace. A nonzero count means the NEXT round re-exams
  // them (true cycles get collected on the third unmarked round) - the
  // convergence loop must not stop while a grace backlog is outstanding.
  uint64_t LastRoundGracedCount() const { return roundAcc_.gracedCount; }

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
  // Queue a closure for deferred upvalue tracing without a wrapping Slot
  // (native-held closures from the root registry - the closure is C++ memory
  // and there is no slot to trace).
  void TraceCallableExt(CallableExt *ext);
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

  // Method-form __finalize dispatch (the deferred-finalize pipeline):
  //
  // The destroy cascade cannot run an ALang method inline (the earlier
  // attempt dead-locked the frame-release ordering: the cascade frees the
  // object while a caller frame slot still holds it). FinalizeOrDefer is the
  // cascade hook: native-handle finalizers run inline exactly as before,
  // method-form finalizers park the whole cascade - the queue retains one
  // refcount unit (the object and its attribute slots stay intact; the
  // retained unit also keeps every child alive through the rc arithmetic,
  // so no condemnation pass can free a partner out from under the queued
  // method) and the caller skips UnrefChildSlots/FreeObject.
  //
  // The drain runs at mutator-side safe points (RunCoroSlice entry, an
  // explicit collect request, VM teardown): each entry runs its method via
  // the nested call driver, then drops the queue's unit so the ordinary
  // cascade completes the destruction. Condemnation passes that cannot
  // defer (island members die with their cycle partners inside one pinned
  // pass; EndSweep-drain entries may already name freed partners) keep the
  // native inline behavior and are counted as diagnostic skips.
  bool FinalizeOrDefer(GcHeader *obj);
  // Route the destroy after the __finalize forms have run: dispatch the
  // object's native-data wrap bindings (the module API's Wrap entry -
  // CallFinalizer is the single dispatch point) and cancel the destroy when
  // a binding resurrected the object (a Retain took a real reference past
  // zero). With module attribute locks engaged the destroy defers to the
  // finalize drain - wrap finalizers call module API entries that take the
  // container lock, and running them inline inverts the fixed
  // container-then-globals lock order (the same rule the native __finalize
  // form applies). Objects without the kNativeWrapFlag header bit pay one
  // relaxed load and cascade straight through.
  bool RouteDestroyAfterFinalize(GcHeader *obj);
  // Native-handle __finalize leg (extracted from CallFinalizer so the
  // cascade hook can dispatch on an already-resolved slot without a second
  // attrs Find).
  void RunNativeFinalizer(Object *o, const Slot &fnSlot);
  // EndSweep-drain variant: a sweep-deferred entry's slots may name partners
  // the round's sweep already freed, so the dead-target slots are cleared
  // (degrade-to-clear via the active t_endSweepDeadSet) before the cascade
  // parks. Returns false when the caller must cascade inline (native form).
  bool DeferSweepFinalize(GcHeader *obj, const std::unordered_set<GcHeader *> &dead);
  // Clear the attribute slots of one parked finalize member that point into
  // the round's dead set. Shared by the EndSweep drain and the full-mode
  // sweep extraction, so both queue faces apply the same discipline: the
  // queued method must never read a partner this round freed, and the
  // completion cascade must not unref it either. Live targets keep their
  // slot units untouched.
  void ClearDeadPartnerSlots(GcHeader *obj, const std::unordered_set<GcHeader *> &dead);
  // Drain entries queued by FinalizeOrDefer. Must run OUTSIDE any barrier
  // window (it executes ALang code); no-op when nothing is queued.
  void DrainPendingFinalizes();
  // Mark-root snapshot for the finalize pipeline: entries waiting in the
  // queue and the entry currently being drained. Their retained GcRef units
  // only stop the refcount path; a mark-sweep round ignores rc and would
  // otherwise free a queued member before its finalizer runs (the drain then
  // unrefs a dead slot).
  std::vector<GcHeader *> SnapshotPendingFinalizeRoots();
  // Teardown helper: enqueue every still-live object carrying a method-form
  // __finalize so the drain runs their finalizers while the heap is fully
  // coherent, before ReleaseAll's wholesale pass. The drain must run after
  // this (and repeat until the queue empties - finalizers may drop further
  // method-form objects).
  void QueueLiveMethodFinalizers();
  bool HasPendingFinalizes() const { return pendingFinalizeCount_.load(std::memory_order_acquire) != 0; }
  // Flag + retain one unit + append under the mutex (shared by all three
  // enqueue faces).
  void EnqueueFinalizeEntry(GcHeader *h);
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
  // The EndSweep drain body, callable on its own: the explicit full collect
  // converges the deferred-destroy + data-release pipelines within one call
  // (a drained entry's cascade defers the next pipeline link, so one pass
  // per round otherwise leaves the chain to the following rounds). The
  // caller owns the t_endSweepDeadSet thread_local around the call.
  void DrainDeferredDestroys();
  // Loop both pipelines to a fixed point (bounded passes): every automatic
  // round body and the explicit collect converge their whole deferred chain
  // instead of advancing one link per round. The caller owns the
  // t_endSweepDeadSet thread_local around the call (nullptr outside a
  // mark-sweep round: no freed-member set applies).
  void DrainPipelinesToFixpoint();
  // The drain's active freed-member set (degrade-to-clear for slot releases
  // naming partners the sweep freed this round). Defined in gc_destroy.cc;
  // EndSweep and the explicit collect's convergence passes own it.
  static thread_local const std::unordered_set<GcHeader *> *t_endSweepDeadSet;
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
  // Explicit-collect arrival marker (the dispatch loop's cadence check): set
  // on the REGISTERING thread by RequestExplicitCollect so its next cadence
  // window forces a barrier arrival (statement-level gc.collect) instead of
  // waiting for the slice boundary. The flag clears when no explicit work is
  // outstanding any more (the convergence consumed the request here or via
  // another thread's rounds); deferral windows (GcGuard active, nested
  // native callback) keep it armed for a later cadence.
  static thread_local bool t_explicitCollectArrive;
  static void ArmExplicitCollectArrive() { t_explicitCollectArrive = true; }
  static bool ExplicitCollectArrivePending() { return t_explicitCollectArrive; }
  static void ClearExplicitCollectArrive() { t_explicitCollectArrive = false; }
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
    // Pin every rooted object in every mode (balanced pair with
    // RemoveTempRoot): the guard's unit is what keeps the object alive while
    // the creating code still holds no other reference to it. FULL mode used
    // to rely on marked=true alone, but the RC eager-free path (a decrement
    // to zero) destroys immediately without consulting marks: a handler
    // whose own tail unref consumed the last real unit while the guard
    // lived (map/filter's snapshot list) freed the object under the
    // registration, and the next mark walk read the dead header from this
    // registry (use-after-poison at MarkPush). A temp-rooted half-built
    // container may safepoint (sorted() key comparator, nested callbacks) -
    // without the pin the barrier prune would treat its birth-pin-only
    // newborn as abandoned and destroy it under the still-running creator.
    if (h != nullptr) {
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
  // Entry count of the candidate buffer (same lock-free read as above).
  size_t QueuedCandidateCount() { return candidatePending_.load(std::memory_order_relaxed); }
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
    // A remove whose header is not registered is a no-op (the guard contract
    // pinned by tests/ut/gc_pool): the unref below balances the pin that
    // AddTempRoot took for THIS registration, so dropping it for a foreign
    // remove would consume a reference the registry never holds - with the
    // birth pin at the RC floor that destroys a live object and the caller's
    // next use of the header is a use-after-free (observed as the Windows
    // fail-fast 0xC0000409 in the gc_pool unit test).
    // Drop the registry entry BEFORE releasing the pin: the unref may drive
    // rc to zero (an abandoned newborn whose birth pin the first-ref ticket
    // already released) and destroy the object on this thread - the normal
    // RC path, and no mark walk can be reading the registry concurrently
    // (rounds run only with every ALang-executing thread parked at the
    // barrier, and this thread is executing).
    bool erased = false;
    {
      std::lock_guard<std::mutex> lock(tempRootsMutex_);
      for (size_t i = tempRoots_.size(); i > 0; --i) {
        if (tempRoots_[i - 1] == h) {
          tempRoots_.erase(tempRoots_.begin() + (i - 1));
          erased = true;
          break;
        }
      }
    }
    if (erased && h != nullptr) {
      // No-candidate: dropping the collector's own pin is bookkeeping, not a
      // mutator decrement.
      GcUnrefNoCandidate(h);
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
  // The explicit collect's cycle round: identical plumbing, but the seed set
  // comes from a root-mark walk (GcMarkRoots + the unmarked set) instead of
  // the candidate buffer, so gc.collect("cycle") works in every process mode
  // as the user's break-a-cycle tool. Newborn-pinned objects stay in the
  // newborn net's jurisdiction (kept until teardown - their C++ creator may
  // hold them without a refcount edge); candidate-pinned unmarked objects
  // enter the walk unpinned, so their collector pin reads as external margin
  // (alive-biased - the automatic rounds process them later). The flat cycle
  // table IS the independent visited storage - no header pollution. Defined
  // in gc_cycle.cc.
  void ExplicitCycleRound();
  // Shared cycle-round plumbing (the trial-deletion ALGORITHM lives in
  // RunTrialDeletion; these are only the round preamble and epilogue). Both
  // CycleRound and ExplicitCycleRound bracket their seed walk with them.
  void CycleRoundHead();
  void CycleRoundTail(int64_t roundStart);
  // Diagnostic round (the gc module's read-only surface; defined in
  // gc_diag.cc): runs the PENDING diagnostic op (see RequestDiag) against the
  // quiesced heap and hands the report to the requesting thread. The round
  // is a single barrier pass - no convergence.
  void DiagRound();
  // Registers a diagnostic op for the next kDiag round. Returns false (with
  // err set) when a diagnostic is already in flight - diagnostic rounds are
  // single-flight, the caller reads the previous report first.
  bool RequestDiag(GcDiagOp op, GcHeader *target, uint64_t arg, std::string *err);
  // Takes the finished diagnostic report (clears it). When no round has run
  // yet, returns an empty ok=false result WITHOUT touching the staged
  // request (the round still runs later; gc.result() takes it then).
  GcDiagResult TakeDiagResult();
  // True when a diagnostic request is staged and its round has not run.
  bool DiagStaged();
  // True when a report is finished and not yet taken.
  bool DiagReportReady();
  // A buffered candidate: header + the registry epoch at buffer time (VM
  // teardown entries are discarded wholesale) + the slot's candidate
  // generation at buffer time (CandidateGenOf - freed-then-reused slot
  // identity at round time; see the eager-death floor). The trial-deletion
  // seed type (RunTrialDeletion below). `pinned` marks a BufferCandidate
  // seed: the rc snapshot subtracts its pin unit and the round tail releases
  // it. The explicit collect's root-mark seeds (unmarked objects, no
  // collector pin) carry pinned=false - no unit to subtract or release, and
  // the island cross-check expects no +1.
  struct CandidateEntry {
    GcHeader *h;
    uint64_t epoch;
    uint16_t gen;
    bool pinned = true;
  };
  // The trial-deletion core over one seed batch: seed validation (identity,
  // generation, candidate flag), BFS closure, root-anchor census + liveness
  // fixpoint, island verdict + reclamation, snapshot-pin release and
  // budget-deferred requeue. CycleRound feeds it the candidate-buffer slice
  // (epoch captured after the prune; roundStart for the island breadcrumbs);
  // the explicit collect's root-mark walk feeds it the unmarked set through
  // the same seam. Defined in gc_cycle.cc.
  void RunTrialDeletion(const std::vector<CandidateEntry> &seed, uint64_t epoch, int64_t roundStart);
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
  // True when the deferred-destroy queue still holds entries. The queue is
  // guarded by its own mutex (a thread inside a native call may defer a
  // destroy while the collector drains), so the pipeline exit tests read it
  // through this accessor.
  bool HasDeferredDestroys();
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
    InitAllocSiteTracking();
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
  // Per-type live counters (O(1) stats): maintained at the same sites as
  // liveCount_ - RegisterObject / FreeObject - so the exactness discipline
  // matches (FreeObject's unknown-type default branch returns early without
  // decrementing, mirroring liveCount_'s asymmetry). Read by the [GCSTATS]
  // sampler and the gc module's stats surface.
  std::array<std::atomic<uint64_t>, static_cast<size_t>(GcType_Count)> liveByType_{};
  // Per-class counter storage (see RegisterClassCounterId): chunks are
  // published through atomic pointer slots so the hot increment path is
  // lock-free; chunk creation and the cap warning serialize on the mutex.
  // Chunks are process-lifetime (never freed, like the rest of the collector).
  std::atomic<ClassCounterChunk *> classCounterChunks_[kClassCounterMaxChunks] = {};
  std::mutex classCounterChunkMutex_;
  std::atomic<uint32_t> classIdAlloc_{0};
  bool classCounterCapWarned_{false};
  // class id -> class name (for the growth alarm's report); written once per
  // class under classCounterChunkMutex_, read from the barrier collector.
  std::unordered_map<uint32_t, std::string> classCounterNames_;
  // Growth-alarm state (see EmitGrowthAlarm): the ring holds the per-class
  // snapshots of the last kGrowthWindowRounds rounds (non-zero classes only);
  // everything here is touched only from the barrier collector thread.
  std::vector<std::unordered_map<uint32_t, uint64_t>> growthRing_;
  size_t growthRoundsSeen_{0};
  std::vector<uint32_t> growthFired_;
  bool growthAlarmOn_{false};
  bool growthAlarmParsed_{false};
  // Exit leak canary state (see gc_canary.cc): armed at VM::Run's normal
  // return; the native-held snapshot is taken in ~VM before the registry
  // clears and consumed by the census inside ReleaseAll. Site tags are
  // static literals (module_api.cc's insertion paths), so holding the
  // pointers past the registry clear is safe.
  std::atomic<bool> leakCanaryArmed_{false};
  std::vector<std::pair<GcHeader *, const char *>> leakCanaryNativeHeld_;
  mutable std::mutex leakCanaryCfgMutex_;
  bool leakCanaryEmbed_{false};
  std::string leakCanaryReportPath_;
  // Allocation-site tracking state (see gc_sites.cc): the per-object map
  // erases at free, so its size tracks the live set; the registry caps at
  // kMaxAllocSites distinct sites with one overflow bucket.
  static constexpr size_t kMaxAllocSites = 8192;
  // id -> creation site (ALang (code, pc) or native RA). 0 is reserved as
  // "unknown" so report consumers can skip unrecorded objects.
  struct SiteDesc {
    bool isNative;
    uint64_t code;  // ALang: codeIndex; native: the RA
    uint32_t pc;    // ALang only
  };
  std::mutex siteMutex_;
  std::unordered_map<GcHeader *, uint32_t> siteOf_;
  std::unordered_map<uint64_t, uint32_t> langSiteIds_;    // (code<<32)|pc -> id
  std::unordered_map<uint64_t, uint32_t> nativeSiteIds_;  // RA -> id
  std::vector<SiteDesc> siteDescs_;
  bool siteOverflowed_{false};
  int siteTier_{0};  // 0=off 1=full 2=sample (parsed once, see gc_sites.cc)
  int siteSampleN_{256};
  // AL_GC_WATCH state: names parsed once at the first emit, ids resolved
  // against codes_ then (classes are defined before the first GC round in
  // practice); mutated only from the barrier-collector thread (rounds are
  // serialized).
  std::vector<GcClassWatchEntry> classWatch_;
  bool classWatchParsed_{false};
  // Explicit collect result surface (see GcLastCollect): written by the
  // request-registration path and the collection epilogue, read by the gc
  // module's stats surface. Guarded by its own mutex - the writers live on
  // different threads (requester / barrier collector).
  mutable std::mutex lastCollectMutex_;
  GcLastCollect lastCollect_;
  // Diagnostic round state (see DiagRound / RequestDiag): the pending op +
  // target and the finished report. diagIslands_, when non-null, redirects
  // RunTrialDeletion's island verdict into a read-only record (findCycles).
  std::mutex diagMutex_;
  bool diagRequested_{false};  // registered, round not run yet
  bool diagInFlight_{false};   // a report is ready and not yet taken
  GcDiagOp diagOp_{GcDiagOp::kAudit};
  GcHeader *diagTarget_{nullptr};
  uint64_t diagArg_{0};
  GcDiagResult diagResult_;
  std::vector<GcDiagIsland> *diagIslands_{nullptr};
  std::vector<GcDiagSnapshot> diagSnapshots_;
  uint64_t diagSnapshotSeq_{0};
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
  // Sweep-phase cross-thread free deferral (see BeginSweep/EndSweep). Each
  // entry carries the slot generation captured at defer time: FreeObject
  // bumps the slot's generation on every free, so a drain entry whose
  // generation no longer matches names a slot that was freed (possibly
  // reused) after the defer - the destroy someone else already ran. The
  // comparison is the drain's O(1) liveness belt and, unlike the ASan
  // shadow probe, does not depend on MemDebug being on.
  struct DeferredFreeEntry {
    GcHeader *header;
    uint16_t gen;
  };
  std::atomic<bool> sweeping_{false};
  std::mutex deferMutex_;
  std::vector<DeferredFreeEntry> deferredFrees_;
  // The consumed set for the deferred-destroy drain: the sweep's freed
  // members plus everything the drain cascade itself released. The drain
  // points t_endSweepDeadSet here, so a later entry sharing a child that an
  // earlier entry's cascade already consumed degrades its release to a
  // plain slot clear instead of re-releasing consumed memory (the
  // parallel-churn double-release window).
  std::unordered_set<GcHeader *> drainConsumed_;
  // True while DrainPipelinesToFixpoint runs its passes: the consumed-set
  // pointer stays installed across passes and the pipeline clears both on
  // exit. A direct drain call restores the old contract (the pointer is
  // cleared on return).
  bool drainPipelineActive_ = false;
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
  // Deferred method-finalize queue (FinalizeOrDefer / DrainPendingFinalizes).
  // Finalizers are rare, so entries go straight under the mutex - no TLS
  // batching like the data-release pipeline. pendingFinalizeCount_ mirrors
  // pendingFinalizes_ size for the lock-free "anything to do?" check on the
  // per-slice and per-collect hot paths.
  // The queue carries the slot generation captured at enqueue time, the same
  // ABA belt the deferred-free drain uses: FreeObject bumps the generation,
  // so an entry whose header generation no longer matches names a slot that
  // was freed (and possibly reused) after it was queued, and must retire
  // without a dispatch.
  struct FinalizeEntry {
    GcHeader *header;
    uint16_t gen;
  };
  std::mutex finalizeMutex_;
  std::vector<FinalizeEntry> pendingFinalizes_;
  // Entries moved out of the queue for the active drain. Kept visible to the
  // mark-root snapshot until each entry's finalizer has run: a GC round
  // triggered from inside the finalizer body must not free the object being
  // finalized or the siblings still waiting in this drain.
  std::vector<FinalizeEntry> inflightFinalizes_;
  bool finalizeDrainActive_{false};
  std::atomic<size_t> pendingFinalizeCount_{0};
  // Census for the condemnation passes that keep the native inline behavior
  // (island members, EndSweep-drain entries whose partners this round
  // already freed): AL_GC_STATS token "sweep" prints the tally.
  std::atomic<uint64_t> dbgFinalizeSkippedCondemned{0};
  // Round bookkeeping: prune/scan timings for the round accounting.
  int64_t pendingPruneMs_{0};
  int64_t pendingCycleMs_{0};
  int64_t pendingCandidates_{0};
};

}  // namespace vm
}  // namespace lang

#endif  // __VM_GC_COLLECTOR_H__
