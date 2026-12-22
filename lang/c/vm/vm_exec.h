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

#ifndef __VM_VM_EXEC_H__
#define __VM_VM_EXEC_H__

// Interpreter execution context extracted from vm.h: the per-thread
// VMExec state (frame stack, ip cache, JIT/slice/sysmon state) and
// the M:N CoroScheduler queues.

#include "vm/slot.h"
#include "vm/exceptions.h"
#include "vm/coro_types.h"
#include "vm/flat_hash_map.h"
#include "vm/gc.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csetjmp>
#include <deque>
#include <unordered_set>
#include <mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>
#ifndef _WIN32
#include <pthread.h>
#endif

namespace lang {
namespace jit {
struct Trace;
struct TraceRecorder;
}  // namespace jit
}  // namespace lang

namespace lang {
namespace vm {

// Instruction flight recorder switch (see VMExec::frameRec_): captures the
// executing (code, pc) of every slice claim so a dead-object bust names the
// exact instruction site. Default follows the build type: on in ASan and
// debug builds, off in release. AL_FRAME_REC=0/1 overrides the default.
inline bool FrameRecEnabled() {
  static const bool on = [] {
    const char *v = std::getenv("AL_FRAME_REC");
    if (v != nullptr && v[0] != '\0') {
      return v[0] != '0';
    }
    return memdbg::MemDebugOn();
  }();
  return on;
}

// Per-thread interpreter execution context. Every member here is touched by
// the instruction dispatch loop and its helpers; they live in one struct so
// the parallel scheduler (AL_CO_MAXPROCS > 1) can give each worker thread its own
// execution state while sharing one GC heap and one module/class metadata set.
// The JIT hot-path caches are per-executor on purpose: each worker records and
// compiles its own traces against the shared read-only Code objects.
struct VMExec {
  HeapFrame *currentCoro_ = nullptr;  // Tracks executing coroutine during RunCoroSlice
  // sliceDeadlineHit_ marks "this slice must end at the next loop-condition
  // check". It is consumed ONLY by the slice loop conditions - never read by
  // instruction handlers. This split matters: coroYieldRequested_ doubles as
  // the "native call yielded, resume will re-dispatch this instruction"
  // protocol flag (InstCallMethodImm erases a stack slot when it sees it), so
  // pre-setting it before instruction dispatch corrupts the operand stack of
  // normally-completing native calls.
  bool coroYieldRequested_{false};
  bool sliceDeadlineHit_{false};
  // Time-slice state. sliceDeadline_ is armed by RunCoroSlice (default
  // epoch = not armed: main-code dispatch loops skip deadline checks).
  // coroDeadlineBlown_ marks that a nested native callback (comparator,
  // mapper, ...) overstayed the deadline; the enclosing slice yields at its
  // next check instead of interrupting the callback mid-flight (forcing a
  // yield there would hand the native caller a bogus Void result).
  // Both are saved/restored by RunCoroSlice (nested slices from JIT method
  // calls must not leak state into the enclosing slice).
  std::chrono::steady_clock::time_point sliceDeadline_{};
  bool coroDeadlineBlown_{false};
  // ==== SysMon observation state (sysmon-thread reads; sysmon.cc) ====
  // Wall-clock start (steady-clock microseconds) of the live slice: armed
  // right after RunCoroSlice's claim, restored/cleared at slice end. 0 = no
  // slice is running on this executor.
  std::atomic<int64_t> sliceStartUs_{0};
  // Dispatched-instruction counter: one relaxed increment per dispatched
  // instruction (interpreter main loop, nested native-callback loop) and one
  // per JIT back-edge tick. An advancing tick = computing (the SysMon's
  // preemption criterion); a tick frozen across SysMon polls while a slice
  // is live = the executor is parked inside a native call (the retake
  // criterion).
  std::atomic<uint64_t> dispatchTick_{0};
  // SysMon probe state (written only by the single sysmon thread): the
  // dispatch tick observed at the previous poll, and the timestamp the
  // freeze was first seen (0 = not frozen).
  std::atomic<uint64_t> probeLastTick_{0};
  std::atomic<int64_t> probeFrozenSinceUs_{0};
  // Native wait-point depth on THIS executor (main exec lives at
  // VM::execCtx_, worker execs in sched_->execs_): positive while the
  // thread is inside a registered native wait (BeginNativeWait/EndNativeWait
  // bracketing a pure blocking syscall). Sysmon's targeted SIGURG preemption
  // skips executors with a positive depth - the signal cannot reach a cadence
  // check from inside a syscall, and on platforms that do not restart
  // open(2) it turns a blocking FIFO open into a spurious EINTR failure.
  std::atomic<int> nativeWaitDepth_{0};
  // Async-preempt flag on THIS executor: the cross-thread preempt channel.
  // The sysmon/watchdog set it from the outside; the owning thread consumes
  // it at the interpreter's slice-cadence check (ConsumeThreadAsyncPreempt)
  // and ends its slice. One flag per executor instead of a bare TLS word so
  // a broadcaster can reach every executor on every platform - Windows has
  // no signal equivalent of pthread_kill(SIGURG), which previously left the
  // entire preempt path dead there. Relaxed: the flag is a yield hint; the
  // cadence check provides all required ordering for the slice teardown.
  std::atomic<uint8_t> asyncPreempt_{0};
  // Scheduler queue affinity of this executor's owner: workers get their
  // MnWorkerLoop-assigned id; the main thread owns localQueues_[0]. -1 =
  // unregistered (pool execs never run slices). Read by the SysMon's retake
  // scan under the scheduler lock.
  int schedWorkerId_{-1};
#ifndef _WIN32
  // pthread handle of the thread bound to this executor: the SysMon's
  // targeted SIGURG destination (BindExec records it; the main thread is
  // signaled via vmPthread_ instead).
  pthread_t sysThread_{};
#endif
  // panic()/recover(): recover() inside a finally consumed the in-flight
  // panic; the landing pad's bare re-throw becomes a no-op (InstThrow).
  bool panicRecovered_{false};
  // Set by an intrinsic whose own epilogue consumed the call's operands
  // (arguments + the intrinsic self slot) before pushing the result:
  // reload() clears them first so the module frame it pushes hands the
  // caller exactly one result slot (the namespace). The shared intrinsic
  // epilogue reads this flag instead of erasing/pushing again; InstCallIntrin
  // resets it at entry, so a fault between the early pops and the skipped
  // epilogue can never leak the skip into a later intrinsic call.
  bool intrinsicStackPreCleared_{false};
  // Set by MnWorkerLoop around its TOP-LEVEL slice calls: a fault in such a
  // slice has no observer on this thread (the observer reads it via .result),
  // so the slice-end rethrow is suppressed. Nested slices (generator drives,
  // legacy nested RunCoroUntilDone) clear it around their calls because
  // their faults propagate to an enclosing dispatch.
  bool sliceNoObserver_{false};
  // Coroutine currently driven as an OBSERVATION target by this thread
  // (RunCoroUntilDone's drive loop, the parallel assist loop, or a
  // generator drive). A fault surfacing from that exact frame is delivered
  // to the observing context by re-throwing; a fault from any other slice
  // (pump round-robin) is contained on the handle and delivered when an
  // observer actually arrives - the parallel deferred-fatal contract.
  HeapFrame *observerDriveTarget_{nullptr};
  // Trackable-container reentrancy guard (per execution context): the
  // containers whose observer callbacks are currently running on this
  // executor. A write or read of a container that is already on this set
  // inside its own callback is rejected with a RuntimeError (the callback
  // mutating the same container re-enters the notify path).
  std::unordered_set<const void *> notifyingContainers_;
  // Coroutine GC safety - points to the saved main stack during RunCoroSlice
  // execution so GcMarkRoots can trace it. nullptr when no coroutine runs.
  std::vector<Frame> *coroSavedStack_{nullptr};
  // Depth of nested ALang execution inside a native call (CallFunctionAndReturn
  // re-entered while an outer native invocation is still on the stack, e.g. a
  // chunk callback invoked from within http.post's blocked native frame). The
  // coroutine wait slot (retryPc + coroNativeContext) is single: a CoroBlock
  // while an outer native call is in flight overwrites the outer wait's state
  // and corrupts the resume. Blocking is therefore forbidden at depth > 0;
  // the cooperative-stdout parks degrade to a synchronous wait instead.
  int nestedNativeDepth_ = 0;
  // A native call returned with this thread's explicit-collect arrival still
  // armed. The dispatch loop consumes the flag at the next instruction
  // boundary, where the call result is on the operand stack.
  bool explicitCollectArriveCheck_ = false;
  // Depth of nested coroutine wait-drive pumps (RunCoroUntilDone re-entered
  // while an outer drive is still on the native stack: chain of `co X();
  // X.wait()` inside the driven coroutine's slice). Each level pins
  // RunCoroUntilDone + RunCoroSlice native frames (tens of KB), so the
  // recursion has a hard native-stack budget - without accounting, a chain
  // ~91 deep exhausts the 8MB main stack and dies on the guard page (silent
  // SIGBUS/SIGILL, the abort forensics included). Capped at
  // maxWaitDriveDepth_ (AL_CO_WAIT_CHAIN_DEPTH); the excess raises a
  // catchable RuntimeError aligned with the AL_RECURSION_LIMIT contract.
  int nestedDriveDepth_ = 0;

  // Native-stack floor for the wait-drive guard (see RunCoroUntilDone): the
  // address a nested pump must not push below, captured per exec from the
  // binding thread's stack region minus a reserve. Null when the query
  // failed - the per-level depth cap alone still applies. The level cap is
  // calibrated per compiler (frame sizes differ several-fold between
  // clang and gcc builds), so the floor is what makes the guard
  // self-calibrating: the catchable wait-chain error fires on actual
  // native-stack proximity, whatever the per-level cost on this build.
  const char *nativeStackFloor_{nullptr};

  // True when the current frame is at or below the native-stack floor (the
  // guard reserve is exhausted). Always false without a captured floor.
  bool NativeStackFloorBreached() const {
    if (nativeStackFloor_ == nullptr) {
      return false;
    }
#if defined(_MSC_VER)
    const char *sp = reinterpret_cast<const char *>(_AddressOfReturnAddress());
#else
    const char *sp = reinterpret_cast<const char *>(__builtin_frame_address(0));
#endif
    return sp <= nativeStackFloor_;
  }

  // ==== Interpreter execution state ====
  std::vector<Frame> frameStack_;
  size_t frameDepth_{0};  // Top of stack (0 = empty, frameDepth_ - 1 = current frame)
  Frame *frame_{nullptr};

  // Frame-depth invariant (forensic builds): frameDepth_ must index inside
  // frameStack_. A depth that outruns the swapped-in frame vector makes the
  // dispatch loop's &frameStack_[frameDepth_ - 1] reference a ghost frame -
  // pushes then land outside the coroutine's own slot stacks (the cross-frame
  // slot corruption class). Cheap: one compare on the checked cadence.
  bool FrameDepthSane() const {
    if (!memdbg::MemDebugOn()) {
      return true;
    }
    return frameDepth_ <= frameStack_.size();
  }

  // Per-thread instruction flight recorder (forensic builds, AL_FRAME_REC):
  // the last N dispatched instructions as (coroId, pc, operand-stack depth,
  // executor frame depth). Dumped at fault-containment sites - shows the
  // suspend/resume boundary where an orphaned operand (e.g. a raw intrinsic
  // slot) appeared on a coroutine's stack. Zero cost when the env is unset.
  struct FrameRec {
    uint32_t coroId{0};
    uint32_t pc{0};
    uint32_t slotsDepth{0};
    uint32_t frameDepth{0};
    uint32_t inst{0};     // Raw opcode of the executed instruction (0 = boundary)
    uint32_t code{0};     // Boundary records: the anchor frame's code index
    uint32_t worker{0};   // Boundary records: the acting executor's worker id
    uint32_t auxPc{0};    // Boundary records: the OTHER side's anchor pc
    uint32_t auxCode{0};  // Boundary records: the OTHER side's anchor code
  };
  static constexpr size_t kFrameRecSize = 256;
  FrameRec frameRec_[kFrameRecSize];
  size_t frameRecIdx_{0};

  // Instruction pointer cache: avoids a 3-pointer dereference chain per
  // instruction. ip_ points to the current instruction, ipEnd_ marks the end
  // of the instruction array. Updated on frame transitions and jumps.
  const InstCall *ip_{nullptr};
  const InstCall *ipEnd_{nullptr};
  Upvalue *openUpvalues_{nullptr};
  // Flag for threaded dispatch: set by InstReturnVal when it may trigger
  // module-level exit.
  bool moduleReturnedFlag_{false};
  // Exception handling state
  std::vector<ExceptionHandler> exceptionHandlers_;
  Slot thrownValue_;

  // ==== Fast exception transport (setjmp/longjmp) ====
  // TrThrow short-circuits the Itanium unwind machine when the throw site is
  // inside the dispatch loop's closed frame list: it stages the exception here
  // and longjmp's to fastJmp_ (RunCoroSlice's landing pad). fastArmed_ marks an
  // active dispatch region; cppRegionDepth_ counts nested Cpp-transport regions
  // (CallFunctionAndReturn, RunClassInit, EvalOrExec...) whose frames own RAII
  // or region-local handler search - a TrThrow under them must keep the C++
  // unwind (correct RAII + their own catch) and is converted to the landing at
  // the dispatch's conversion catch. fastJmp_ is saved/restored around nested
  // RunCoroSlice invocations (generator drives, JIT method re-entry) the same
  // way other per-slice dispatch state is.
  jmp_buf fastJmp_;
  bool fastArmed_{false};
  int cppRegionDepth_{0};
  // Staged exception in flight to the landing pad. Its value slot is a GC
  // reference held across the longjmp - traced via ForEachExecStateSlot
  // (gc_root_walk.h) like thrownValue_.
  Exception transportedException_;
  // Protected-stack lock ledger (ContainerGuard): every held container lock is
  // registered on lock and removed on unlock; a longjmp that skips the guard's
  // destructor leaves the entry behind, and the landing pad unlocks everything
  // above lockLedgerBase_ (the size at setjmp time) - locks never survive a
  // throw. Entries below the base belong to frames the longjmp did not cross.
  std::vector<std::recursive_mutex *> lockLedger_;
  size_t lockLedgerBase_{0};
  // Inline cache: key = (codeIndex << 32) | pc, value = {frameDepth, varIndex, isValid}
  // Separate from Code struct to avoid modifying const codes_.
  // frameDepth is a DISTANCE from the frame-stack top; only 0 (the current
  // frame) may be cached or hit - (code, pc) does not identify an activation,
  // and a d > 0 entry would read/write whatever inactive or unrelated frame
  // now sits at that distance (frames are recycled at the same array index).
  Uint64FlatMap<std::tuple<ssize_t, ssize_t, bool>> inlineCache_;
  // Store inline cache: key = (codeIndex << 32) | pc, value = {frameDepth, varIndex, isVars}
  // Same current-frame-only (frameDepth == 0) rule as inlineCache_.
  Uint64FlatMap<std::tuple<ssize_t, ssize_t, bool>> storeCache_;
  // Method-name cache: GcString* -> intern id (per-exec: parallel workers
  // insert concurrently, a shared unguarded map corrupted under Rehash).
  Uint64FlatMap<uint32_t> methodNameGsCache_;
  // Single-char cache for str[i] subscript - pre-interned ASCII chars (0-127).
  // Avoids Intern hash lookup + GcNew for the most common character access pattern.
  GcString *singleCharCache_[128]{nullptr};

  // ==== JIT state (per-executor: each worker records/compiles its own traces) ====
  int lastTraceLineno_{0};  // Tracks line changes to suppress redundant "line" events
  std::unordered_map<uint64_t, uint32_t> hotCounters_;
  Uint64FlatMap<jit::Trace *> jitTraceCache_;
  // Nonzero while this executor is inside a compiled trace's native code
  // (the entry sites bracket traceEntry). Orphaned-trace reclamation frees
  // parked traces only when every executor's depth is zero - a depth > 0
  // means the thread may still be executing JIT code, possibly an evicted
  // trace's, and its mmap cannot go away under it. The fast-transport
  // landing pad restores the depth to its setjmp-time base because the
  // longjmp skips the entry site's decrement.
  std::atomic<int> jitExecDepth_{0};
  size_t jitDepthBase_{0};
  Uint64FlatSet untraceable_;
  jit::TraceRecorder *jitRecorder_{nullptr};
  bool jitRecording_{false};
  // True for the one dispatch currently executing an instruction the
  // recorder claimed (RecordInstruction returned true). A claimed
  // compare-jump whose branch is taken is EXPECTED to jump - the recorder
  // already emitted the flipped guard and its continuation record - so the
  // fused compare handlers must not treat that jump as an unrecordable
  // branch and kill the recording (the old behavior made every recording
  // that started on a taken-branch iteration die + ban the loop; traces
  // only survived when the hot threshold happened to fire on a
  // fall-through iteration).
  bool jitRecInstClaimed_{false};
  // Per-trace fitness: {entries, guardExits} since the trace's last
  // (re)compilation, keyed by the loop's JitHotKey. Guard exits that are rare
  // relative to entries (e.g. a branch condition flipping once per N
  // iterations) must NOT evict the trace - the churn detector evicts only
  // when exits approach entries (every-iteration deopt churn). Reset on
  // eviction and re-record.
  std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> jitTraceFitness_;
  // The VM's jitEvictEpoch_ this executor's trace caches are synced to. A
  // mismatch means an eviction was requested since the last sync; the owner
  // thread applies it in VM::JitSyncEviction.
  uint64_t jitEvictEpochSeen_{0};

  // Coroutine exception info - preserved across stack swap for diagnostic
  // propagation (per-executor: faults are recorded and rethrown on the
  // executing thread; cross-thread observers read the HeapFrame fault fields).
  std::string coroExceptionMsg_;
  std::string coroExceptionClassName_;  // preserves original Exception subclass (e.g. SystemExit)
  std::unordered_map<std::string, ExceptionAttrValue> coroExceptionExtAttrs_;  // e.g. SystemExit .code
  std::string coroExceptionFilename_;
  ssize_t coroExceptionLineno_{0};
  int coroExceptionColStart_{0};
  int coroExceptionColLen_{1};
  Slot coroExceptionValue_;
  // ALang call stack captured when the fault is recorded (frames are still
  // live at the slice-boundary catch; they are gone by the time VM::Run's
  // top-level catch renders the report). Consumed by the uncaught report.
  std::string coroExceptionStackTrace_;
  // Module-var dirty list for the single-runtime sync-back: RunCoroSlice's
  // end-of-slice copy (coro root vars -> the sync partner's module frame)
  // must only write slots THIS slice actually stored. Without it a
  // coroutine that never touched a module var still wrote back its
  // spawn-time copy, clobbering the main coroutine's interim updates
  // (module-level counters silently reset mid-run).
  std::vector<ssize_t> syncedVarWrites_;
  // Safepoint-quorum membership nesting for pool execs: the outermost
  // CallFunctionAndReturn on a pool thread joins the barrier quorum
  // (sched_->poolMembers_) and the same call's exit leaves it; nested calls
  // must not double-count. Executor threads (schedWorkerId_ >= 0) are
  // permanent members and never touch this counter. Kept at the struct tail:
  // inserting fields into VMExec's middle shifts every interpreter-hot
  // member and changes which padding an (as yet unlocated) latent over-write
  // lands on.
  int poolQuorumDepth_{0};

  // Frees the per-executor JIT state (trace cache + recorder). Defined
  // out-of-line in vm.cc (complete jit types live there): worker execs
  // (MnWorkerLoop) and pool execs (EnsureExecBound) are heap-allocated and
  // deleted without any other JIT cleanup, so without this their traces and
  // recorder leak. The main thread's execDefault_ is handled by the existing
  // ~VM()/EmergencyReleaseAll teardown, which nulls these fields first -
  // this destructor then no-ops.
  ~VMExec();

  // Re-anchor the instruction pointer cache after frame transitions or jumps.
  void AnchorIP() {
    ip_ = frame_->instsBase + frame_->pc;
    ipEnd_ = frame_->instsBase + frame_->instsCount;
  }
};

// M:N coroutine scheduler (AL_CO_MN forms; workers exist in eager form and
// runnable HeapFrames from a FIFO queue guarded by one mutex. The main thread
// stays the coordinator: it runs the event loop pumps and also executes
// slices, so every I/O completion callback and park/unpark bookkeeping keeps
// happening on the main thread exactly as in the single-worker runtime;
// workers only execute bytecode slices on the shared heap. Worker execution
// contexts are registered here so the safepoint GC can trace them and so
// coroutines() introspection can enumerate them.
struct CoroScheduler {
  std::mutex mu_;
  std::condition_variable cv_;
  // Work-stealing queues (AL_CO_MAXPROCS > 1): each executor owns a local deque
  // (index 0 = the main thread) and steals from other owners when its own is
  // empty. The global queue holds coroutines with no affinity (no runner yet
  // or shutdown mid-flight). All access is under mu_ - the slice granularity
  // (100 instructions / 2ms) makes lock contention negligible.
  std::vector<std::deque<HeapFrame *>> localQueues_;
  std::deque<HeapFrame *> globalQueue_;
  bool shutdown_{false};
  // Exit policy for shutdown: true (default) drains every queue before the
  // workers stop; false (fatal exit paths) abandons queued work at the next
  // slice boundary - a coroutine that requeues itself forever (busy loop)
  // would otherwise keep the queues non-empty and hang the shutdown join.
  bool drainOnShutdown_{true};
  // Worker liveness: idleCount_ counts workers blocked on cv_ waiting for work;
  // safepointCount_ counts workers that stopped at the GC safepoint barrier.
  int idleCount_{0};
  int safepointCount_{0};
  // Native wait points: executors blocked INSIDE a registered long syscall
  // (BeginNativeWait/EndNativeWait around a pure blocking wait - no heap ops
  // in the wrapped region) count here. Blocked = not executing = not mutating,
  // and the executor's frame stack stays stable for the mark walk, so the
  // quorum predicate treats a wait-point member as arrived-equivalent:
  // safepointCount_ + waitPointCount_ == totalWorkers_. Atomic because the
  // no-round-pending fast path increments without the scheduler lock (a
  // request racing the increment is covered by the barrier waiters' bounded
  // wait_for re-test). Executor-thread membership only - pool members hold
  // their quorum through poolMembers_ and are not wait-pointed.
  std::atomic<int> waitPointCount_{0};
  // GC safepoint handshake: a worker (or the main thread) sets gcRequested_;
  // the LAST thread to arrive at the barrier (safepointCount_ == totalWorkers_)
  // runs the collection and clears gcRequested_/gcDone.
  bool gcRequested_{false};
  std::atomic<bool> gcPendingFlag_{false};  // lock-free fast path for slice checks
  // Round kind for the pending request: kDrain = allocator hygiene (no
  // mark/sweep), kCycle = trial deletion, kFull = forensic mark-sweep.
  // Automatic requests derive the kind from the process mode (rc -> kDrain,
  // cycle -> kCycle, full -> kFull); explicit requests carry their own kind
  // and bypass the mode dispatch. Written under mu_ together with
  // gcRequested_; read by the collector.
  GcRoundKind gcRequestedKind_{GcRoundKind::kDrain};
  // Explicit-request marker: set by RequestExplicitCollect (the upcoming gc
  // module's collect) - such a request bypasses the min-interval window and
  // the backlog pacing gate, and the collection epilogue re-arms the barrier
  // for the convergence loop (<= 8 rounds) until the round stopped reclaiming
  // and every queue is drained. Guarded by mu_.
  bool gcExplicit_{false};
  // Rounds already run for the CURRENT explicit collect (the convergence
  // loop's counter; reset at each explicit registration, capped at
  // kMaxExplicitCollectRounds). Guarded by mu_.
  int gcExplicitRounds_{0};
  // Hard cap on the explicit collect's convergence loop: ambiguous-verdict
  // shapes keep a full round busy forever (kept-on-grace
  // victims re-verdicted every round); without a cap an explicit collect
  // could park the barrier indefinitely. Past the cap the lastCollect
  // surface records truncated.
  static constexpr int kMaxExplicitCollectRounds = 8;
  // Collector-kind latch: a collector-kind request that arrived while
  // another request was pending (it upgrades the pending drain-only kind
  // instead) or inside the min-interval window (it cannot fire yet) leaves
  // this set so the NEXT request that wins the interval runs a collector
  // round. Without the latch, a workload whose
  // newborn volume trips the drain-only threshold on every push (churn-heavy
  // ASan runs) wins every request race and the interval window after each
  // drain-only round - the candidate buffer's full-round requests are then
  // starved forever, rc>0 islands are never reclaimed, and the live set grows
  // without bound (the stress_heavy FAIL_LEAK shape). Cleared when consumed
  // by a request (or the shutdown abandonment below); guarded by mu_.
  bool gcFullLatched_{false};
  // Paced continuation: the previous round sliced the candidate buffer and
  // left entries queued. The pending request is a backlog drain, not an
  // event-driven one - the arrival gate holds it until kMinGcIntervalMs has
  // elapsed since the last round, unless the backlog crossed the pressure
  // line (drain rate outranks pacing). This keeps slice-drain rounds from
  // running back-to-back (one long stop-the-world window); a burst that
  // stops arriving strands nothing permanently - the shutdown drain empties
  // the buffer before the wholesale release. Cleared when a fresh
  // event-driven request wins. Guarded by mu_.
  bool gcBacklogPaced_{false};
  // Collection gate: true while the last arriver is running mark+sweep.
  // Arrivals during a collection must not increment the barrier count (the
  // collector's own increment still holds it at totalWorkers_, so a plain
  // count==total check would fire a SECOND concurrent collection and
  // corrupt the heap list). Such arrivals wait on gcCv_ without counting.
  bool collecting_{false};
  int totalWorkers_{1};
  std::condition_variable gcCv_;
  // Executors registered by running worker threads (each worker's private
  // VMExec, plus the main thread's while it executes slices).
  std::vector<VMExec *> execs_;
  // Executors whose worker thread has left the loop but whose deletion is
  // deferred to MnShutdownWorkers' post-join step: a barrier collection can
  // be mid-mark against a RegisteredExecs() snapshot when a worker exits
  // (shutdown_ flips its waits), and deleting the exec there would free the
  // snapshot's pointee mid-trace. Retired execs stay visible to
  // RegisteredExecs() (their frames are stale-but-traceable, the same
  // rationale as stale frames) and are deleted after every worker joined.
  std::vector<VMExec *> retiredExecs_;
  // Drive targets held in C++ locals across safepoints by the assist loop
  // in RunCoroUntilDone (MnPullIfQueued removes them from every queue and
  // no park registry holds them between slices). Guarded by mu_; traced by
  // GcMarkRoots so the sweep cannot free an in-flight drive target.
  std::vector<HeapFrame *> inFlightDrives_;
  // Per-worker phase tag for hang diagnosis (index = workerId-1; the
  // watchdog dump prints these). Guarded by phaseMutex_ for the vector
  // itself; the atomics are written lock-free by the workers.
  std::mutex phaseMutex_;
  std::vector<std::atomic<int> *> workerPhase_;
  // Collection statistics for hang diagnosis (watchdog dump).
  std::atomic<int64_t> collectCount_{0};
  std::atomic<int64_t> collectInFlight_{0};
  std::atomic<int64_t> collectStartMs_{0};
  // Dynamic safepoint membership for pool-thread executors (threads executing
  // ALang via CallFunctionAndReturn outside the worker set - module-API hosts
  // and native-module callbacks): poolMembers_ counts threads currently inside
  // ALang execution (joined at the outermost call, left at its exit, both
  // under mu_), poolArrived_ counts those already parked at the barrier this
  // round. The collection quorum is
  //   safepointCount_ == totalWorkers_ && poolArrived_ == poolMembers_.
  // Modeled after the Go runtime's P-token STW handshake. Tail-placed with
  // quorumReached_ so inserting them does not shift the hot handshake fields.
  // Atomic so the global-vars lock decision (LockGlobalVars) can check it
  // on hot paths without taking mu_; mutated under mu_ only.
  std::atomic<int> poolMembers_{0};
  int poolArrived_{0};
  // Set when a pool participant's arrival (or a member's leave - a leaving
  // thread can complete the quorum exactly like Go's entersyscall handback)
  // satisfies the quorum while every executor is already parked. The first
  // executor to wake claims the collection (quorumReached_ is claimed and
  // cleared under mu_); pool participants never collect - GcMarkRoots walks
  // coordinator-only structures.
  bool quorumReached_{false};

  // Push onto a coroutine's affinity queue (its last runner's local deque) or
  // the global queue when it has none. Dedup scans every queue: a duplicate
  // entry would let two workers run the same suspended coroutine. A RUNNING
  // coroutine is skipped: its runner owns the stack right now and re-enqueues
  // it at slice end - racing wakeups (e.g. data + timeout arriving together)
  // must not create a second queue entry that another worker would pop and
  // double-run while the stack lives in the first runner's exec.
  void Enqueue(HeapFrame *hf) {
    {
      std::lock_guard<std::mutex> lock(mu_);
      if (hf->state == CORO_RUNNING || hf->state == CORO_DONE) {
        return;
      }
      if (IsQueued(hf)) {
        return;
      }
      // Queue-entry pin: the queues store raw pointers, so the entry must
      // own one reference or the last user handle dropping frees a frame
      // that is still parked and resumable. The pin transfers to the runner
      // on pop (queuePinned stays set until FinishCoro releases it), so
      // repeated park/run cycles never stack extra references. Frames whose
      // spawn site already established the entry reference (SpawnFunctionCoro,
      // RunFunctionToCompletion, mainCoro, exit handlers) arrive with
      // queuePinned set and reuse that reference.
      if (!hf->queuePinned.load(std::memory_order_relaxed)) {
        GcRef(reinterpret_cast<GcHeader *>(hf));
        hf->queuePinned.store(true, std::memory_order_relaxed);
      }
      int owner = hf->lastRunner.load(std::memory_order_relaxed);
      if (owner < 0 || owner >= static_cast<int>(localQueues_.size())) {
        globalQueue_.push_back(hf);
      } else {
        localQueues_[static_cast<size_t>(owner)].push_back(hf);
      }
    }
    cv_.notify_one();
  }

  // Pop for one executor: usually the own local deque first, then the global
  // queue, then steal from other executors' deques (oldest first). Every 61st
  // tick the global queue is checked FIRST (Go's scheduling trick) so a
  // coroutine that immediately requeues into its own local deque cannot
  // starve globally-queued siblings. Returns nullptr when everything is
  // drained (caller waits on cv_).
  HeapFrame *PopFor(int workerId, uint64_t tick) {
    if (workerId < 0 || workerId >= static_cast<int>(localQueues_.size())) {
      return nullptr;
    }
    auto &local = localQueues_[static_cast<size_t>(workerId)];
    if (tick % 61 == 0 && !globalQueue_.empty()) {
      HeapFrame *hf = globalQueue_.front();
      globalQueue_.pop_front();
      return hf;
    }
    if (!local.empty()) {
      HeapFrame *hf = local.front();
      local.pop_front();
      return hf;
    }
    if (!globalQueue_.empty()) {
      HeapFrame *hf = globalQueue_.front();
      globalQueue_.pop_front();
      return hf;
    }
    // Steal: scan other executors round-robin starting at the next one.
    int n = static_cast<int>(localQueues_.size());
    for (int step = 1; step < n; ++step) {
      int victim = (workerId + step) % n;
      auto &dq = localQueues_[static_cast<size_t>(victim)];
      if (!dq.empty()) {
        HeapFrame *hf = dq.front();
        dq.pop_front();
        return hf;
      }
    }
    return nullptr;
  }

  bool AllQueuesEmpty() const {
    if (!globalQueue_.empty()) {
      return false;
    }
    for (const auto &dq : localQueues_) {
      if (!dq.empty()) {
        return false;
      }
    }
    return true;
  }

  // Queue-membership check across all deques and the global queue. Called
  // under mu_. Per-deque dedup alone cannot prevent two workers from popping
  // the same coroutine when racing wakeups enqueue it into different queues.
  bool IsQueued(HeapFrame *hf) {
    if (std::find(globalQueue_.begin(), globalQueue_.end(), hf) != globalQueue_.end()) {
      return true;
    }
    for (auto &dq : localQueues_) {
      if (std::find(dq.begin(), dq.end(), hf) != dq.end()) {
        return true;
      }
    }
    return false;
  }

 private:
};

}  // namespace vm
}  // namespace lang
#endif  // __VM_VM_EXEC_H__
