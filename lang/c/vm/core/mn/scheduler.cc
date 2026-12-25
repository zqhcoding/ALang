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

// M:N parallel runtime (AL_CO_MN / AL_CO_MAXPROCS): worker loops,
// safepoint barrier, runnable queues, result waits and the
// pool-exec drive, extracted verbatim from vm.cc.

// pthread_getattr_np (glibc) is behind _GNU_SOURCE; this file's first
// include pulls glibc headers, so the feature macro must come first.
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include "vm/native_wait.h"
#include "vm/vm.h"
#include "common/logger.h"
#include "common/crash_stack.h"
#include "vm/core/coro/coro_internal.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#include <windows.h>
#endif

namespace lang {
namespace vm {
namespace {
// Test injection for the safepoint-barrier watchdog guard: AL_VM_STRAGGLER_SIM_MS
// makes the first worker to reach its loop top stall INSIDE the loop body -
// past the MnEnterSafepointIfRequested arrival point, where SIGURG preemption
// and the barrier handshake cannot reach it - for the given duration. This is
// the deterministic straggler shape (a long native call that defers safepoint
// arrival): the coordinator parks at the barrier, the quorum never completes,
// and the watchdog escalates to a dump that must name the barrier shape and
// carry every worker's native stack. Zero cost when the env is unset.
//
// AL_VM_STRAGGLER_SIM_WAIT=1 routes the same stall through the REAL native
// wait-point protocol (BeginNativeWait, sleep, EndNativeWait): the worker is
// registered as quiescent, so rounds requested during the stall complete and
// the process survives - the survival guard for the wait-point primitive
// (contrast: the bare-sleep variant above must abort).

void MaybeSimulateBarrierStraggler() {
  static const long simMs = [] {
    const char *v = std::getenv("AL_VM_STRAGGLER_SIM_MS");
    return v != nullptr ? std::strtol(v, nullptr, 10) : 0L;
  }();
  static const bool simWait = [] {
    const char *v = std::getenv("AL_VM_STRAGGLER_SIM_WAIT");
    return v != nullptr && *v != '\0' && *v != '0';
  }();
  // Repeat budget for the leak-storm guard (wait_point_storm): many SHORT
  // registered brackets collide their End path with in-flight collection
  // rounds - the count-pairing shape. Default 1 keeps the one-shot behavior
  // the existing straggler tests expect.
  static const long simCount = [] {
    const char *v = std::getenv("AL_VM_STRAGGLER_SIM_COUNT");
    long n = v != nullptr ? std::strtol(v, nullptr, 10) : 1L;
    return n > 0 ? n : 1L;
  }();
  static std::atomic<long> simRemaining{simCount};
  if (simMs <= 0) {
    return;
  }
  if (simRemaining.fetch_sub(1, std::memory_order_relaxed) <= 0) {
    return;
  }
  if (simWait) {
    ExecutorNativeWaitBegin();
    std::this_thread::sleep_for(std::chrono::milliseconds(simMs));
    ExecutorNativeWaitEnd();
    return;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(simMs));
}
}  // namespace

// Test injection for the MAIN executor: AL_VM_MAIN_STALL_SIM_MS parks the
// coordinator's coroutine-loop thread (the thread the heartbeat budget is
// keyed on) for the given duration - inside the REAL native wait-point
// protocol when AL_VM_MAIN_STALL_SIM_WAIT=1, as a bare sleep otherwise.
// This is the shape a blocking native module call produces on the VM
// thread (a modal dialog, a query wait): the heartbeat freezes mid-slice,
// no preemption can reach the thread, and the escalation path must tell a
// registered wait (hold) from a bare wedge (abort). Called from the
// coordinator's RunCoroUntilDone loop top; one-shot, zero cost unset.
void MaybeSimulateMainThreadStall() {
  static const long stallMs = [] {
    const char *v = std::getenv("AL_VM_MAIN_STALL_SIM_MS");
    return v != nullptr ? std::strtol(v, nullptr, 10) : 0L;
  }();
  static const bool stallWait = [] {
    const char *v = std::getenv("AL_VM_MAIN_STALL_SIM_WAIT");
    return v != nullptr && *v != '\0' && *v != '0';
  }();
  static std::atomic<bool> fired{false};
  if (stallMs <= 0) {
    return;
  }
  if (fired.exchange(true, std::memory_order_relaxed)) {
    return;
  }
  if (stallWait) {
    ExecutorNativeWaitBegin();
    std::this_thread::sleep_for(std::chrono::milliseconds(stallMs));
    ExecutorNativeWaitEnd();
    return;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(stallMs));
}
}  // namespace vm
}  // namespace lang

// Caller return address for crash traces. MSVC spells the builtin
// _ReturnAddress() (intrin.h); gcc/clang use __builtin_return_address.
#if defined(_MSC_VER)
#define AL_RETURN_ADDRESS() _ReturnAddress()
#else
#define AL_RETURN_ADDRESS() __builtin_return_address(0)
#endif

namespace lang {
namespace vm {

// ===================== M:N parallel runtime (AL_CO_MN / AL_CO_MAXPROCS) =====================
//
// AL_CO_MN selects the execution form (0 single / 1 lazy-default / 2 eager);
// AL_CO_MAXPROCS is the pool ceiling. The lazy form starts single-executor
// and promotes at the first coroutine spawn (VM::MnPromote, triggered from
// SpawnCoroFromStack - the only coroutine-creation funnel).
//
// One shared heap, N worker threads executing coroutine slices, the main
// thread as coordinator (event-loop pumps, I/O completion callbacks) and
// worker 0. All completions keep happening on the main thread exactly as in
// the single-worker runtime, so worker threads only ever touch the heap from
// inside RunCoroSlice (atomic refcounts + thread-safe slab from the GC
// foundation work) and the mutex-guarded sync primitives.

void VM::MnConfigure() {
  // AL_CO_MN selects the execution form (see the field comment in vm.h):
  // 0 = single (never promotes), 1/unset = lazy (default; single until the
  // first spawn promotes to the ceiling), 2 = eager (full pool at startup).
  // AL_CO_MAXPROCS is the pool ceiling in every form (1..64, unset/0 =
  // hardware count); under eager it is also the immediate startup size -
  // the two notions coincide when the pool exists from the start.
  const char *mnEnv = std::getenv("AL_CO_MN");
  const int mnForm = deterministicScheduler_ ? 0 : (mnEnv == nullptr ? 1 : std::atoi(mnEnv));
  const char *procsEnv = std::getenv("AL_CO_MAXPROCS");
  int procs;
  if (procsEnv == nullptr || std::atoi(procsEnv) == 0) {
    // Ceiling default (unset or 0): hardware count.
    unsigned hw = std::thread::hardware_concurrency();
    procs = hw == 0 ? 1 : static_cast<int>(hw);
  } else {
    procs = std::atoi(procsEnv);
  }
  if (procs < 1) {
    procs = 1;
  }
  if (procs > 64) {
    procs = 64;
  }
  if (deterministicScheduler_) {
    procs = 1;
  }
  mnCeiling_ = procs;
  mnEnabled_ = mnForm != 0;
  mnLazy_ = mnEnabled_ && mnForm != 2;
  if (mnEnabled_ && !mnLazy_) {
    // Eager: the pool exists from the start (the pre-lazy behavior).
    mnWorkers_ = procs;
    mnParallel_ = mnWorkers_ > 1;
  } else {
    // Single and lazy both start with main alone; lazy promotes later.
    mnWorkers_ = 1;
    mnParallel_ = false;
  }
  const char *stressEnv = std::getenv("AL_CO_SCHED_STRESS");
  mnStress_ = mnEnabled_ && stressEnv != nullptr && std::string_view(stressEnv) == "on";
  // AL_CO_EXIT_DRAIN (default on): run still-runnable readyQueue_ coroutines
  // when the main coroutine finishes, matching the parallel form's worker
  // drain; 0 restores the drop-at-exit behavior.
  const char *exitDrainEnv = std::getenv("AL_CO_EXIT_DRAIN");
  exitDrain_ = exitDrainEnv == nullptr || std::atoi(exitDrainEnv) != 0;
  // The wait-drive depth budget is mode-dependent: an M:N nested pump pins
  // giant assist frames (~90KB/level; 91 levels exhausted the 8MB main
  // stack - the 48/64 default stays), while the legacy single-worker pump
  // frame is smaller but still far above the M:N per-level cost under ASan.
  // Keep the legacy default well under the measured exhaustion point; an
  // explicit AL_CO_WAIT_CHAIN_DEPTH always wins. Lazy starts with the
  // single-worker budget and recalibrates at promotion (no nested wait can
  // be in flight there - the promotion fires inside the first spawn).
  if (std::getenv("AL_CO_WAIT_CHAIN_DEPTH") == nullptr) {
#if defined(LANG_ASAN_ACTIVE)
    if (!mnParallel_) {
      maxWaitDriveDepth_ = 96;
    }
#else
    if (!mnParallel_) {
      maxWaitDriveDepth_ = 1024;
    }
#endif
  }
  // The safepoint scheduler exists in EVERY mode (single worker included):
  // the GC barrier quorum needs it as soon as any non-executor thread
  // executes ALang (module-API hosts on their own threads), and a unified
  // barrier path gives the single-worker runtime the same GC semantics the
  // whole suite already runs under in the parallel round. Scheduling
  // ROUTING stays gated on mnParallel_ (EnqueueRunnable, queue retake,
  // DrainPendingWakes): a single-worker run never populates the scheduler
  // queues, so totalWorkers_ == 1 (main alone) is the whole quorum.
  sched_ = new CoroScheduler();
  if (mnParallel_) {
    sched_->totalWorkers_ = mnWorkers_;  // main thread (id 0) + spawned workers
    sched_->localQueues_.resize(static_cast<size_t>(mnWorkers_));
  } else {
    sched_->totalWorkers_ = 1;  // main alone: no workers are spawned
  }
  // The main thread owns localQueues_[0] (its executor is never registered in
  // sched_->execs_ - workers only): tag it for the SysMon's retake scan.
  execCtx_->schedWorkerId_ = 0;
}

void VM::MnStartWorkers() {
  if (!mnParallel_) {
    return;
  }
  // The stdout writability watcher is NOT pre-registered here: fd 1 is always
  // writable on a terminal, and a persistent watch re-fires the callback on
  // every poll pass. It is registered lazily by the first EAGAIN park (posted
  // to this loop thread - worker threads must not mutate the loop's fd set)
  // and unregistered again once the last parked writer drains.
  // The main thread's executor is registered by RunCoroUntilDone's first
  // loop iteration (RegisteredExecs must see it for GC roots).
  SpawnMnWorkers(mnWorkers_ - 1);
  // Debug, not Info: this fires on EVERY eager-form VM startup, and the
  // logger's stderr line contaminates byte-exact output contracts whenever a
  // host merges stderr into stdout (the pty child shape - the stdout
  // backpressure guard captured the log line as the stream's first 133
  // bytes). The pool shape stays observable at AL_LOG_LEVEL=debug.
  LOG_D << "MN eager startup: executors 1 -> " << mnWorkers_ << " (ceiling form)";
}

// Spawn `count` worker threads (the eager startup path and the lazy
// promotion share this). Each worker self-registers its executor and phase
// slot in MnWorkerLoop's prologue.
void VM::SpawnMnWorkers(int count) {
#ifndef _WIN32
  // POSIX: launch workers with an explicit kMnWorkerStackBytes stack. The
  // nested-pump wait-drive budget (maxWaitDriveDepth_) is calibrated against
  // the main thread's stack; secondary threads get the platform default
  // (512 KiB on macOS) unless pinned here, and a deep wait chain on a worker
  // then exhausts the stack before the depth guard can throw its catchable
  // RuntimeError (the guard-page SIGBUS face). Windows keeps std::thread
  // (1 MiB default covers the budget).
  pthread_attr_t workerAttr;
  pthread_attr_init(&workerAttr);
  pthread_attr_setstacksize(&workerAttr, kMnWorkerStackBytes);
  for (int i = 0; i < count; ++i) {
    pthread_t handle;
    if (pthread_create(&handle, &workerAttr, MnWorkerTrampoline, this) == 0) {
      mnPthreadWorkers_.push_back(handle);
    } else {
      mnThreads_.emplace_back([this]() { this->MnWorkerLoop(); });
    }
  }
  pthread_attr_destroy(&workerAttr);
#else
  for (int i = 0; i < count; ++i) {
    mnThreads_.emplace_back([this]() { this->MnWorkerLoop(); });
  }
#endif
}

// Lazy-form promotion (see the declaration in vm.h): grow from the
// single-executor start to the AL_CO_MAXPROCS ceiling at the first
// coroutine spawn. The caller is mid-slice on the spawning thread; every
// mutation the barrier arithmetic reads (totalWorkers_, localQueues_) is
// published under sched_->mu_, so a round requested concurrently sees the
// new executor count atomically and simply waits for the fresh workers to
// arrive at their loop tops. No demotion: once parallel, always parallel.
void VM::RecordNativeStackFloor(VMExec &exec) {
  // One megabyte of headroom below the floor: the catchable wait-chain throw
  // and its unwind, plus the park teardown path, must fit without touching
  // the guard page. The per-level depth cap stays as the first line of
  // defense; the floor covers builds whose frame sizes exceed the
  // calibration (gcc emits a far larger RunCoroSlice frame than clang).
  constexpr size_t kNativeStackReserveBytes = 1024u * 1024u;
#if defined(_WIN32)
  // Query the thread's real stack bounds. Workers are plain std::thread
  // (1 MiB default on Windows), not the 8 MiB the main thread gets from
  // /STACK, so a fixed 8 MiB budget would put the floor far below the real
  // stack base and the guard would never fire. Use the actual low bound and
  // shrink the reserve when the stack cannot spare the full megabyte.
  ULONG_PTR low = 0;
  ULONG_PTR high = 0;
  GetCurrentThreadStackLimits(&low, &high);
  const char *sp = reinterpret_cast<const char *>(_AddressOfReturnAddress());
  if (low == 0 || high <= low) {
    exec.nativeStackFloor_ = nullptr;
    return;
  }
  const size_t budget = static_cast<size_t>(high - low);
  size_t reserve = kNativeStackReserveBytes;
  if (reserve * 2 >= budget) {
    reserve = budget / 4;
  }
  const char *floor = reinterpret_cast<const char *>(low) + reserve;
  exec.nativeStackFloor_ = floor < sp ? floor : nullptr;
#elif defined(__APPLE__)
  // Darwin's pthread_get_stackaddr_np returns the stack boundary at the
  // high end for some thread shapes; pick whichever end brackets the
  // current frame address (stacks grow down) so the floor always lands
  // below it.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  const void *stackAddr = pthread_get_stackaddr_np(pthread_self());
  const size_t stackSize = pthread_get_stacksize_np(pthread_self());
#pragma clang diagnostic pop
  const char *stackLow = nullptr;
  const char *sp = reinterpret_cast<const char *>(__builtin_frame_address(0));
  if (stackAddr != nullptr && stackSize > 0) {
    const char *asLow = static_cast<const char *>(stackAddr);
    const char *asHighBase = static_cast<const char *>(stackAddr) - stackSize;
    if (sp >= asLow && sp < asLow + stackSize) {
      stackLow = asLow;
    } else if (sp >= asHighBase && sp < asHighBase + stackSize) {
      stackLow = asHighBase;
    }
  }
  // If the OS reports a stack size smaller than the reserve (ulimit changes,
  // long-lived thread quirks), the derived floor would sit ABOVE the current
  // frame and the guard would fire at every depth. Fall back to the per-level
  // depth cap instead of a false breach.
  const char *darwinFloor = stackLow != nullptr ? stackLow + kNativeStackReserveBytes : nullptr;
  exec.nativeStackFloor_ = (darwinFloor != nullptr && darwinFloor < sp) ? darwinFloor : nullptr;
#else
  pthread_attr_t attr;
  if (pthread_getattr_np(pthread_self(), &attr) != 0) {
    exec.nativeStackFloor_ = nullptr;
    return;
  }
  void *stackBase = nullptr;
  size_t stackSize = 0;
  pthread_attr_getstack(&attr, &stackBase, &stackSize);
  pthread_attr_destroy(&attr);
  const char *sp = reinterpret_cast<const char *>(__builtin_frame_address(0));
  const char *linuxFloor =
    stackBase != nullptr ? static_cast<const char *>(stackBase) + kNativeStackReserveBytes : nullptr;
  exec.nativeStackFloor_ = (linuxFloor != nullptr && linuxFloor < sp) ? linuxFloor : nullptr;
#endif
}

void VM::MnPromote() {
  if (!mnLazy_ || mnParallel_) {
    return;
  }
  // The exit-handler window runs after MnShutdownWorkers deleted the
  // scheduler: no workers can be started anymore, and the handler's
  // coroutines are driven inline off the main executor's ready queue.
  // Stay unpromoted instead of touching the torn-down scheduler (the
  // lazy flag stays set so later spawns in the same window skip again).
  if (sched_ == nullptr) {
    return;
  }
  mnLazy_ = false;
  mnWorkers_ = mnCeiling_;
  mnParallel_ = mnWorkers_ > 1;
  if (!mnParallel_) {
    // Ceiling 1: promotion is a no-op (single-worker by configuration).
    return;
  }
  {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    sched_->totalWorkers_ = mnWorkers_;
    sched_->localQueues_.resize(static_cast<size_t>(mnWorkers_));
  }
  // Recalibrate the wait-drive budget for the parallel pump shape (the
  // single-worker default was set at configure time; no nested wait is in
  // flight here - the promotion fires inside the first spawn instruction).
  if (std::getenv("AL_CO_WAIT_CHAIN_DEPTH") == nullptr) {
    maxWaitDriveDepth_ = kDefaultMaxWaitDriveDepth;
  }
  SpawnMnWorkers(mnWorkers_ - 1);
}

#ifndef _WIN32
void *VM::MnWorkerTrampoline(void *arg) {
  static_cast<VM *>(arg)->MnWorkerLoop();
  return nullptr;
}
#endif

void VM::MnShutdownWorkers(bool drain) {
  if (sched_ == nullptr) {
    return;
  }
  // Stop sysmon BEFORE tearing the scheduler down: its poll loop reads
  // vm_->sched_ (retake scan, GC nudge) and the delete below would leave it
  // walking freed memory. Stopping here is idempotent with ~VM's stop.
  sysmon_.Stop();
  {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    sched_->shutdown_ = true;
    // drain=false (fatal exit paths): workers stop at the next slice boundary
    // without waiting for the queues to empty - a coroutine that requeues
    // itself forever would otherwise keep them non-empty and hang the join.
    sched_->drainOnShutdown_ = drain;
    // Abandon any pending safepoint request: at exit the heap is about to be
    // released wholesale, and a barrier that can no longer reach its
    // quorum (the coordinator is shutting down) would park the workers
    // forever waiting for a collection that never runs. A fired-but-
    // unclaimed quorum handoff dies with it - no parked executor may wake
    // into a collection the coordinator is tearing down. Runs in every
    // mode (single worker included): pool-exec members parked at the
    // barrier are released by the same notify.
    sched_->gcRequested_ = false;
    sched_->gcPendingFlag_.store(false, std::memory_order_release);
    sched_->quorumReached_ = false;
  }
  sched_->cv_.notify_all();
  sched_->gcCv_.notify_all();
  if (!mnThreads_.empty()) {
    for (auto &t : mnThreads_) {
      t.join();
    }
    mnThreads_.clear();
  }
#ifndef _WIN32
  if (!mnPthreadWorkers_.empty()) {
    for (auto &h : mnPthreadWorkers_) {
      pthread_join(h, nullptr);
    }
    mnPthreadWorkers_.clear();
  }
  if (!mnThreads_.empty() || !mnPthreadWorkers_.empty()) {
    return;
  }
#else
  if (!mnThreads_.empty()) {
    return;
  }
#endif
  mnParallel_ = false;
  // Detach coroutines still in the scheduler queues before the delete. No
  // GcUnref here - the queue-entry pins (and any legacy anchors) are reclaimed
  // by ReleaseAll's wholesale heap release, exactly like the readyQueue_
  // clear in ~VM (see vm.cc's teardown contract).
  {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    sched_->globalQueue_.clear();
    for (auto &dq : sched_->localQueues_) {
      dq.clear();
    }
  }
  // Delete the retired execs now: every worker joined (no snapshot can name
  // them anymore - collections are done and RegisteredExecs' last consumer
  // ran before shutdown quiesced the heap). Their frames are stale but the
  // heap release below handles the slot storage wholesale.
  for (auto *retired : sched_->retiredExecs_) {
    delete retired;
  }
  sched_->retiredExecs_.clear();
  // Freeing the scheduler here is safe: sysmon is stopped above, and the
  // module-API host contract (the same one poolExecs_ teardown relies on)
  // guarantees no host thread executes ALang past Run()'s return, so no
  // pool quorum member can be mid-join/leave racing this delete.
  delete sched_;
  sched_ = nullptr;
}

void VM::EnterFatalPanic() {
  fatalPanicPending_.store(true, std::memory_order_release);
  // Wake the coordinator with the same kick EnqueueRunnable uses for a
  // blocked RunEventLoop: the stop makes the blocking pump return and the
  // drive-loop top observes fatalPanicPending_ before running more user code.
  if (eventLoop_ != nullptr) {
    LangEventLoopPostCallback(
      eventLoop_, [](void *ctx) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
  }
  // Liveness fallback: a coordinator parked where no event-loop kick reaches
  // it (native blocking work queue, nested-native wait) can never observe the
  // flag, and a hung process is worse than an un-teardown exit. Bounded so
  // the normal wakeable path (kill within microseconds) never hits it; the
  // coordinator sets fatalPanicHandled_ first in RunFatalPanicExit, which
  // also releases this wait before the MnShutdownWorkers join.
  for (int i = 0; i < 3000; ++i) {
    if (fatalPanicHandled_.load(std::memory_order_acquire)) {
      return;  // coordinator owns the exit; unwind and stop dispatching
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  // The managed child processes die with the run: exit() skips ~VM().
  ReapManagedProcesses();
  std::exit(1);
}

void VM::RunFatalPanicExit() {
  // Release worker-side fallback waiters BEFORE the join below: a panicking
  // worker parked in EnterFatalPanic must return and unwind out of its slice
  // so the MnShutdownWorkers join can complete.
  fatalPanicHandled_.store(true, std::memory_order_release);
  sysmon_.Stop();
  sysmonActive_ = false;
  MnShutdownWorkers(false);
  RunExitHandlers();
  HeapFrame *anchoredMain = mainCoro_.load(std::memory_order_relaxed);
  mainCoro_ = nullptr;
  ReleaseExitHandlerAnchor(anchoredMain);
  EmergencyReleaseAll();
  exit(1);  // an unrecovered panic kills the process with status 1
}

bool VM::MnContainsRunnable(HeapFrame *hf) const {
  if (sched_ == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(sched_->mu_);
  if (std::find(sched_->globalQueue_.begin(), sched_->globalQueue_.end(), hf) != sched_->globalQueue_.end()) {
    return true;
  }
  for (const auto &dq : sched_->localQueues_) {
    if (std::find(dq.begin(), dq.end(), hf) != dq.end()) {
      return true;
    }
  }
  return false;
}

// Atomically remove hf from every scheduler queue. Under the scheduler lock,
// so the pop is single-winner: either this thread pulled it or a worker
// already owns it. The popped frame's slice ownership is claimed inside
// RunCoroSlice (READY/SUSPENDED -> RUNNING) - the caller just runs it and
// the claim arbitrates against any concurrent runner. The queue-entry pin is
// NOT released here: it transfers to the runner (queuePinned stays set) and
// FinishCoro's ownership GcUnref consumes it when the frame completes -
// releasing it at the erase would free a fire-and-forget frame that is about
// to run its first slice with no other holder.
bool VM::MnPullIfQueued(HeapFrame *hf) {
  if (sched_ == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(sched_->mu_);
  {
    auto &g = sched_->globalQueue_;
    auto it = std::find(g.begin(), g.end(), hf);
    if (it != g.end()) {
      g.erase(it);
      return true;
    }
  }
  for (auto &dq : sched_->localQueues_) {
    auto it = std::find(dq.begin(), dq.end(), hf);
    if (it != dq.end()) {
      dq.erase(it);
      return true;
    }
  }
  return false;
}

// Attemptable check for an unqueued coroutine (assist loop path): two waiters
// of the same target can both observe it SUSPENDED and unqueued; both then
// call RunCoroSlice, whose in-slice claim (READY/SUSPENDED -> RUNNING)
// arbitrates - exactly one runner wins the slice and the other skips. No
// state transition happens here.
bool VM::MnCoroUnqueued(HeapFrame *hf) {
  if (sched_ == nullptr) {
    return true;
  }
  std::lock_guard<std::mutex> lock(sched_->mu_);
  return !sched_->IsQueued(hf);
}

void VM::SignalAllWorkersPreempt() {
  // Preempt broadcast = flag every registered executor: the coordinator's
  // default exec, all scheduler workers (live + retired) and all pool execs.
  // Each VM thread consumes its own flag at the next slice-cadence check and
  // ends its slice. This flag route is the only preempt channel on Windows
  // (no signal equivalent of pthread_kill); on POSIX the SIGURG ping below
  // stays as the EINTR wake so threads blocked inside wrapped native waits
  // reach their cadence check sooner. Both sched_->mu_ and poolExecMutex_
  // are taken alone and released before the next acquisition - no nesting,
  // no ordering constraint against other lock users.
  //
  // The caller is the sysmon thread, and both locks are taken with try_lock:
  // a thread that monopolizes sched_->mu_ would otherwise park the sysmon on
  // it as well, and the hang-abort checks that run on the same loop - the
  // last reporter for exactly that shape - would never run again. A missed
  // pass only delays the flags: the GC nudge re-arms every 20 ms and the
  // stall escalation every hang check.
  execCtx_->asyncPreempt_.store(1, std::memory_order_relaxed);
  if (sched_ != nullptr && sched_->mu_.try_lock()) {
    std::lock_guard<std::mutex> lock(sched_->mu_, std::adopt_lock);
    for (VMExec *e : sched_->execs_) {
      e->asyncPreempt_.store(1, std::memory_order_relaxed);
    }
    for (VMExec *e : sched_->retiredExecs_) {
      e->asyncPreempt_.store(1, std::memory_order_relaxed);
    }
  }
  if (poolExecMutex_.try_lock()) {
    std::lock_guard<std::mutex> lock(poolExecMutex_, std::adopt_lock);
    for (VMExec *e : poolExecs_) {
      e->asyncPreempt_.store(1, std::memory_order_relaxed);
    }
  }
#ifndef _WIN32
  for (auto &t : mnThreads_) {
    pthread_kill(t.native_handle(), SIGURG);
  }
  for (auto &h : mnPthreadWorkers_) {
    pthread_kill(h, SIGURG);
  }
  // The VM thread runs the coordinator pump and main-code dispatch: a wedge
  // there is preemptible through the same flag.
  pthread_kill(vmPthread_, SIGURG);
#endif
}

// Result-wait park: state WAITING + pc rewind WITHOUT touching the wait slot
// (coroNativeContext belongs to an enclosing native call when the waiter is
// parked mid-native, e.g. http.serve waiting for its handler child).
void VM::MnParkForResult(HeapFrame *self) {
  self->retryPc = E().frame_->pc - 1;
  self->parkTeardown.store(true, std::memory_order_seq_cst);
  self->ForceState(CORO_WAITING);
  // Cancel-window re-check (same contract as CoroBlock): a cancel that set
  // the flag while this coroutine was RUNNING must interrupt this park, not
  // wait for the observed coroutine to complete on its own.
  if (self->cancelRequested.load(std::memory_order_acquire)) {
    CoroForceWake(self);
  }
  E().coroYieldRequested_ = true;
  E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
  E().frame_->pc = E().ip_ - E().frame_->instsBase;
  throw CoroParkedSignal();
}

// Acquire-side completion check for cross-thread coroutine completion: the
// worker publishes the result slot then reaches FinishCoro's mutex release;
// taking the same mutex here orders the observer's result read after the
// worker's writes (plain enum/Slot reads otherwise race on ARM64).
// Move worker-published wakeups into readyQueue_. Coordinator thread only:
// workers push pendingWakes_ under its mutex; every readyQueue_ scan on the
// coordinator drains first, so a staged wakeup is never left behind.
void VM::DrainPendingWakes() {
  if (!mnParallel_) {
    return;
  }
  std::lock_guard<std::mutex> lock(pendingWakesMutex_);
  if (pendingWakes_.empty()) {
    return;
  }
  for (HeapFrame *hf : pendingWakes_) {
    if (std::find(readyQueue_.begin(), readyQueue_.end(), hf) == readyQueue_.end()) {
      // Transfer: the staged entry's queue-entry pin now backs the
      // readyQueue_ entry. The dedup drop below leaves the pin on the
      // readyQueue_ entry that was already found - never unref here.
      readyQueue_.push_back(hf);
    }
  }
  pendingWakes_.clear();
}

// Stage a completion whose target has not published its wait yet. Called from
// CoroUnblock's reject path with earlyWakeMutex_ held by the caller. The
// frame is pinned (GcRef): the entry can outlive the slice that staged it
// (the target may complete or fault without re-parking), and the slice-end
// replay matches by frame identity - an unpinned entry would dangle once
// the frame is freed and could alias a slab-reused frame.
void VM::RecordEarlyWake(HeapFrame *hf, void *ioContext) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::CoroLifeCycle);
  GcRef(reinterpret_cast<GcHeader *>(hf));
  earlyWakes_.emplace_back(hf, ioContext);
}

// Drop every staged early wake for hf and release its pin. Called from the
// DONE paths of RunCoroSlice: the finished frame never re-arms its wait
// slot, so a staged completion can never pair with a future park of this
// frame (and its pin must not pin the frame forever).
void VM::SweepEarlyWakes(HeapFrame *hf) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::CoroLifeCycle);
  bool droppedAny = false;
  {
    std::lock_guard<std::mutex> lock(earlyWakeMutex_);
    for (size_t i = 0; i < earlyWakes_.size();) {
      if (earlyWakes_[i].first == hf) {
        earlyWakes_[i] = earlyWakes_.back();
        earlyWakes_.pop_back();
        GcUnref(reinterpret_cast<GcHeader *>(hf));
        droppedAny = true;
      } else {
        ++i;
      }
    }
  }
  // A dropped staged entry WAS the module's (single) late completion for an
  // abandoned park: nobody else will arrive to consume the abandonment, so
  // release its registry pin here.
  if (droppedAny && hf->nativeParkAbandoned) {
    ReleaseAbandonedPark(hf);
  }
}

void VM::CancelStagedNativeWake(HeapFrame *hf, void *ioContext) {
  if (hf == nullptr || ioContext == nullptr) {
    return;
  }
  bool droppedAny = false;
  {
    std::lock_guard<std::mutex> lock(earlyWakeMutex_);
    for (size_t i = 0; i < earlyWakes_.size();) {
      if (earlyWakes_[i].first == hf && earlyWakes_[i].second == ioContext) {
        earlyWakes_[i] = earlyWakes_.back();
        earlyWakes_.pop_back();
        GcUnref(reinterpret_cast<GcHeader *>(hf));
        droppedAny = true;
      } else {
        ++i;
      }
    }
  }
  // Same abandonment contract as SweepEarlyWakes: a cancelled staged entry
  // was the module's (single) late completion for an abandoned park - the
  // module is freeing the context, so nobody else will consume the
  // abandonment. Release its registry pin here.
  if (droppedAny && hf->nativeParkAbandoned) {
    ReleaseAbandonedPark(hf);
  }
}

void VM::RevokeStaleModuleWakes(HeapFrame *hf, void *newCtx) {
  if (hf == nullptr || newCtx == nullptr) {
    return;
  }
  bool droppedAny = false;
  {
    std::lock_guard<std::mutex> lock(earlyWakeMutex_);
    for (size_t i = 0; i < earlyWakes_.size();) {
      void *staleCtx = earlyWakes_[i].second;
      if (earlyWakes_[i].first == hf && staleCtx != nullptr && staleCtx != newCtx) {
        if (CoroTraceEnabled()) {
          std::fprintf(stderr, "[COROTRACE] install-revoke hf=%p id=%llu staleCtx=%p newCtx=%p\n", (void *)hf,
                       (unsigned long long)hf->logCoroId, staleCtx, newCtx);
        }
        earlyWakes_[i] = earlyWakes_.back();
        earlyWakes_.pop_back();
        GcUnref(reinterpret_cast<GcHeader *>(hf));
        droppedAny = true;
      } else {
        ++i;
      }
    }
  }
  // A revoked staged entry was the previous park's late completion: with the
  // frame installing a NEW module wait slot the old wait is over and nobody
  // else will consume its abandonment - release the registry pin here (same
  // contract as SweepEarlyWakes/CancelStagedNativeWake).
  if (droppedAny && hf->nativeParkAbandoned) {
    ReleaseAbandonedPark(hf);
  }
}

bool VM::MnIsDone(HeapFrame *hf) {
  if (!mnParallel_) {
    return hf->state == CORO_DONE;
  }
  std::lock_guard<std::mutex> lock(sched_->mu_);
  return hf->state == CORO_DONE;
}

void VM::EnqueueRunnable(HeapFrame *hf) {
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE %lld] enqueue hf=%p id=%llu state=%d parallel=%d owned=%d rc=%d from=%p tid=%s\n",
                 (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count() %
                             1000000),
                 (void *)hf, (unsigned long long)hf->logCoroId, (int)hf->state, (int)mnParallel_, (int)hf->schedOwned,
                 hf->refcount.load(std::memory_order_relaxed) & ~kInternedFlag, AL_RETURN_ADDRESS(),
                 GetTidStr().c_str());
  }
  // Park-teardown deferral: a frame whose stack is still being saved by a
  // park teardown (parkTeardown set, the park already published WAITING and
  // a waker may have flipped it READY) must not be queued yet - a popper
  // would win the READY->RUNNING claim and enter with an empty hf->stack
  // (double-run). Publish the deferred flag and let the teardown flush -
  // which runs after the stack swap-back - own the push. The seq_cst
  // store-then-load pairs with the flush's clear-then-exchange: whichever
  // side runs second observes the other, so the enqueue is neither lost
  // nor duplicated. This is the same handshake CoroUnblock performs
  // inline; centralizing it here closes the remaining enqueue paths
  // (result-wait wakeups, the worker post-slice re-enqueue) that raced
  // the teardown window.
  hf->deferredWake.store(true, std::memory_order_seq_cst);
  if (hf->parkTeardown.load(std::memory_order_seq_cst)) {
    return;
  }
  if (!hf->deferredWake.exchange(false, std::memory_order_seq_cst)) {
    // The parking thread's flush consumed the flag and owns the enqueue.
    return;
  }
  if (mnParallel_ && hf->schedOwned) {
    sched_->Enqueue(hf);
  } else if (mnParallel_) {
    // Main-owned coroutine woken from a worker thread: stage the wakeup under
    // pendingWakesMutex_ instead of pushing readyQueue_ directly (coordinator
    // territory, read/iterated on the main thread). The coordinator merges
    // staged wakeups before every readyQueue_ scan (DrainPendingWakes), and
    // the event-loop kick below makes a blocked coordinator re-check promptly.
    bool needKick = true;
    {
      std::lock_guard<std::mutex> lock(pendingWakesMutex_);
      if (std::find(pendingWakes_.begin(), pendingWakes_.end(), hf) == pendingWakes_.end()) {
        // Same queue-entry pin as CoroScheduler::Enqueue: a staged wakeup can
        // outlive every other holder, and DrainPendingWakes moves the pin to
        // the readyQueue_ entry unchanged (its dedup drop leaves it on the
        // readyQueue_ entry it found).
        if (!hf->queuePinned.load(std::memory_order_relaxed)) {
          GcRef(reinterpret_cast<GcHeader *>(hf));
          hf->queuePinned.store(true, std::memory_order_relaxed);
        }
        pendingWakes_.push_back(hf);
      } else {
        needKick = false;
      }
    }
    if (needKick && eventLoop_ != nullptr) {
      // Stop the loop (not just process posts): the coordinator's blocking
      // RunEventLoop only returns on StopEventLoop, and the loop-top re-check
      // is what picks the freshly enqueued coroutine up.
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE %lld] kick-eventloop hf=%p id=%llu\n",
                     (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count() %
                                 1000000),
                     (void *)hf, (unsigned long long)hf->logCoroId);
      }
      LangEventLoopPostCallback(
        eventLoop_, [](void *ctx) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
    } else if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] kick-SKIPPED hf=%p id=%llu needKick=%d loop=%p\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)needKick, (void *)eventLoop_);
    }
  } else {
    // Main-owned coroutines (mainCoro, exit-handler ephemerals, and anything
    // spawned before the scheduler started) stay on the main thread's queue.
    // A worker doing the enqueueing must nudge the coordinator: main may be
    // blocked in the event loop with no watcher armed (e.g. parked on
    // waitGroup.wait()), and a bare readyQueue_ push would never wake it.
    // Single-threaded runtime: no concurrent access, push directly.
    if (std::find(readyQueue_.begin(), readyQueue_.end(), hf) == readyQueue_.end()) {
      // Same queue-entry pin as CoroScheduler::Enqueue (readyQueue_ stores
      // raw pointers too; mainCoro / exit handlers arrive pre-pinned).
      if (!hf->queuePinned.load(std::memory_order_relaxed)) {
        GcRef(reinterpret_cast<GcHeader *>(hf));
        hf->queuePinned.store(true, std::memory_order_relaxed);
      }
      readyQueue_.push_back(hf);
    }
    // Pump-window kick: the push may come from an event-loop callback (timer
    // or native completion resuming a coroutine) running on the coordinator
    // thread while it waits INSIDE RunEventLoop. The loop only returns on a
    // stop, so without a kick the READY coroutine stays undriven until the
    // next unrelated event (undriven waitAll worker at AL_CO_MAXPROCS=1).
    // The old coordinatorPumping_ gate lost exactly that race: a push
    // landing between the coordinator's park and its pump entry (or between
    // pump rounds) skipped the kick, and the coordinator then entered a
    // pump with nothing armed while the READY coroutine sat in
    // readyQueue_ (the quiescent-pump hang downstream). StopEventLoop is
    // idempotent and consumed at the next pump entry, so kick
    // unconditionally.
    if (eventLoop_ != nullptr) {
      lang::StopEventLoop(eventLoop_);
    }
  }
}

std::string VM::FormatUnobservedFaultLine(const HeapFrame *hf) const {
  const std::string &fname = !hf->faultFilename.empty() ? hf->faultFilename : filename();
  const std::string &cls = !hf->faultClassName.empty() ? hf->faultClassName : "RuntimeError";
  // Same line<=0 convention as ReportError: a position-less fault (e.g. the
  // honest-cancel DONE conversion records faultLineno = 0) prints
  // "file: class: message" - a bare "file:0:0:" would dress the missing
  // position up as coordinates.
  if (hf->faultLineno <= 0) {
    return fname + ": " + cls + ": " + hf->faultMessage + "\n";
  }
  return fname + ":" + std::to_string(hf->faultLineno) + ":" + std::to_string(hf->faultColStart) + ": " + cls + ": " +
         hf->faultMessage + "\n";
}

void VM::MarkUnobservedFault(HeapFrame *hf) {
  // Idempotent + race-free: the same fault is classified on several
  // completion paths (the slice-end pump-contain classify and the unified
  // DONE bookkeeping), and the marker races the consuming observation on
  // another worker. The CAS claim keeps the pair exactly-once: a mark that
  // loses to a concurrent observation (state already settled) must not
  // count the fault, and an observation that arrives after the mark sees
  // the counted state and consumes the counter.
  uint8_t expected = 0;
  if (!hf->faultUnobservedState.compare_exchange_strong(expected, 1, std::memory_order_acq_rel)) {
    return;
  }
  // Unobserved fault accounting: nobody holds an observation on this
  // coroutine. The legacy contract kills the process at the next scheduling
  // point; under parallel timing the observer may register a moment later
  // (its try block still catching the delivery), so the fatal is DEFERRED:
  // record it and let Run() report + exit(1) at the end of a
  // normally-completing program. Observed faults are delivered catchable at
  // the observer instead.
  unobservedFault_.store(true, std::memory_order_release);
  unobservedFaultCount_.fetch_add(1, std::memory_order_acq_rel);
  if (unobservedFaultCount_.load(std::memory_order_acquire) == 1) {
    std::lock_guard<std::mutex> lock(unobservedFaultMu_);
    unobservedFaultFile_ = !hf->faultFilename.empty() ? hf->faultFilename : filename();
    unobservedFaultLine_ = hf->faultLineno;
    unobservedFaultCol_ = hf->faultColStart;
    unobservedFaultClass_ = !hf->faultClassName.empty() ? hf->faultClassName : "RuntimeError";
    std::string msg = hf->faultMessage;
    const std::string kCoroPrefix = "unhandled exception in coroutine: ";
    if (msg.compare(0, kCoroPrefix.size(), kCoroPrefix) == 0) {
      msg = msg.substr(kCoroPrefix.size());
    }
    unobservedFaultMsg_ = msg;
    EmitExceptionEvent("coro_fault", unobservedFaultClass_, msg, unobservedFaultFile_, unobservedFaultLine_,
                       hf->logCoroId);
  }
  // Eager surface: the deferred fatal only fires when Run() completes
  // normally, but a fault that starves its observers wedges the process and
  // dies to the watchdog abort instead - that path bypasses the exit report
  // entirely. Print one line per newly-marked frame in the top-level error
  // format so the fault site is visible immediately, whether the process
  // later recovers (an observer registers and consumes the fault) or aborts.
  {
    std::fprintf(stderr, "%s", FormatUnobservedFaultLine(hf).c_str());
    std::fflush(stderr);
  }
}

std::string VM::FormatUnobservedFaults() {
  std::lock_guard<std::mutex> lock(unobservedFaultMu_);
  if (!unobservedFault_.load(std::memory_order_acquire)) {
    return "";
  }
  std::string out =
    "  Unobserved coroutine faults: " + std::to_string(unobservedFaultCount_.load(std::memory_order_acquire)) + "\n";
  out += "    " + unobservedFaultClass_ + ": " + unobservedFaultMsg_ + "  (" + unobservedFaultFile_ + ":" +
         std::to_string(unobservedFaultLine_) + ":" + std::to_string(unobservedFaultCol_) + ")\n";
  return out;
}

void VM::StdoutTeardown(HeapFrame *hf) {
  if (hf == nullptr) {
    return;
  }
  // A coro that dies while parked on a full stdout buffer (cancelled /
  // faulted before its write resumed) must not leave its registry entry
  // behind: the writability callback skips entries whose write state is
  // gone, so a stale entry keeps the level-triggered watch alive on an
  // always-writable pty and the drain loop starves the whole scheduler.
  // Same cleanup contract as ChannelSelectTeardown/WgWaitTeardown.
  EraseStdoutBlockedCoro(hf);
  // Same contract for the ownership lock queue: a coro that dies as a lock
  // waiter (it called a write while another coroutine owned the stream, and
  // was cancelled/faulted before its turn came) must not stay in
  // stdoutLockWaiters_. WakeNextStdoutWaiter hands the release wake to the
  // queue front; a dead front entry consumes the wake via a rejected
  // CoroUnblock and every waiter behind it strands forever.
  EraseStdoutLockWaiter(hf);
  if (stdoutWriteOwner_.load(std::memory_order_acquire) == hf) {
    // The owner keeps the stream across an EAGAIN park; a dying owner must
    // hand it back or every future writer parks on a dead owner forever.
    ReleaseStdoutOwnership(hf);
  }
}

// Primitive-state teardown WITHOUT the ownership bookkeeping: the same
// disposal list FinishCoro runs, but no finishBookkeeping mark, no
// resultWaiter wake, no registry prune and no queue-reference GcUnref. Used
// by the classify-rethrow path: the observer receives the fault by
// unwinding out of the drive loop, which skips the normal post-drive
// completion path - the teardowns must run NOW (a DONE frame still holding
// park states would stall everything waiting on its death), but the
// OWNERSHIP releases must NOT: the frame is typically still queued, and the
// queue entry keeps its reference until the sweep's FinishCoro pops it.
// Consuming that reference early left a queued entry whose frame could be
// freed (or re-sliced with a cleared stack) - heap corruption. Every
// disposal here is idempotent, so the sweep's FinishCoro re-running them is
// a no-op.
void VM::FinishCoroTeardownOnly(HeapFrame *hf) {
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::CoroLifeCycle);
  ChannelSelectTeardown(hf);
  WgWaitTeardown(hf);
  StdoutTeardown(hf);
  WaitAnyParkTeardown(hf);
  ChannelDetachParked(hf);
  MutexDetachParked(hf);
  WgDetachParked(hf);
  EraseStdinBlockedCoro(hf);
  DetachResultWait(hf);
}

void VM::FinishCoro(HeapFrame *hf) {
  // Defer while the completing slice is inside its DONE-path ownership
  // window (HeapFrame::sliceFinishing): the unref below would free and
  // slab-poison the frame under the runner's remaining DONE-path writes.
  // The window only guards cross-thread finishers, so the deferral is gated
  // to the parallel scheduler - the single-executor form finishes frames on
  // the completing thread itself and never races the window. The runner's
  // own post-slice FinishCoro runs after the window closed and proceeds; a
  // deferred caller drops out without claiming, so the window does not
  // wedge the exactly-once bookkeeping.
  if (mnParallel_ && hf->sliceFinishing.load(std::memory_order_acquire)) {
    return;
  }
  memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::CoroLifeCycle);
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] finish-coro hf=%p id=%llu faulted=%d msg=%.80s resultType=%d rcBefore=%d\n",
                 (void *)hf, (unsigned long long)hf->logCoroId, (int)hf->faulted, hf->faultMessage.c_str(),
                 (int)hf->result.Type(), hf->refcount.load(std::memory_order_relaxed) & ~kInternedFlag);
  }
  // Exactly-once: the frame can complete on several paths (worker pop,
  // assist drive, the legacy readyQueue_ sweeps) and any of them may call
  // this; the ownership GcUnref and the unobserved-fault accounting must
  // not repeat.
  if (hf->finishBookkeeping.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  // Live-coroutine accounting (--max-coroutines): every coroutine creation
  // incremented through SpawnCoroFromStack; completion decrements here
  // under the same exactly-once gate.
  liveCoroCount_.fetch_sub(1, std::memory_order_relaxed);
  // A coroutine that faulted (or was cancelled) while parked in a
  // channelSelect never resumes the instruction: dispose its poll-timer
  // state here so the timer and its heap context do not outlive the frame.
  // Same disposal for a wg.wait(timeout) timer armed by the dead frame, and
  // for the stdout park registry (a cancelled stdout writer must not wedge
  // the writability watch).
  ChannelSelectTeardown(hf);
  WgWaitTeardown(hf);
  StdoutTeardown(hf);
  WaitAnyParkTeardown(hf);
  // The dead frame must not hold waiter entries in any primitive: a
  // handoff to a dead waiter silently loses the value (its wake is
  // rejected), and a stale mutex/wg waiter jams the queue. The park paths
  // normally erase their own entry on re-dispatch; this covers the windows
  // where the frame dies with an entry still registered.
  ChannelDetachParked(hf);
  MutexDetachParked(hf);
  WgDetachParked(hf);
  // Same contract for the stdin registry: a dead reader's entry would
  // CoroUnblock freed memory (or a slab-reused frame) at the next
  // feedInput/StdinReadyCallback.
  EraseStdinBlockedCoro(hf);
  // A frame that dies while parked as a result observer (MnWaitForResult)
  // leaves a stale registration plus a pin on its target: deregister both
  // or the pin keeps the target's refcount elevated forever.
  DetachResultWait(hf);
  PruneParkedNativeCoros();
  hf->retainedClosure = Slot();
  // Result-wait observers register in resultWaiters under BOTH runtimes
  // (the waitAny worker park is runtime-agnostic): drain and wake them.
  // The parallel runtime mutates the lists under the scheduler lock; the
  // single-worker runtime is single-threaded and needs no lock - skipping
  // the drain there stranded a parked observer whose target completed
  // (nothing else re-dispatches a WAITING frame with no driver).
  std::vector<HeapFrame *> waiters;
  if (sched_ != nullptr) {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    waiters = hf->resultWaiters;
    hf->resultWaiters.clear();
  } else {
    waiters = hf->resultWaiters;
    hf->resultWaiters.clear();
  }
  if (hf->faulted && waiters.empty() && !hf->scopeObserved.load(std::memory_order_acquire) &&
      !hf->faultExemptUnobserved.load(std::memory_order_acquire)) {
    MarkUnobservedFault(hf);
  }
  // Direct wake (no CoroUnblock context matching): these waiters parked via
  // MnParkForResult, which preserves their enclosing native wait slot -
  // a context-matched wake would be rejected as foreign and strand them.
  for (auto *waiter : waiters) {
    if (!waiter->TryTransition(CORO_WAITING, CORO_READY)) {
      continue;
    }
    EnqueueRunnable(waiter);
  }
  // The single ownership GcUnref below consumes the queue-entry pin for
  // pinned frames (queuePinned cleared first) and the legacy spawn/ownership
  // anchors for the rest - exactly one backing reference, never two. The
  // finish-unref trace line must be built BEFORE the unref: when it drops
  // the count to zero the frame is freed (slab-poisoned) and reading
  // hf->logCoroId / hf->refcount afterwards is a free-then-read (ASan
  // use-after-poison, observed on the M:N pty churn probe).
  const unsigned long long finishCoroId = hf->logCoroId;
  // Exit-handler window anchor: when the finishing frame is main, the exit
  // handlers run after the ownership unref below would free it, and the
  // handler slices' module-var sync resolves its partner through mainCoro_.
  // Hold one extra unit from here until Run() releases it after
  // RunExitHandlers; the held flag makes the release a no-op when main never
  // reached completion (an OOM unwind skips FinishCoro, so no unit to drop).
  if (hf == mainCoro_) {
    exitHandlerAnchorHeld_ = true;
    GcRef(reinterpret_cast<GcHeader *>(hf));
  }
  const int rcAfter = hf->refcount.load(std::memory_order_relaxed) & ~kInternedFlag;
  hf->queuePinned.store(false, std::memory_order_relaxed);
  GcUnref(reinterpret_cast<GcHeader *>(hf));
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] finish-unref hf=%p id=%llu rcAfter=%d\n", (void *)hf, finishCoroId, rcAfter - 1);
  }
}

void VM::MnWorkerLoop() {
  // Alternate signal stack for this worker: sigaltstack is a per-thread
  // property, and a stack-overflow fault on a worker must still reach the
  // crash forensics (SA_ONSTACK handlers run on the registered alt stack).
  lang::RegisterSignalAltStack();
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] worker-loop enter tid=%s\n", GetTidStr().c_str());
  }
  auto *exec = new VMExec();
  BindExec(exec);
  int workerId = -1;
  uint64_t popTick = 0;
  std::atomic<int> phase{0};
  {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    workerId = static_cast<int>(sched_->execs_.size());
    exec->schedWorkerId_ = workerId;
    sched_->execs_.push_back(exec);
  }
  {
    std::lock_guard<std::mutex> pl(sched_->phaseMutex_);
    while (static_cast<int>(sched_->workerPhase_.size()) < workerId) {
      sched_->workerPhase_.push_back(nullptr);
    }
    if (workerId == static_cast<int>(sched_->workerPhase_.size())) {
      sched_->workerPhase_.push_back(&phase);
    }
  }
  // Any exception escaping the dispatch loop on a worker thread means the
  // scheduler's invariants are already broken and no coordinator-side
  // recovery can be coordinated safely: report and stop the process hard
  // (std::_Exit skips teardown the broken state could not survive).
  // The running coroutine is tracked outside the try so the fatal report
  // can name it: the ALang call chain lives on the heap frame, not the C++
  // stack, so it stays recoverable after the exception unwinds to here.
  HeapFrame *fatalHf = nullptr;
  try {
    for (;;) {
      MnEnterSafepointIfRequested();
      if (fatalPanicPending_.load(std::memory_order_acquire)) {
        // A worker hit an unrecovered panic: the coordinator is
        // killing the process - workers must not dismantle shared state, so
        // just stop dispatching. No user code may run after the panic printed.
        break;
      }
      MaybeSimulateBarrierStraggler();
      HeapFrame *hf = nullptr;
      bool finishPopped = false;
      {
        std::unique_lock<std::mutex> lock(sched_->mu_);
        if (sched_->shutdown_ && (!sched_->drainOnShutdown_ || sched_->AllQueuesEmpty())) {
          break;
        }
        hf = sched_->PopFor(workerId, popTick);
        ++popTick;
        if (hf == nullptr) {
          ++sched_->idleCount_;
          phase.store(0, std::memory_order_relaxed);
          sched_->cv_.wait(lock,
                           [this] { return sched_->shutdown_ || !sched_->AllQueuesEmpty() || sched_->gcRequested_; });
          phase.store(4, std::memory_order_relaxed);
          --sched_->idleCount_;
          if (sched_->shutdown_ && (!sched_->drainOnShutdown_ || sched_->AllQueuesEmpty())) {
            break;
          }
          if (sched_->AllQueuesEmpty()) {
            continue;  // woken for a safepoint request
          }
          hf = sched_->PopFor(workerId, popTick);
          ++popTick;
          if (hf == nullptr) {
            continue;
          }
        }
        // Queue hygiene: stale entries for a coroutine that is already owned
        // (RUNNING) or parked again (WAITING) are dropped here - its runner or
        // wakeup path will re-enqueue it. Ownership itself is claimed inside
        // RunCoroSlice (READY/SUSPENDED -> RUNNING CAS), which arbitrates when
        // a duplicate queue entry let two workers pull the same frame: exactly
        // one wins the slice, the loser just drops the entry. DONE entries are
        // finished OUTSIDE the lock (FinishCoro takes sched_->mu_).
        if (hf->state == CORO_DONE) {
          finishPopped = true;
        } else if (hf->state == CORO_RUNNING || hf->state == CORO_WAITING ||
                   hf->parkTeardown.load(std::memory_order_seq_cst)) {
          // Mid-park-teardown frames (a waker may have flipped them READY
          // while the parking thread still holds their stack) are dropped
          // here too: the teardown flush re-enqueues them after the stack
          // swap-back. EnqueueRunnable's deferral keeps fresh entries out;
          // this drop covers any stale entry enqueued before that gate.
          if (CoroTraceEnabled()) {
            std::fprintf(stderr, "[COROTRACE] pop-drop hf=%p id=%llu state=%d\n", (void *)hf,
                         (unsigned long long)hf->logCoroId, (int)hf->state);
          }
          hf = nullptr;
        }
      }
      if (finishPopped) {
        FinishCoro(hf);
        continue;
      }
      if (hf == nullptr) {
        continue;
      }
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE %lld] worker-run hf=%p id=%llu state=%d\n",
                     (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count() %
                                 1000000),
                     (void *)hf, (unsigned long long)hf->logCoroId, (int)hf->state);
      }
      phase.store(4, std::memory_order_relaxed);
      // Worker-busy census: covers the pop-run-post-slice window. The
      // quiescence deadlock check reads it because a frame between the slice
      // end and its re-enqueue is invisible to every queue scan yet may still
      // act as a waker.
      mnWorkersBusy_.fetch_add(1, std::memory_order_acq_rel);
      {
        // Worker top-level slice: no observer exists on this thread, so faults
        // take the sliceNoObserver containment inside RunCoroSlice. The guard
        // (not a bare flag set/clear) keeps the marker exception-safe: a slice
        // that escapes via a non-contained unwind must not leave the marker
        // set for the next popped frame.
        SliceFaultClassifyGuard classifyGuard(E(), nullptr, true);
        fatalHf = hf;
        RunCoroSlice(hf, StressSliceSize());
        fatalHf = nullptr;
      }
      // Stress scheduling: slices are shrunk (see StressSliceSize) and each is
      // followed by a forced worker hand-off, so coroutines migrate threads at
      // every opportunity and race windows widen far beyond production timing
      // (repro amplifier for low-probability M:N races: AL_CO_SCHED_STRESS=on
      // turns "1 failure in 100 runs" into "failure on most runs of the same
      // test").
      if (mnStress_) {
        std::this_thread::yield();
      }
      phase.store(0, std::memory_order_relaxed);
      // A frame whose in-slice claim was lost (another runner took it between
      // our pop and the claim) is still RUNNING on its owner thread: leave
      // affinity and scheduling of it to that owner.
      if (hf->state != CORO_RUNNING) {
        hf->lastRunner.store(workerId, std::memory_order_relaxed);
        if (CoroTraceEnabled()) {
          std::fprintf(stderr, "[COROTRACE] post-slice hf=%p id=%llu state=%d\n", (void *)hf,
                       (unsigned long long)hf->logCoroId, (int)hf->state);
        }
        if (hf->state == CORO_READY || hf->state == CORO_SUSPENDED) {
          // Route through EnqueueRunnable, never the raw queue push: this
          // re-enqueue can execute arbitrarily late (the worker may have been
          // preempted between the slice return and here), and by then the
          // frame may already be parked again in a LATER slice whose teardown
          // still holds its stack - the state read above then reflects that
          // later cycle. EnqueueRunnable's park-teardown deferral hands the
          // push to that teardown's flush, which runs after the stack
          // swap-back, instead of queueing a frame a popper would claim with
          // an empty stack.
          EnqueueRunnable(hf);
        } else if (hf->state == CORO_DONE) {
          FinishCoro(hf);
        }
      }
      // CORO_WAITING: parked mid-slice; completion re-enqueues via CoroUnblock.
      mnWorkersBusy_.fetch_sub(1, std::memory_order_acq_rel);
    }
  } catch (const std::exception &e) {
    std::fprintf(stderr, "[FATAL] scheduler worker thread exception: %s\n", e.what());
    if (fatalHf != nullptr) {
      std::fprintf(stderr, "[FATAL] running coroutine id=%llu state=%d frames=%zu (cap %zu)\n",
                   (unsigned long long)fatalHf->logCoroId, (int)fatalHf->state, fatalHf->stack.size(),
                   fatalHf->stack.capacity());
      // Mid-slice the coroutine's frames are swapped into the executor's
      // frameStack_ (hf->stack stays empty), so the throwing ALang call
      // chain lives there - dump both sides.
      auto dumpFrames = [this](const char *tag, const std::vector<Frame> &stk, size_t depth) {
        std::fprintf(stderr, "[FATAL] %s frames=%zu depth=%zu\n", tag, stk.size(), depth);
        // Live frames sit below depth; pre-allocated shell frames (the
        // slice-end resize) sit above and carry code=0 - walk the live
        // region top-down.
        size_t live = depth < stk.size() ? depth : stk.size();
        size_t dumped = 0;
        for (size_t fi = live; fi > 0 && dumped < 16; --fi) {
          const Frame &fr = stk[fi - 1];
          const char *nm = CodeNameForDump(fr.code);
          std::fprintf(stderr, "[FATAL]   %s frame pc=%zu code=%zu %s\n", tag, fr.pc, fr.code,
                       nm != nullptr ? nm : "?");
          ++dumped;
        }
      };
      if (!fatalHf->stack.empty()) {
        dumpFrames("hf-stack", fatalHf->stack, fatalHf->stackDepth);
      }
      if (!E().frameStack_.empty()) {
        dumpFrames("exec-stack", E().frameStack_, E().frameDepth_);
      }
      std::fflush(stderr);
    }
    std::_Exit(EXIT_FAILURE);
  } catch (...) {
    std::fprintf(stderr, "[FATAL] scheduler worker thread unknown exception\n");
    std::_Exit(EXIT_FAILURE);
  }
  {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    for (size_t i = 0; i < sched_->execs_.size(); ++i) {
      if (sched_->execs_[i] == exec) {
        sched_->execs_.erase(sched_->execs_.begin() + static_cast<ssize_t>(i));
        break;
      }
    }
    // Defer the deletion to MnShutdownWorkers' post-join step: a barrier
    // collection may be mid-mark against a RegisteredExecs() snapshot that
    // still names this exec (shutdown flipped this thread's waits while the
    // round ran) - deleting here would free the snapshot's pointee mid-trace.
    sched_->retiredExecs_.push_back(exec);
  }
  // Flush this worker's deferred data-child release batch before the thread
  // exits: the residue would otherwise be dropped by the TLS destructor path
  // only at thread termination - flush here so the pins reach the pending
  // list while the VM is still alive and the next drain releases them.
  GcCollector::instance().FlushThreadDataReleaseBatch();
  BindExec(nullptr);
}

// --- Native wait points -------------------------------------------------
// Long BLOCKING syscalls executed inline on an executor thread (a pty write
// into a full buffer, a FIFO open, a filesystem read on a slow handle) cannot
// reach a safepoint arrival point: SIGURG preemption and the barrier
// handshake both end at the syscall boundary, so a round requested while the
// thread is blocked would wait for a quorum that never completes (the
// watchdog's only recovery is to abort the process). The wait-point protocol
// makes such a thread provably quiescent instead: between Begin and End the
// thread performs NO heap operations (the wrapped region is the pure syscall
// wait - results are built after End), its frame stack is stable for the mark
// walk, so the quorum predicate counts it as arrived-equivalent:
// safepointCount_ + waitPointCount_ == totalWorkers_.
//
// Modules reach the protocol through the LangModuleApi BeginNativeWait/
// EndNativeWait surface; calls from non-executor threads (work queues,
// embedders without a scheduler) and from the collecting thread itself are
// transparent no-ops.
void ExecutorNativeWaitBegin() {
  VM *vm = VM::t_boundVm;
  if (vm == nullptr || vm->sched_ == nullptr) {
    return;
  }
  // Executor membership: bound worker execs (schedWorkerId_ >= 0) or the
  // coordinator (constructing thread). Pool members (schedWorkerId_ < 0)
  // hold their quorum membership through poolMembers_ - not wait-pointed
  // (counting them here would double-count against the executor total).
  VMExec *e = VM::CurrentThreadExec();
  const bool isMain = std::this_thread::get_id() == vm->mainThreadId_;
  const bool isExecutor = (e != nullptr && e->schedWorkerId_ >= 0) || isMain;
  if (!isExecutor) {
    return;
  }
  auto &sched = *vm->sched_;
  // Only the collecting thread runs module code while collecting_ (everyone
  // else is parked at the barrier): its wait points must not inflate the
  // count mid-round.
  if (sched.collecting_) {
    return;
  }
  // Per-exec registration: sysmon's targeted preemption skips this executor
  // while the depth is positive (SIGURG from inside a syscall only causes
  // spurious EINTR - it can never reach a cadence check).
  VMExec *exec = e != nullptr ? e : vm->execCtx_;
  exec->nativeWaitDepth_.fetch_add(1, std::memory_order_relaxed);
  if (!sched.gcPendingFlag_.load(std::memory_order_acquire)) {
    // Fast path: no round pending. A request racing the increment is covered
    // by the barrier waiters' bounded wait_for re-test, which re-reads
    // waitPointCount_ (<= 250ms quorum delay).
    sched.waitPointCount_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  std::lock_guard<std::mutex> lock(sched.mu_);
  sched.waitPointCount_.fetch_add(1, std::memory_order_relaxed);
  // A parked barrier waiter may now see the quorum complete: wake it.
  sched.gcCv_.notify_all();
}

void ExecutorNativeWaitEnd() {
  VM *vm = VM::t_boundVm;
  if (vm == nullptr || vm->sched_ == nullptr) {
    return;
  }
  auto &sched = *vm->sched_;
  // Mirror Begin's membership test: pool members never incremented (their
  // quorum lives in poolMembers_), so they must not decrement either.
  VMExec *e = VM::CurrentThreadExec();
  const bool isExecutor = (e != nullptr && e->schedWorkerId_ >= 0) || std::this_thread::get_id() == vm->mainThreadId_;
  if (!isExecutor) {
    return;
  }
  VMExec *exec = (e != nullptr && e->schedWorkerId_ >= 0) ? e : vm->execCtx_;
  // Depth-gated pairing: Begin incremented waitPointCount_ exactly when it
  // got past its collecting_ gate (nativeWaitDepth_++ follows it), so the
  // depth tells whether THIS thread holds a registration. The old early
  // return on collecting_ here leaked the registration whenever a NEW
  // round's collection was in flight at End time (back-to-back rounds under
  // allocation pressure): the count inflated every round after it, fired
  // later rounds with unparked mutators still mutating the heap (the slab
  // ledger corruption flood), and finally pushed safepointCount_ +
  // waitPointCount_ past totalWorkers_ so the quorum predicate could never
  // hold again - the permanent barrier (the heartbeat-stall face).
  //
  // A mid-round decrement is safe: the round in flight already consumed its
  // quorum and the predicate is not re-tested until the next request, which
  // must see the corrected current state.
  // A mid-round decrement is safe: the round in flight already consumed its
  // quorum and the predicate is not re-tested until the next request, which
  // must see the corrected current state. The CAS keeps the depth
  // non-negative: a fetch_sub blindly could underflow it (the collector's
  // own End - its Begin skipped the registration while its round ran - once
  // drove the counter to -1, which then swallowed EVERY later bracket's
  // release on that thread and re-leaked the count).
  int depth = exec->nativeWaitDepth_.load(std::memory_order_relaxed);
  while (depth > 0) {
    if (exec->nativeWaitDepth_.compare_exchange_weak(depth, depth - 1, std::memory_order_relaxed)) {
      std::lock_guard<std::mutex> lock(sched.mu_);
      sched.waitPointCount_.fetch_sub(1, std::memory_order_relaxed);
      break;
    }
  }
  if (depth <= 0) {
    // Begin never registered (the collector inside its own round, or an
    // unbalanced End): nothing to give back.
    return;
  }
  // Re-enter the barrier machinery as a regular executor for BOTH cases:
  // a round that was merely REQUESTED blocks here until its quorum completes
  // (this arrival counts toward it) and the collection drains, and a round
  // already IN FLIGHT blocks on the arrival loop's collecting_ gate until it
  // drains (waited without counting, then re-arrives into any newly requested
  // round). The old in-flight early return let this thread's native tail and
  // the resumed slice mutate a heap a round was draining - the resumed
  // mutator's closure captures pushed the unsynchronized allUpvalues_ list
  // while the round's upvalue reaper was unlinking+deleting dead nodes,
  // leaving a dangling entry that a later round double-freed (libmalloc
  // "pointer being freed was not allocated" inside DrainOnlyRound's inlined
  // reap walk). Single-worker mode DEPENDS on this arrival: with no other
  // executor, a pending round can only be run by this thread (draining inside
  // End instead would wait for a collection nobody can run).
  vm->MnEnterSafepointIfRequested();
}
// GC safepoint barrier: when a threshold request is pending, every executor
// (workers + main) stops between slices; the last one to arrive runs the
// collection while all others stay parked. Called with no GC references held
// in C++ locals (slice boundaries only).
//
// Pool-thread participants (CallFunctionAndReturn on non-executor threads)
// arrive at the nested dispatch loop's cadence check instead. They count
// into the quorum via poolArrived_ but NEVER run the collection: GcMarkRoots
// walks coordinator-only structures (readyQueue_, pending wake drains) that
// a pool thread must not touch. When a pool arrival (or a member's leave,
// see PoolQuorumLeave) completes the quorum, quorumReached_ wakes a parked
// executor which claims the collection under mu_.
void VM::MnEnterSafepointIfRequested() {
  // Newborn-batch splice (see GcCollector::FlushNewbornBatch): one lock per
  // rotation when the batch is non-empty, amortized over the allocations the
  // rotation dispatched.
  GcCollector::instance().FlushNewbornBatch();
  // Deferred data-child release batch: same splice discipline. A detached
  // child's pending pin must be collector-visible before any round body (the
  // drains enumerate it) or the rc audit reads it as an unaccounted unit.
  GcCollector::instance().FlushThreadDataReleaseBatch();
  if (sched_ == nullptr || !sched_->gcPendingFlag_.load(std::memory_order_acquire)) {
    return;
  }
  // GcGuard active: this thread is inside a C++ region holding unrooted GC
  // temporaries (list/set/dict intrinsic construction, native adapters). The
  // guard only suppresses THIS thread's inline collection - a barrier round
  // runs on another thread and would sweep those temporaries. Defer the
  // arrival: guards are instruction-scoped, so the next cadence check past
  // the region's exit arrives and the barrier wait stays bounded.
  //
  // The deferral is only sound for a merely-PENDING round: the quorum cannot
  // complete without this thread, so none runs while it mutates under the
  // guard. An IN-FLIGHT round (collecting_) is different - it already runs on
  // another thread and this thread is about to keep mutating (native-call
  // adapters hold the guard across the whole call, including the native wait
  // bracket and the result-construction tail after EndNativeWait). Block on
  // the collecting_ gate until the round drains before resuming: the wait
  // itself touches no heap, and the guard-held temporaries a full-mode round
  // needs to keep alive are covered by the native-held refs registry
  // (gc_root_walk.h SnapshotNativeHeldRefs), so this neither creates a new
  // sweep hazard nor sweeps the caller's C++ locals.
  // The container lock gets the same treatment. The collector walks
  // containers under that lock (ForEachGcChild), so a thread that sits in
  // the barrier while holding it blocks the very round it waits for; and
  // with the quorum still open, every other executor that needs a container
  // op blocks on the lock behind it instead of arriving, so the quorum never
  // completes. The lock is held across the observer callbacks a container
  // read or write invokes, which reach this check through their nested
  // dispatch loop. A merely pending round cannot start without this thread,
  // so deferring the arrival is safe: the thread arrives at its first check
  // past the lock. An in-flight round is waited out with this thread's
  // container-lock holds given up for the wait and taken back afterwards.
  const size_t containerLockHolds = E().lockLedger_.size();
  if (GcCollector::DisableDepth() > 0 || containerLockHolds > 0) {
    if (!sched_->collecting_) {
      return;
    }
    for (size_t i = 0; i < containerLockHolds; ++i) {
      containerMutex_.unlock();
    }
    E().lockLedger_.clear();
    {
      std::unique_lock<std::mutex> lock(sched_->mu_);
      sched_->gcCv_.wait(lock, [this] { return !sched_->collecting_ || sched_->shutdown_; });
    }
    for (size_t i = 0; i < containerLockHolds; ++i) {
      containerMutex_.lock();
      E().lockLedger_.push_back(&containerMutex_);
    }
    return;
  }
  // Thread-cache integrity at the barrier: each arriving thread walks its
  // OWN cache chains - the residency neither the shared-freelist walk nor
  // the canary window covers (the FA-class crash faulted exactly there).
  // Bounded (kCacheHighWater per bucket), once per GC round per thread.
  GcCollector::instance().slab().VerifyThreadCaches();
  const bool isPool = E().schedWorkerId_ < 0;
  // Clock for the paced-continuation gate below (reached only when a round
  // is pending - the no-pending fast path above never pays for it).
  const int64_t nowMs =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  std::unique_lock<std::mutex> lock(sched_->mu_);
  // Shared collection body: runs the round with the quiesced-heap window.
  // Called with mu_ held and the caller's own arrival increment counted in;
  // releases that increment at the end (every barrier waiter still owes its
  // own decrement on wake).
  auto runCollection = [&](void) -> void {
    auto &gc = GcCollector::instance();
    const GcRoundKind kind = sched_->gcRequestedKind_;
    sched_->collecting_ = true;
    sched_->collectInFlight_.store(1, std::memory_order_relaxed);
    sched_->collectStartMs_.store(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count(),
      std::memory_order_relaxed);
    const size_t candidatesBefore = gc.QueuedCandidateCount();
    gc.BeginSweep();
    lock.unlock();
    try {
      if (kind == GcRoundKind::kDrain) {
        // Drain-only round: retired container buffers and trapped pages return
        // to circulation. No mark/sweep - allocator churn must not demand full
        // collections. GcMarkRoots is skipped, so no roots timing is handed
        // over. This is the rc mode's automatic round body.
        gc.DrainOnlyRound();
      } else if (kind == GcRoundKind::kCycle) {
        // Trial-deletion round over the candidate subgraph (gc_cycle.cc): RC
        // stays the reclamation main path; an automatic round reclaims
        // refcount-positive islands over the candidate buffer's slice, an
        // EXPLICIT round (the user's break-a-cycle tool, any process mode)
        // seeds from the root-mark walk's unmarked set instead. Collector-less
        // builds never capture candidates and refuse explicit cycle collects
        // at registration, so the bodies are unreachable there; the guard
        // keeps the stripped symbols out of the link.
        if constexpr (kGcCollectorsBuilt) {
          if (sched_->gcExplicit_) {
            gc.ExplicitCycleRound();
          } else {
            gc.CycleRound();
          }
        }
      } else if (kind == GcRoundKind::kFull) {
        // Forensic mark-sweep round (gc_full.cc): global-root marking + the
        // all-objects sweep with grace/verdict. Explicitly requestable in any
        // process mode (the gc module's collect("full")).
        if constexpr (kGcCollectorsBuilt) {
          // Dead upvalues release their captured values BEFORE the mark: the
          // closure root rule traces captured values only through reachable
          // closures, so a dead upvalue's target may be unmarked, and the
          // sweep would free it before a post-sweep reap could release the
          // unit (GcUnref on freed memory). At the barrier no mutator can
          // create new dead upvalues mid-round.
          ReapDeadUpvalues();
          const int64_t rootsStart =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
              .count();
          GcMarkRoots();
          gc.SetRootsMs(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
              .count() -
            rootsStart);
          gc.Collect();
        }
      } else {
        // kDiag: the diagnostic round (the gc module's read-only surface) - a
        // single barrier pass over the quiesced heap, no convergence, no
        // reclamation. The request/report travel through the collector's diag
        // slots. Runs ONLY when a request is staged: the convergence epilogue
        // below re-arms the barrier without touching the round kind, so a
        // displaced or consumed diagnostic must not re-execute against the
        // collector's cleared slots (the retainers/auditObject walk
        // dereferences the target). A displaced staged request is re-armed by
        // the cadence hook's DiagStaged branch, so skipping here loses
        // nothing - and the skip reads as a zero-progress round, ending the
        // displaced convergence cleanly.
        if (gc.DiagStaged()) {
          gc.DiagRound();
        }
      }
    } catch (...) {
      // The round body must never leak the barrier state: every executor
      // parks at the barrier predicate on collecting_/gcPendingFlag_, so an
      // escaped exception would wedge the whole VM and leave deferred
      // releases undrained forever. End the sweep, re-arm the quorum, then
      // propagate. (Finalizer exceptions are swallowed at their dispatch;
      // this is defense in depth for any other escape.)
      try {
        gc.EndSweep();
      } catch (...) {
      }
      sched_->collectInFlight_.store(0, std::memory_order_relaxed);
      lock.lock();
      sched_->collecting_ = false;
      sched_->gcRequested_ = false;
      sched_->gcPendingFlag_.store(false, std::memory_order_release);
      sched_->quorumReached_ = false;
      throw;
    }
    gc.EndSweep();
    sched_->collectInFlight_.store(0, std::memory_order_relaxed);
    sched_->collectCount_.fetch_add(1, std::memory_order_relaxed);
    lock.lock();
    sched_->collecting_ = false;
    sched_->gcRequested_ = false;
    sched_->gcPendingFlag_.store(false, std::memory_order_release);
    sched_->quorumReached_ = false;
    lastGcCompletedMs_ =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
    // Explicit collect convergence loop (the ReleaseAll drain precedent):
    // while the round still reclaimed anything or a queue still holds work,
    // re-arm the barrier for the next round of the same kind - up to a hard
    // round cap, after which the surface records truncated. The round
    // bodies already run their drain steps first (newborn prune + deferred
    // frees + pending data releases), so a converged explicit collect has
    // every auxiliary queue empty by construction.
    if (sched_->gcExplicit_) {
      const uint64_t freedThisRound = gc.LastRoundFreedTotal();
      // The candidate buffer is the backlog of the automatic cycle rounds.
      // An explicit round leaves it untouched (the explicit cycle round takes
      // its seeds from the root-mark walk), so entries that were already
      // queued are not work this collect has to finish. Only entries the
      // round itself queued (a closure walk that ran out of its visited
      // budget defers its seeds there) keep the collect going.
      const bool candidatesQueued = gc.QueuedCandidateCount() > candidatesBefore;
      const bool progressed = freedThisRound > 0 || candidatesQueued || gc.HasPendingDataReleases() ||
                              gc.LastRoundVerdictAmbiguous() > 0 || gc.LastRoundGracedCount() > 0;
      sched_->gcExplicitRounds_ += 1;
      const bool truncated = progressed && sched_->gcExplicitRounds_ >= CoroScheduler::kMaxExplicitCollectRounds;
      if (truncated) {
        gc.NoteExplicitCollectRoundDone(sched_->gcRequestedKind_, sched_->gcExplicitRounds_, freedThisRound, true);
      }
      if (progressed && !truncated && !sched_->shutdown_) {
        gc.NoteExplicitCollectRoundDone(sched_->gcRequestedKind_, sched_->gcExplicitRounds_, freedThisRound, false);
        sched_->gcRequested_ = true;
        sched_->gcBacklogPaced_ = false;
        sched_->gcPendingFlag_.store(true, std::memory_order_release);
      } else {
        if (!truncated) {
          gc.NoteExplicitCollectConverged(sched_->gcRequestedKind_, sched_->gcExplicitRounds_);
        }
        sched_->gcExplicit_ = false;
        sched_->gcExplicitRounds_ = 0;
      }
    }
    // Continuation request: a sliced cycle round left queued candidates
    // behind. Re-arm the barrier for them, paced - the arrival gate holds
    // this request until the inter-round interval has elapsed, unless the
    // backlog crossed the pressure line (sustained production outrunning
    // the paced rate - drain rate outranks pacing, the same trade the
    // deferredPressure bypass makes). A burst that stops arriving strands
    // nothing permanently: the shutdown drain empties the buffer before the
    // wholesale release. A fresh event-driven request that raced this
    // epilogue is left alone (it wins as-is); drain-only rounds never
    // touch the candidate buffer.
    if (kind == GcRoundKind::kCycle && !sched_->shutdown_ && GcCollector::Mode() == GcMode::kCycle &&
        !sched_->gcRequested_ && GcCollector::instance().HasQueuedCandidates()) {
      sched_->gcRequested_ = true;
      sched_->gcBacklogPaced_ = true;
      sched_->gcPendingFlag_.store(true, std::memory_order_release);
    }
    // Release only the collector's own increment: every barrier waiter
    // still owes one decrement when it wakes (its re-arrive loop keeps
    // that balanced). Resetting the count here went NEGATIVE with the
    // waiters' owed decrements and permanently starved later quorums.
    --sched_->safepointCount_;
    lock.unlock();
    sched_->gcCv_.notify_all();
  };
  for (;;) {
    if (sched_->collecting_) {
      // A collection is in flight: this arrival belongs to the NEXT round.
      // Wait without counting (the collector's own increment still holds
      // the count at totalWorkers_ - counting here would fire a second
      // concurrent collection and corrupt the heap list).
      sched_->gcCv_.wait(lock, [this] { return !sched_->collecting_ || sched_->shutdown_; });
      if (!sched_->gcRequested_ || sched_->shutdown_) {
        return;
      }
      continue;  // new round: arrive normally
    }
    if (!sched_->gcRequested_) {
      return;
    }
    if (sched_->gcBacklogPaced_ && !isPool) {
      // Paced continuation: hold the backlog drain until the inter-round
      // interval has elapsed so a storm cannot turn into back-to-back
      // rounds (one long stop-the-world window). The pressure line is the
      // bypass: a queued backlog past it means sustained production is
      // outrunning the paced rate, and drain rate outranks pacing (the
      // same trade the deferredPressure bypass makes). Pool arrivals pass
      // through: the quorum predicate counts them, and an executor that
      // declines the gate never forms the quorum they park for.
      if (!GcCollector::instance().BacklogOverPressure() && nowMs - lastGcCompletedMs_ < kMinGcIntervalMs) {
        return;
      }
    }
    if (isPool) {
      ++sched_->poolArrived_;
    } else {
      ++sched_->safepointCount_;
    }
    const bool quorum =
      sched_->safepointCount_ + sched_->waitPointCount_.load(std::memory_order_relaxed) == sched_->totalWorkers_ &&
      sched_->poolArrived_ == sched_->poolMembers_;
    if (quorum && !isPool) {
      // Last executor in with every pool member parked: run the collection.
      // Mark+sweep see a quiesced heap (every executor is parked, every pool
      // member is parked; native-thread frees are deferred by the collector's
      // sweeping gate; native allocations keep marked=true). The scheduler
      // lock must be RELEASED here: GcMarkRoots itself takes it (registered
      // executors / runnable scan), and every other thread is parked at the
      // barrier, so the quiesced-heap window holds unlocked.
      runCollection();
      return;
    }
    if (quorum && isPool) {
      // This pool arrival completed the quorum but pool threads must not
      // collect: wake a parked executor (the first to wake claims the
      // collection via quorumReached_ under mu_). All executors are already
      // counted in (safepointCount_ == totalWorkers_), so one of them is
      // parked at the barrier wait below or about to enter it - the
      // predicate-form wait cannot miss the handoff.
      sched_->quorumReached_ = true;
      poolHandoffCount_.fetch_add(1, std::memory_order_relaxed);
      lock.unlock();
      sched_->gcCv_.notify_all();
      lock.lock();
    }
    // Barrier wait: sleep until THIS round completes (gcRequested_ cleared),
    // the quorum handoff fires (quorumReached_ - a pool member or a leaving
    // member completed the quorum), or shutdown_. The predicate must NOT
    // include !collecting_ - with a new request pending (gcRequested_=true)
    // while collecting_=false, that term makes the wait return immediately
    // and the arrival loop spin while holding the scheduler mutex, starving
    // every other thread (observed as a permanent barrier with
    // safepointCount_ stuck below the quorum).
    //
    // The handoff term is for EXECUTORS only. quorumReached_ is the wake-up
    // of the executor that must claim the collection; a pool member has
    // nothing to do on it, and the member whose arrival completed the quorum
    // raises the flag right before its own wait - waking on the flag, its
    // wait returned at once and it looped (decrement, re-arrive, raise the
    // flag again) with the scheduler lock held for all but the notify gap.
    // The executor then lost the mutex race against that loop and never
    // claimed, and every thread that next needed the lock (a member arriving
    // or joining, the sysmon's GC nudge) queued behind it: a permanent
    // barrier. Pool members therefore sleep until the round completes or the
    // scheduler shuts down.
    //
    // BOUNDED: wait_for, not wait. The quorum test is an exact `==` on a
    // count that legitimately fluctuates - a waiter's spurious wake runs the
    // owed decrement (below) and transiently dips the count, so the last
    // arriver's `++` can race a `--` and the `==` misses the quorum forever
    // with every thread parked (the field face: safepointCount_=9/10, all
    // waiters asleep, nobody re-increments). A timed-out waiter falls through
    // to the decrement/re-arrive flow, which re-counts and re-tests the
    // quorum - a lost quorum self-heals within one timeout.
    if (isPool) {
      sched_->gcCv_.wait_for(lock, std::chrono::milliseconds(250),
                             [this] { return !sched_->gcRequested_ || sched_->shutdown_; });
    } else {
      sched_->gcCv_.wait_for(lock, std::chrono::milliseconds(250),
                             [this] { return !sched_->gcRequested_ || sched_->quorumReached_ || sched_->shutdown_; });
    }
    if (isPool) {
      --sched_->poolArrived_;
    } else {
      --sched_->safepointCount_;
    }
    if (!sched_->gcRequested_ || sched_->shutdown_) {
      return;
    }
    if (!isPool && sched_->quorumReached_ && !sched_->collecting_) {
      // Claim the handoff: re-count our arrival (decremented above) and run
      // the collection. Exactly one executor wins - quorumReached_ is tested
      // and cleared under mu_; losers fall through to the loop top and park
      // on the collecting_ gate.
      ++sched_->safepointCount_;
      sched_->quorumReached_ = false;
      runCollection();
      return;
    }
    // A NEW GC request may have arrived while this waiter slept through the
    // previous round's completion: without re-arriving, this thread's stale
    // increment from the old round would pollute the new round's count (the
    // barrier would fire early - with a thread still mid-slice mutating the
    // heap during mark - or never reach its quorum at all). Loop back and
    // enter the new round's barrier cleanly.
    continue;
  }
}

// Pool-exec quorum membership: join at the outermost CallFunctionAndReturn
// on a pool thread, before the call's first heap-touching op. A round
// pending at join time now also waits for this thread's first arrival at
// the dispatch-loop check (instruction 0): the quorum target grew before
// any instruction ran, so the join cannot let an in-flight request collect
// while this thread starts mutating the heap.
void VM::PoolQuorumJoin() {
  if (sched_ == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(sched_->mu_);
  ++sched_->poolMembers_;
}

// Leave on every exit path of the outermost pool-thread call. The leaving
// thread may COMPLETE the quorum (Go's entersyscall P-handback shape: the
// departing thread's contribution is consumed without it executing another
// instruction). It never collects here - pool threads must not walk the
// coordinator-only structures GcMarkRoots touches - it just wakes a parked
// executor via quorumReached_. Collecting rounds are not disturbed: their
// quorum was already consumed, and a leaving member's frames are stable
// (stale-frame tracing keeps them safe through the round).
void VM::PoolQuorumLeave() {
  if (sched_ == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(sched_->mu_);
  --sched_->poolMembers_;
  if (!sched_->collecting_ && sched_->gcRequested_ && !sched_->quorumReached_ &&
      sched_->safepointCount_ == sched_->totalWorkers_ && sched_->poolArrived_ == sched_->poolMembers_) {
    sched_->quorumReached_ = true;
    poolHandoffCount_.fetch_add(1, std::memory_order_relaxed);
    sched_->gcCv_.notify_all();
  }
}

void VM::HandleGcThreshold(bool drainOnly) {
  if (sched_ == nullptr) {
    // No scheduler: either the pre-Run() construction phase (constant
    // interning, entry frames - a tiny allocation volume whose objects stay
    // marked-true until the first barrier round roots the reachable ones and
    // reaps the rest), or post-shutdown (MnShutdownWorkers already freed the
    // scheduler mid-teardown; a pool call racing the host's stop window must
    // not collect inline against other in-flight threads). Either way:
    // skip - the safepoint barrier is the only collection path. An inline
    // collect here has no quorum protection and historically deadlocked on
    // the unallocated scheduler in the parallel modes.
    return;
  }
  // Unified barrier path (single worker and parallel alike): the allocating
  // thread only REQUESTS the round; the collection itself runs at the
  // safepoint barrier on an executor (single worker: main arrives at its
  // drive/wait loop tops; parallel: the last executor or the quorum
  // handoff). This is what makes a pool-exec allocation safe in every mode -
  // an inline collect on a pool thread would mark the heap while main is
  // mid-slice. Rate-limit: a low (or 1) GC threshold would otherwise demand
  // a full stop-the-world barrier per allocation; coalescing to one request
  // per interval keeps stress workloads viable while the heap grows
  // proportionally to the allocation rate between GCs.
  auto nowMs =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  // The automatic round kind: a drain-only threshold request keeps its
  // allocator-hygiene body in every mode; otherwise the process mode decides
  // (rc downgrades to drain, cycle runs trial deletion, full runs the
  // forensic sweep). Explicit requests (RequestExplicitCollect) carry their
  // own kind instead - they never flow through here.
  GcRoundKind autoKind = GcRoundKind::kDrain;
  if (!drainOnly) {
    switch (GcCollectorMode()) {
      case GcMode::kCycle:
        autoKind = GcRoundKind::kCycle;
        break;
      case GcMode::kFull:
        autoKind = GcRoundKind::kFull;
        break;
      case GcMode::kRc:
        autoKind = GcRoundKind::kDrain;
        break;
    }
  }
  // Retired-buffer pressure bypass: SlabAlloc buffers freed by mutators sit
  // in the deferred list until a collection quorum drains it, so that list
  // is bounded by the collect RATE, not the object threshold. An
  // allocation-heavy window coalesced by the request interval would ratchet
  // RSS linearly with the allocation rate (string-payload and container
  // churn); while retirement volume is high, request the barrier
  // immediately instead of waiting out the interval. The round-deferred
  // data-child pin releases are the same pressure class: each pending
  // entry pins a live container past its parent's death, so a queue past
  // the drain-request cap also bypasses the interval.
  const bool deferredPressure =
    GcCollector::instance().slab().DeferredBytes() > GcCollector::kDeferredBytesPressureCap ||
    GcCollector::instance().PendingDataReleasePressure();
  {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    if (sched_->gcRequested_) {
      if (autoKind != GcRoundKind::kDrain && sched_->gcRequestedKind_ == GcRoundKind::kDrain && !sched_->gcExplicit_) {
        // A collector-kind request outranks the pending drain-only one: a
        // collector round runs every drain step anyway (it drains the
        // deferred lists and prunes newborns before its island work), so
        // upgrading costs nothing and closes the pending-window half of the
        // drain-only starvation (the cycle rounds never running under
        // newborn-volume churn). An explicit request's kind is its own -
        // automatic traffic must not flip it.
        sched_->gcRequestedKind_ = autoKind;
      }
      return;
    }
    if (!deferredPressure && nowMs - lastGcCompletedMs_ < kMinGcIntervalMs) {
      if (autoKind != GcRoundKind::kDrain) {
        // Interval-dropped COLLECTOR request: latch it instead of forgetting
        // it. The newborn threshold (drain-only) fires on every push once
        // past its volume, so drain-only requests win nearly every interval
        // window - a collector request dropped here without a latch would be
        // re-dropped at the next window too, and collector rounds would
        // starve permanently (rc>0 islands never reclaimed: the
        // unbounded-live growth leak under churn). The latch makes the next
        // interval winner run a collector round.
        sched_->gcFullLatched_ = true;
      }
      return;
    }
    sched_->gcRequested_ = true;
    // A fresh event-driven request is not a backlog drain: the arrival gate
    // must not hold it behind the pacing interval.
    sched_->gcBacklogPaced_ = false;
    // A latched collector request upgrades a drain-only kind to the mode's
    // collector round; the latch is consumed here (a request fired under
    // pressure carries the same upgrade as a fresh collector request). In rc
    // mode the collector body is not coming back - the upgrade is a no-op
    // there (the old full-kind request still ran the drain body).
    GcRoundKind kind = autoKind;
    if (kind == GcRoundKind::kDrain && sched_->gcFullLatched_) {
      if (GcCollectorMode() == GcMode::kCycle) {
        kind = GcRoundKind::kCycle;
      } else if (GcCollectorMode() == GcMode::kFull) {
        kind = GcRoundKind::kFull;
      }
    }
    sched_->gcRequestedKind_ = kind;
    sched_->gcFullLatched_ = false;
    sched_->gcPendingFlag_.store(true, std::memory_order_release);
  }
  sched_->cv_.notify_all();
  sched_->gcCv_.notify_all();
  // Bounce the coordinator out of a quiet event-loop pump: a main thread
  // parked inside RunEventLoop with no pending events reaches its next
  // safepoint check only when the pump returns. The stop-fd write is
  // thread-safe (the same mechanism posted completions use) and bounds the
  // quorum delay that a pool allocation requesting the barrier - or a
  // request racing a quiet pump - would otherwise suffer.
  if (eventLoop_ != nullptr) {
    lang::StopEventLoop(eventLoop_);
  }
}

// Triggers the pending diagnostic round (the op/target/arg were registered
// on the collector by the caller via RequestDiag - this only sets the barrier
// request and arms the cadence hook).
void VM::RequestDiagRound() {
  if (sched_ == nullptr || sched_->shutdown_) {
    return;  // no barrier exists - the caller reports the refusal
  }
  {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    // A pending non-diag request (a threshold-driven drain, an explicit
    // collect) is displaced: the diag round runs its drain steps first
    // (CycleRoundHead) so a displaced drain-only request loses nothing, and
    // a displaced collect re-requests through its own threshold/latch
    // machinery on the next window. A staged diag displaced the same way is
    // re-armed by the cadence hook's DiagStaged branch.
    sched_->gcRequested_ = true;
    sched_->gcBacklogPaced_ = false;
    sched_->gcRequestedKind_ = GcRoundKind::kDiag;
    sched_->gcPendingFlag_.store(true, std::memory_order_release);
  }
  // Arm the cadence hook (statement-level diagnostics, same shape as
  // RequestExplicitCollect) and notify.
  GcCollector::ArmExplicitCollectArrive();
  sched_->cv_.notify_all();
  sched_->gcCv_.notify_all();
  if (eventLoop_ != nullptr) {
    lang::StopEventLoop(eventLoop_);
  }
}

void VM::MnArriveExplicitCollect() {
  if (sched_ == nullptr) {
    GcCollector::ClearExplicitCollectArrive();
    return;
  }
  if (GcCollector::DisableDepth() > 0 || E().nestedNativeDepth_ > 0) {
    // Deferral window: a GcGuard holder or a nested native callback must not
    // park mid-frame. The flag stays armed - a later cadence window retries.
    return;
  }
  if (!sched_->gcPendingFlag_.load(std::memory_order_acquire)) {
    if (GcCollector::instance().DiagStaged()) {
      // Our staged diagnostic request was displaced by a non-diag round (a
      // threshold-driven automatic request won the race): re-arm the barrier
      // for it - the next cadence window arrives and runs it.
      std::lock_guard<std::mutex> lock(sched_->mu_);
      if (!sched_->gcRequested_) {
        sched_->gcRequested_ = true;
        sched_->gcRequestedKind_ = GcRoundKind::kDiag;
        sched_->gcPendingFlag_.store(true, std::memory_order_release);
      }
      return;
    }
    // No request outstanding: the convergence finished here or via another
    // thread's rounds. Disarm.
    GcCollector::ClearExplicitCollectArrive();
    return;
  }
  // Arrive at the barrier. One arrival runs one round, or waits out a round
  // another executor runs, and the convergence loop re-arms the request
  // while the explicit collect still has work. Stay in the barrier until
  // the collect reaches its terminal state, so the statement that requested
  // it returns with the reclamation done: an observation right after the
  // collect statement would otherwise read the heap between two rounds. A
  // request of another kind (an automatic round) is left to the cadence
  // windows: it may be paced, and waiting for it here would spin.
  for (;;) {
    MnEnterSafepointIfRequested();
    if (!GcCollector::ExplicitCollectArrivePending()) {
      return;
    }
    bool explicitCollectContinues = false;
    {
      std::lock_guard<std::mutex> lock(sched_->mu_);
      explicitCollectContinues = sched_->gcExplicit_ && sched_->gcRequested_;
    }
    if (!explicitCollectContinues) {
      if (!sched_->gcPendingFlag_.load(std::memory_order_acquire)) {
        GcCollector::ClearExplicitCollectArrive();
      }
      return;
    }
    if (GcCollector::DisableDepth() > 0 || E().nestedNativeDepth_ > 0 || !E().lockLedger_.empty()) {
      // A guard, a nested native frame or a container lock now forbids
      // parking. The flag stays armed - a later cadence window retries.
      return;
    }
  }
}

void VM::RequestExplicitCollect(GcRoundKind kind) {
  auto &gc = GcCollector::instance();
  // Deferred method-finalize drain runs FIRST, on the requesting thread,
  // before any barrier state is touched: this is a plain instruction-boundary
  // context (no quorum held), so the finalizer's nested execution is safe in
  // every mode, and a collect() call deterministically observes the
  // finalizers of everything dropped before it.
  gc.DrainPendingFinalizes();
  if (sched_ == nullptr || sched_->shutdown_) {
    // No barrier exists (pre-Run construction) or the workers already
    // stopped (teardown): nothing can be requested - refuse.
    gc.NoteExplicitCollectRefused(kind);
    return;
  }
  {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    if (sched_->gcRequested_) {
      // A round is already pending: coalesce. Collector kinds outrank the
      // drain-only one (the collector round runs every drain step anyway);
      // an explicit kFull outranks a pending kCycle. A pending explicit
      // request keeps its kind - the second caller's collect converges on
      // the same round stream (the in-flight wait is the barrier itself,
      // once the loop-top safepoint hook forces arrival).
      if (sched_->gcRequestedKind_ == GcRoundKind::kDrain && kind != GcRoundKind::kDrain) {
        sched_->gcRequestedKind_ = kind;
      } else if (sched_->gcRequestedKind_ == GcRoundKind::kCycle && kind == GcRoundKind::kFull) {
        sched_->gcRequestedKind_ = kind;
      }
    } else {
      sched_->gcRequested_ = true;
      sched_->gcBacklogPaced_ = false;
      sched_->gcRequestedKind_ = kind;
    }
    sched_->gcExplicit_ = true;
    sched_->gcExplicitRounds_ = 0;
    // An explicit request is never paced. A merged request may still carry
    // the pacing flag of the cycle-backlog continuation it coalesced with,
    // and the statement-level arrival would then decline (and retry) until
    // the inter-round interval elapsed.
    sched_->gcBacklogPaced_ = false;
    // Arm THIS thread's cadence hook: the next dispatch-window check forces a
    // barrier arrival (statement-level gc.collect) instead of waiting for the
    // slice boundary. The flag clears when no explicit work is outstanding.
    GcCollector::ArmExplicitCollectArrive();
    // The request is born under this call's GcGuard, which forbids parking.
    // The dispatch loop reaches the first unguarded window at the next
    // instruction boundary, where the collect statement's result is on the
    // operand stack.
    E().explicitCollectArriveCheck_ = true;
    // Register the request in the lastCollect surface; a request born inside
    // a GcGuard window is deferred by construction (the guard holder never
    // reaches a safepoint until the guard ends - the barrier cannot form
    // around its unprotected C++ frame stack).
    gc.NoteExplicitCollectRegistered(kind, GcCollector::DisableDepth() > 0);
    sched_->gcPendingFlag_.store(true, std::memory_order_release);
  }
  sched_->cv_.notify_all();
  sched_->gcCv_.notify_all();
  if (eventLoop_ != nullptr) {
    lang::StopEventLoop(eventLoop_);
  }
}

const std::vector<VMExec *> &VM::RegisteredExecs() {
  // Returns a snapshot under the scheduler lock; callers must treat it as
  // read-only (valid until the next scheduler lock acquisition). Retired
  // execs (worker left the loop, deletion deferred to the shutdown post-join)
  // stay in the snapshot: a barrier collection mid-mark when a worker exits
  // must still see the exec's stale-but-traceable frames.
  execSnapshot_.clear();
  if (sched_ != nullptr) {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    execSnapshot_ = sched_->execs_;
    execSnapshot_.insert(execSnapshot_.end(), sched_->retiredExecs_.begin(), sched_->retiredExecs_.end());
  }
  return execSnapshot_;
}

// Worker-side bounded wait: park the calling coroutine until hf reaches
// CORO_DONE (registered as a result waiter), or the deadline passes. The
// park uses the standard CoroBlock protocol (rewind + re-dispatch of the
// observing instruction) and a CoroParkedSignal unwind out of the slice.
// Release the observer pin this coroutine holds on hf. Called after the
// observer has read the result/fault (the target may legitimately be freed
// by its own GcUnref at that point - the pin was the last reference).
void VM::ReleaseResultPin(HeapFrame *self, HeapFrame *hf) {
  if (self == nullptr || hf == nullptr || self->resultPinFor != hf) {
    return;
  }
  self->resultPinFor = nullptr;
  GcUnref(reinterpret_cast<GcHeader *>(hf));
}

// Cancel/DONE bookkeeping for a frame that dies while parked as a result
// observer: its target's waiter entry is stale (the wake would be rejected
// against a DONE frame) and the resultPinFor reference would keep the
// target's refcount elevated forever.
void VM::DetachResultWait(HeapFrame *hf) {
  HeapFrame *target = hf->resultPinFor;
  if (target == nullptr) {
    return;
  }
  if (sched_ != nullptr) {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    target->resultWaiters.erase(std::remove(target->resultWaiters.begin(), target->resultWaiters.end(), hf),
                                target->resultWaiters.end());
  }
  ReleaseResultPin(hf, target);
}

// Timeout path: leave the wait queue and drop the pin before throwing, so a
// timed-out observer never pins (or is woken as) a stale waiter.
void VM::AbandonResultWait(HeapFrame *self, HeapFrame *hf) {
  if (self == nullptr || hf == nullptr || sched_ == nullptr) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(sched_->mu_);
    auto &w = hf->resultWaiters;
    for (size_t i = 0; i < w.size(); ++i) {
      if (w[i] == self) {
        w.erase(w.begin() + static_cast<ssize_t>(i));
        break;
      }
    }
  }
  if (self->resultPinFor == hf) {
    self->resultPinFor = nullptr;
    GcUnref(reinterpret_cast<GcHeader *>(hf));
  }
}

void VM::MnWaitForResult(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline) {
  HeapFrame *self = E().currentCoro_;
  // Parkable in both runtimes: FinishCoro drains resultWaiters and wakes the
  // observer under both (the scheduler exists in every mode; single-worker
  // registration rides the same mutex, uncontended). The single-worker pump
  // needs this park as the deep-nesting escape hatch - see RunCoroUntilDone's
  // depth-cap caller.
  if (self == nullptr || self == hf) {
    return;
  }
  if (deadline != nullptr && std::chrono::steady_clock::now() >= *deadline) {
    AbandonResultWait(self, hf);
    throw TimeoutError("wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  if (hf->state != CORO_DONE) {
    {
      std::lock_guard<std::mutex> lock(sched_->mu_);
      // Re-check under the lock: the target may have finished between the
      // caller's state read and here. Registering AND pinning happen under
      // the same lock as FinishCoro's waiter drain, so the target cannot
      // complete-and-free between registration and park.
      if (hf->state != CORO_DONE) {
        // Wait-cycle detection: resultPinFor links each parked observer to
        // its target. Meeting ourselves while walking the target's chain
        // means a mutual/loop wait - every member would park forever with
        // no runner left (silent hang). Surface it as a catchable error.
        // The hop bound also guards against walking a pre-existing cycle
        // this park is not part of.
        {
          HeapFrame *x = hf->resultPinFor;
          int hops = 0;
          while (x != nullptr && hops < 128) {
            if (x == self) {
              RuntimeError cycleError("coroutine wait cycle detected: coroutines are waiting on each other",
                                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                                      GetCurrentColLen());
              // Chain-exempt: the detection error rides the observation
              // chains of every cycle member; the unobserved-fault
              // accounting must not fire for any of its echoes.
              cycleError.setCoroFaultRedelivery(true);
              throw cycleError;
            }
            x = x->resultPinFor;
            ++hops;
          }
          if (hops >= 128) {
            RuntimeError deepError("coroutine wait chain too deep (possible wait cycle)", GetCurrentFileName(),
                                   GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            deepError.setCoroFaultRedelivery(true);
            throw deepError;
          }
        }
        hf->resultWaiters.push_back(self);
        if (self->resultPinFor != hf) {
          self->resultPinFor = hf;
          GcRef(reinterpret_cast<GcHeader *>(hf));
        }
      }
    }
    if (hf->state != CORO_DONE) {
      // Park WITHOUT touching coroNativeContext: the waiter may be parked
      // inside an enclosing native call (http.serve) whose resume context
      // must survive the wait. The pc rewind makes the resume re-dispatch
      // the observing instruction.
      MnParkForResult(self);
    } else {
      // Completed in the registration window: drop this call's registration
      // (FinishCoro skipped us as RUNNING) and let the caller observe.
      AbandonResultWait(self, hf);
    }
  }
}

// Pool-exec drive: the coordinator (single worker) or the scheduler workers
// (parallel) advance the target; this thread parks on the scheduler cv_ and
// arrives at GC safepoints while it waits. Deliberately free of every
// coordinator-only structure - no readyQueue_ scan, no pending-wake drain, no
// event-loop pump. The 1ms cv_ poll bounds wakeup latency for DONE detection
// (FinishCoro's notifies target the coordinator/workers, not this thread).
// Merge pool-exec-submitted coroutines into the coordinator's readyQueue_.
// Runs on the coordinator thread only (drive-loop top, every slice boundary);
// the mailbox itself is mutex-guarded because submitters are non-executor
// threads (the lock is taken even when empty: the emptiness check must not
// race a concurrent submit). Each entry already carries its readyQueue_
// ownership GcRef.
void VM::DrainExternalSubmits() {
  std::vector<HeapFrame *> incoming;
  {
    std::lock_guard<std::mutex> lock(externalSubmitMutex_);
    if (externalSubmitCoros_.empty()) {
      return;
    }
    incoming.swap(externalSubmitCoros_);
  }
  for (auto *h : incoming) {
    readyQueue_.push_back(h);
  }
}

Slot VM::PoolThreadWaitDone(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline) {
  for (;;) {
    MnEnterSafepointIfRequested();
    if (hf->state == CORO_DONE) {
      // Acquire-side fence: order the runner's result writes before the read.
      while (!MnIsDone(hf)) {
        std::this_thread::yield();
      }
      if (hf->faulted) {
        ThrowCoroFault(hf);
      }
      return hf->result;
    }
    if (deadline != nullptr && std::chrono::steady_clock::now() >= *deadline) {
      throw TimeoutError("wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    std::unique_lock<std::mutex> lock(sched_->mu_);
    sched_->cv_.wait_for(lock, std::chrono::milliseconds(1),
                         [this, hf] { return hf->state == CORO_DONE || sched_->shutdown_; });
    if (sched_->shutdown_ && hf->state != CORO_DONE) {
      throw RuntimeError("VM is shutting down before the coroutine completed", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
  }
}

}  // namespace vm
}  // namespace lang
