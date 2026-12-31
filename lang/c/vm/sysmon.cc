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

#include "sysmon.h"
#include "vm.h"
#include "crash_dump.h"
#include "event_loop.h"
#include "compiler/compiler.h"
#include "crash_dump.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <mutex>
#include <sstream>
#include <vector>

#ifndef _WIN32
#include <execinfo.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/ucontext.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/thread_act.h>
#endif
#else
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif

namespace lang {
namespace vm {

// Watchdog/diagnostic dump files land outside the working tree: the shared
// crash-dump dir contract (AL_CRASH_DUMP_DIR verbatim, else the temp base's
// alang_crash dir) with a PID-suffixed name, so a dump never pollutes the
// caller's CWD and two concurrent processes cannot clobber each other's
// forensics. Returns "" only if the file cannot be opened.
static std::string WatchdogDumpWriteToPath(const std::string &dump, const std::string &configuredPath) {
  if (configuredPath.empty()) {
    return "";
  }
  FILE *f = std::fopen(configuredPath.c_str(), "w");
  if (f == nullptr) {
    return "";
  }
  std::fputs(dump.c_str(), f);
  std::fflush(f);
  std::fclose(f);
  return configuredPath;
}

static std::string WatchdogDumpWrite(const std::string &dump) {
  char dir[448];
  ResolveDumpDir(dir, sizeof(dir));
#ifndef _WIN32
  mkdir(dir, 0755);  // EEXIST is the steady state; fopen below decides failure
#else
  CreateDirectoryA(dir, nullptr);  // ERROR_ALREADY_EXISTS is the steady state
#endif
  std::string path = std::string(dir) + "/al_watchdog_dump_" +
#ifndef _WIN32
                     std::to_string(static_cast<long long>(getpid())) +
#else
                     std::to_string(GetCurrentProcessId()) +
#endif
                     ".log";
  FILE *f = std::fopen(path.c_str(), "w");
  if (f == nullptr) {
    return "";
  }
  std::fputs(dump.c_str(), f);
  std::fflush(f);
  std::fclose(f);
  return path;
}

// --- POSIX SIGUSR1 handler for native stack capture ---
#ifndef _WIN32
struct CapturedStack {
  static constexpr int kMaxFrames = 64;
  void *frames[kMaxFrames];
  int count{0};
  std::atomic<bool> ready{false};
};

static CapturedStack g_capturedStack;
static std::mutex g_stackMutex;
static std::atomic<bool> g_dumpRequested{false};

// Walk the frame-pointer chain of the interrupted context. Everything here
// is a register read or a plain memory load - no allocation, no locks -
// because glibc's backtrace() is not async-signal-safe (it allocates on the
// first call per process and takes dl/unwind-table locks; re-entering them
// from a signal on a thread inside malloc deadlocks the allocator and
// turns the watchdog dump into the crash). The plausibility checks bound the
// walk: 16-byte alignment, strictly increasing frame addresses above the
// interrupted SP, and a bounded distance from it. A frame compiled without a
// frame pointer breaks the chain early - the dump degrades to the frames up
// to the break (the interrupted PC is always frame 0). The sysmon thread
// formats the raw pointers with backtrace_symbols OUTSIDE the handler.
static void SysmonStackCaptureHandler(int sig, siginfo_t *, void *uctxVoid) {
  (void)sig;
  if (g_dumpRequested.load(std::memory_order_acquire)) {
    // Dump request (kill -USR2): the sysmon thread reacts, the interrupted
    // thread does nothing signal-unsafe here.
    return;
  }
  void *frames[CapturedStack::kMaxFrames];
  int count = 0;
  uintptr_t pc = 0;
  uintptr_t fp = 0;
  uintptr_t sp = 0;
  ucontext_t *uc = static_cast<ucontext_t *>(uctxVoid);
  if (uc != nullptr) {
#if defined(__APPLE__) && defined(__aarch64__)
    pc = uc->uc_mcontext->__ss.__pc;
    fp = uc->uc_mcontext->__ss.__fp;
    sp = uc->uc_mcontext->__ss.__sp;
#elif defined(__APPLE__) && defined(__x86_64__)
    pc = uc->uc_mcontext->__ss.__rip;
    fp = uc->uc_mcontext->__ss.__rbp;
    sp = uc->uc_mcontext->__ss.__rsp;
#elif defined(__linux__) && defined(__aarch64__)
    pc = uc->uc_mcontext.pc;
    fp = uc->uc_mcontext.regs[29];
    sp = uc->uc_mcontext.sp;
#elif defined(__linux__) && defined(__x86_64__)
    pc = uc->uc_mcontext.gregs[REG_RIP];
    fp = uc->uc_mcontext.gregs[REG_RBP];
    sp = uc->uc_mcontext.gregs[REG_RSP];
#endif
  }
  if (pc != 0) {
    frames[count++] = reinterpret_cast<void *>(pc);
  }
  // The frame-pointer chain: [fp] = caller's fp, [fp + 8] = return address
  // into the caller (both x86_64 and arm64 layouts). A broken chain stops
  // the walk without any write.
  uintptr_t prevFp = 0;
  while (count < CapturedStack::kMaxFrames && fp != 0 && fp % 16 == 0 && fp > sp && fp - sp < (8u << 20) &&
         fp > prevFp) {
    uintptr_t *frameWords = reinterpret_cast<uintptr_t *>(fp);
    uintptr_t nextFp = frameWords[0];
    uintptr_t retAddr = frameWords[1];
    if (retAddr < 0x1000) {
      break;  // not a plausible code address
    }
    frames[count++] = reinterpret_cast<void *>(retAddr);
    prevFp = fp;
    fp = nextFp;
  }
  g_capturedStack.count = count;
  for (int i = 0; i < count; ++i) {
    g_capturedStack.frames[i] = frames[i];
  }
  g_capturedStack.ready.store(true, std::memory_order_release);
}

// External on-demand dump trigger: kill -USR2 <pid> raises the flag and the
// sysmon loop builds the state dump on its next poll (never in signal
// context). SIGUSR1 is reserved for the internal per-thread stack capture -
// that handler cannot distinguish an external kill from an internal capture
// request, so the dump request rides on its own signal.
static void SysmonDumpRequestHandler(int sig) {
  (void)sig;
  g_dumpRequested.store(true, std::memory_order_release);
}

// Async preemption (SIGURG): the handler runs on the TARGET thread and only
// sets that thread's own TLS word - async-signal-safe by construction. The
// interpreter's slice-cadence check consumes the flag and ends the running
// coroutine's slice at the next check (<= 64 instructions later). SIGURG's
// default action is ignore, so a signal arriving before the handler is
// installed (or after teardown) is harmless. Windows has no POSIX signals;
// the knob is POSIX-only like the stack capture above.
static void AsyncPreemptSignalHandler(int sig) {
  (void)sig;
  lang::vm::VM::FlagThreadAsyncPreempt();
}
#endif

// Defined on every platform: vm.cc calls it unconditionally at VM init. The
// SIGURG installation itself is POSIX-only (see the comment above); on
// Windows this is a no-op.
void SysMon::InstallAsyncPreemptSignalHandler() {
#ifndef _WIN32
  struct sigaction saPreempt;
  std::memset(&saPreempt, 0, sizeof(saPreempt));
  saPreempt.sa_handler = AsyncPreemptSignalHandler;
  sigemptyset(&saPreempt.sa_mask);
  saPreempt.sa_flags = SA_RESTART;
  sigaction(SIGURG, &saPreempt, nullptr);
#endif
}

// Ask one thread for its native stack via SIGUSR1 and render it. Not
// signal-safe itself - this runs on the sysmon thread while the target
// handles the signal.
#ifndef _WIN32
static bool CaptureThreadStack(pthread_t tid, std::string &out) {
  g_capturedStack.ready.store(false, std::memory_order_release);
  pthread_kill(tid, SIGUSR1);
  for (int i = 0; i < 2000; ++i) {
    if (g_capturedStack.ready.load(std::memory_order_acquire)) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (!g_capturedStack.ready.load(std::memory_order_acquire)) {
    return false;
  }
  char **symbols = backtrace_symbols(g_capturedStack.frames, g_capturedStack.count);
  if (symbols != nullptr) {
    for (int i = 0; i < g_capturedStack.count; ++i) {
      out += "  ";
      out += symbols[i];
      out += "\n";
    }
    std::free(symbols);
  } else {
    for (int i = 0; i < g_capturedStack.count; ++i) {
      char buf[64];
      std::snprintf(buf, sizeof(buf), "  0x%llx\n",
                    static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_capturedStack.frames[i])));
      out += buf;
    }
  }
  return true;
}
#endif

// Fallback capture for threads the SIGUSR1 handshake cannot reach (blocked
// in an uninterruptible syscall or running with the capture signal masked -
// the GC-barrier straggler shape where the signal handler never fires).
// Suspends the target thread, reads PC/SP/FP via thread_get_state and walks
// the frame-pointer chain with vm_read_overwrite. While the thread is
// suspended NO allocator calls happen: raw addresses collect into a fixed
// buffer, and the string append runs after thread_resume (a suspended thread
// may hold the malloc lock; deadlock otherwise). The dump keeps raw runtime
// pcs - symbolize offline with the image slide, same as the abort frames.
#if defined(__APPLE__)
static bool SuspendCaptureStack(pthread_t tid, std::string &out) {
  mach_port_t port = pthread_mach_thread_np(tid);
  if (port == MACH_PORT_NULL) {
    return false;
  }
  if (thread_suspend(port) != KERN_SUCCESS) {
    return false;
  }
  char buf[2048];
  size_t used = 0;
  bool ok = false;
#if defined(__aarch64__)
  arm_thread_state64_t st;
  mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
  const bool gotState =
    thread_get_state(port, ARM_THREAD_STATE64, reinterpret_cast<thread_state_t>(&st), &cnt) == KERN_SUCCESS;
  const uintptr_t pcCap = gotState ? static_cast<uintptr_t>(st.__pc) : 0;
  const uintptr_t spCap = gotState ? static_cast<uintptr_t>(st.__sp) : 0;
  const uintptr_t fpCap = gotState ? static_cast<uintptr_t>(st.__fp) : 0;
#else
  x86_thread_state64_t st;
  mach_msg_type_number_t cnt = x86_THREAD_STATE64_COUNT;
  const bool gotState =
    thread_get_state(port, x86_THREAD_STATE64, reinterpret_cast<thread_state_t>(&st), &cnt) == KERN_SUCCESS;
  const uintptr_t pcCap = gotState ? static_cast<uintptr_t>(st.__rip) : 0;
  const uintptr_t spCap = gotState ? static_cast<uintptr_t>(st.__rsp) : 0;
  const uintptr_t fpCap = gotState ? static_cast<uintptr_t>(st.__rbp) : 0;
#endif
  if (gotState) {
    ok = true;
    const uintptr_t pc = pcCap;
    const uintptr_t sp = spCap;
    const uintptr_t fp = fpCap;
    used += static_cast<size_t>(std::snprintf(
      buf + used, sizeof(buf) - used, "  (suspend-capture) pc=0x%llx sp=0x%llx fp=0x%llx\n",
      static_cast<unsigned long long>(pc), static_cast<unsigned long long>(sp), static_cast<unsigned long long>(fp)));
    // In-dump attribution for the suspend-captured pcs: dladdr runs on the
    // sysmon thread (the target is suspended, but dladdr only resolves the
    // MAIN image's symbol table - no target-thread state involved). The
    // dump then carries "sym " lines even when the SIGUSR1 handshake
    // cannot reach the straggler (the single-worker symbolization face).
    char sym[256];
    lang::vm::CrashDumpSymbolizePc(pc, sym, sizeof(sym));
    used += static_cast<size_t>(std::snprintf(buf + used, sizeof(buf) - used, "  sym %s\n", sym));
    uintptr_t frame = fp;
    for (int i = 0; i < 32 && frame != 0 && used < sizeof(buf) - 320; ++i) {
      uintptr_t pair[2];
      vm_size_t got = 0;
      if (vm_read_overwrite(mach_task_self(), static_cast<vm_address_t>(frame), sizeof(pair),
                            reinterpret_cast<vm_address_t>(pair), &got) != KERN_SUCCESS ||
          got != sizeof(pair)) {
        used += static_cast<size_t>(std::snprintf(buf + used, sizeof(buf) - used, "  fp[%d] <unreadable>\n", i));
        break;
      }
      const uintptr_t nextFp = pair[0];
      const uintptr_t ret = pair[1];
      if (ret == 0) {
        break;
      }
      used += static_cast<size_t>(
        std::snprintf(buf + used, sizeof(buf) - used, "  fp[%d] pc=0x%llx\n", i, static_cast<unsigned long long>(ret)));
      lang::vm::CrashDumpSymbolizePc(ret, sym, sizeof(sym));
      used += static_cast<size_t>(std::snprintf(buf + used, sizeof(buf) - used, "  sym %s\n", sym));
      if (nextFp <= frame || nextFp - frame > 0x100000u) {
        break;
      }
      frame = nextFp;
    }
  }
  thread_resume(port);
  out.append(buf, used);
  return ok;
}
#endif

// Per-executor forensics for the barrier accounting: nativeWaitDepth_ (a
// stuck positive depth both suppresses safepoint arrival and skips sysmon
// preemption), the running coroutine identity, and the worker-busy census.
// Snapshot under sched mu_ BEFORE phaseMutex_ (the loop's own registration
// order - no lock inversion).
void SysMon::AppendExecDiagnostics(VM *vm, std::string &out) {
  if (vm == nullptr || vm->sched_ == nullptr) {
    return;
  }
  std::string execLines;
  {
    std::lock_guard<std::mutex> lock(vm->sched_->mu_);
    for (auto *exec : vm->sched_->execs_) {
      if (exec == nullptr) {
        continue;
      }
      HeapFrame *coro = exec->currentCoro_;
      execLines += "  exec[" + std::to_string(exec->schedWorkerId_) +
                   "]: nativeWaitDepth=" + std::to_string(exec->nativeWaitDepth_.load(std::memory_order_relaxed));
      if (coro != nullptr) {
        execLines += " curCoro=" + std::to_string((unsigned long long)coro->logCoroId) +
                     " state=" + std::to_string((int)coro->state);
      }
      execLines += "\n";
    }
  }
  if (!execLines.empty()) {
    out += "  --- executor state ---\n";
    out += execLines;
  }
  out += "  mnWorkersBusy=" + std::to_string(vm->mnWorkersBusy_.load(std::memory_order_relaxed)) + "\n";
}

// SIGUSR1 capture with the suspend-based fallback for uninterruptible
// stragglers (see SuspendCaptureStack). POSIX-only: the callers sit inside
// #ifndef _WIN32 blocks and the Windows dump path walks StackWalk64 instead.
#ifndef _WIN32
static bool CaptureWorkerStack(pthread_t tid, std::string &out) {
  if (CaptureThreadStack(tid, out)) {
    return true;
  }
#if defined(__APPLE__)
  return SuspendCaptureStack(tid, out);
#else
  return false;
#endif
}
#endif

SysMon::~SysMon() { Stop(); }

// Install the external dump trigger (kill -USR2 <pid>) UNCONDITIONALLY, at
// VM init - not only when the sysmon thread is enabled. The default action
// for SIGUSR2 is process termination, so an unhandled USR2 would kill a
// plain `al` run; with the handler installed and the abort checks off, the flag
// simply stays unconsumed and nothing happens.
void SysMon::InstallDumpRequestSignalHandler() {
#ifndef _WIN32
  struct sigaction saDump;
  std::memset(&saDump, 0, sizeof(saDump));
  saDump.sa_handler = SysmonDumpRequestHandler;
  sigemptyset(&saDump.sa_mask);
  saDump.sa_flags = SA_RESTART;
  sigaction(SIGUSR2, &saDump, nullptr);
#endif
}

void SysMon::Start(uint64_t timeoutMs, VM *vm) {
  timeoutMs_ = timeoutMs;
  vm_ = vm;

#ifdef _WIN32
  // Duplicate the current thread handle so the sysmon thread can suspend
  // it for StackWalk64. The pseudo-handle from GetCurrentThread() is only
  // valid in the calling thread.
  HANDLE hSelf = GetCurrentThread();
  DuplicateHandle(GetCurrentProcess(), hSelf, GetCurrentProcess(), &vmThreadHandle_,
                  THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0);
  vmWinThreadId_ = GetCurrentThreadId();
#else
  vmThreadId_ = pthread_self();

  // Install SIGUSR1 handler for native stack capture. SA_SIGINFO: the
  // handler reads the interrupted PC/FP/SP from the ucontext (see the
  // handler comment for why backtrace() cannot run there).
  struct sigaction sa;
  std::memset(&sa, 0, sizeof(sa));
  sa.sa_sigaction = SysmonStackCaptureHandler;
  sa.sa_flags = SA_SIGINFO | SA_RESTART;
  sigemptyset(&sa.sa_mask);
  sigaction(SIGUSR1, &sa, nullptr);

  InstallDumpRequestSignalHandler();
#endif

  auto now = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  lastProgressMs_.store(now, std::memory_order_relaxed);

  // Pre-warm the watchdog knobs' static reads before the thread starts: the
  // first call runs getenv, and the sysmon thread's calls would race any
  // concurrent os.setEnv from a mutator (the TSan setenv/getenv pair the
  // upvalue-trigger guard surfaced). One call each here pins the statics
  // before a second thread can reach them.
  [[maybe_unused]] const bool watchdogEnabledWarm = WatchdogEnabled();
  [[maybe_unused]] const bool watchdogFullWarm = WatchdogFull();
  [[maybe_unused]] const uint64_t watchdogTimeoutWarm = WatchdogTimeoutSec();

  running_.store(true, std::memory_order_relaxed);
  active_.store(true, std::memory_order_relaxed);
  thread_ = std::thread(&SysMon::SysmonLoop, this);
}

void SysMon::Stop() {
  running_.store(false, std::memory_order_relaxed);
  {
    // Wake the loop immediately so the join below does not wait out the
    // remaining poll-increment sleep (which would tax every process exit).
    std::lock_guard<std::mutex> lock(wakeMutex_);
    wakeCv_.notify_all();
  }
  if (thread_.joinable()) {
    thread_.join();
  }
  active_.store(false, std::memory_order_relaxed);

#ifdef _WIN32
  if (vmThreadHandle_ != nullptr) {
    CloseHandle(vmThreadHandle_);
    vmThreadHandle_ = nullptr;
  }
#endif
}

void SysMon::Heartbeat() {
  if (!active_.load(std::memory_order_relaxed)) {
    return;
  }
  auto now = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  lastProgressMs_.store(now, std::memory_order_relaxed);
}

void SysMon::PumpEntry(bool quiescent) {
  if (!active_.load(std::memory_order_relaxed)) {
    return;
  }
  pumpEntered_.store(true, std::memory_order_release);
  if (!quiescent) {
    // Real wakeups are armed (watchers, timers, pending posts): the pump
    // parks on deliverable events - an interactive stdin wait lives here
    // and is legitimately unbounded. Not a quiescent window.
    quiescentSinceMs_.store(0, std::memory_order_relaxed);
    return;
  }
  // First quiescent entry starts the streak; re-entries preserve the clock
  // so the streak spans the whole "parked with nothing able to make
  // progress" window - the parallel kick-timer cycle re-enters the pump
  // every 25ms without any coroutine having run.
  uint64_t expected = 0;
  auto now = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  quiescentSinceMs_.compare_exchange_strong(expected, now, std::memory_order_relaxed, std::memory_order_relaxed);
}

void SysMon::PumpExit() { pumpEntered_.store(false, std::memory_order_release); }

void SysMon::NoteProgress() { quiescentSinceMs_.store(0, std::memory_order_relaxed); }

void SysMon::SysmonLoop() {
  // Fixed 500us poll cadence. Each round is one sysmon observation pass over
  // the registered executors (a few atomic reads per exec under the scheduler
  // lock) plus the dump-request flag check. The classic hang-abort checks run
  // at their own 500ms cadence measured in REAL time: coarse OS wakeup
  // granularity (Windows rounds every wait up to the ~15.6ms default
  // scheduler tick) makes round-counting cadences O(seconds) there, while
  // the checks' thresholds are seconds-scale and must be honored uniformly
  // on every OS.
  constexpr int kPollUs = 500;
  constexpr int64_t kHangCheckEveryMs = 500;
  int64_t lastHangCheckMs = 0;
  bool hangCheckArmed = false;
  // Observer thread: an escaping exception has no ALang frame to surface
  // through and would terminate the process silently - report and stop hard.
  try {
    while (running_.load(std::memory_order_relaxed)) {
      std::unique_lock<std::mutex> lock(wakeMutex_);
      wakeCv_.wait_for(lock, std::chrono::microseconds(kPollUs),
                       [this] { return !running_.load(std::memory_order_relaxed); });
      lock.unlock();
      if (!running_.load(std::memory_order_relaxed)) {
        break;
      }
      // On-demand diagnostic dump: kill -USR2 <pid> makes the signal handler
      // raise g_dumpRequested; the sysmon thread builds the state dump here
      // (never in the signal handler) and writes it without aborting.
      // POSIX only: g_dumpRequested rides on the SIGUSR2 handler (no signal
      // equivalent on Windows).
#ifndef _WIN32
      if (g_dumpRequested.exchange(false, std::memory_order_acq_rel)) {
        RequestDump();
      }
#endif

      // Sysmon observation pass: targeted slice preemption, local-queue
      // retake, GC-safepoint nudge. The slice fair-share authority.
      SysmonPoll();

      // Classic hang-abort checks at their 500ms real-time cadence (watchdog
      // feature, opt-out via AL_VM_WATCHDOG=off).
      const auto nowSteadyMs = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
      if (!hangCheckArmed) {
        lastHangCheckMs = nowSteadyMs;
        hangCheckArmed = true;
      } else if (nowSteadyMs - lastHangCheckMs >= kHangCheckEveryMs) {
        lastHangCheckMs = nowSteadyMs;
        // Hard wall-clock run budget: checked on the sysmon thread so expiry
        // inside a native call (where no dispatch cadence runs) still hits
        // the watchdog terminal. Soft budgets are the dispatch cadence's job.
        if (vm_->runBudgetDeadline_.load(std::memory_order_relaxed) != std::chrono::steady_clock::time_point{} &&
            vm_->TimeoutHard() && vm_->RunBudgetExpired()) {
          AbortRunBudgetExpired();
        }
        if (WatchdogEnabled()) {
          RunHangChecks();
        }
      }
    }
  } catch (const std::exception &e) {
    std::fprintf(stderr, "[FATAL] sysmon thread exception: %s\n", e.what());
    std::_Exit(EXIT_FAILURE);
  } catch (...) {
    std::fprintf(stderr, "[FATAL] sysmon thread unknown exception\n");
    std::_Exit(EXIT_FAILURE);
  }
}

void SysMon::RunHangChecks() {
  uint64_t staleId = 0;
  uint64_t staleDeadline = 0;
  // Due-timer abort only while the VM thread is parked inside a blocking
  // pump entry: there the pump that should service the timer is live, so a
  // 30s-overdue entry means the wakeup was lost or the loop wedged. Outside
  // the pump the VM thread is executing coroutine slices, and the
  // cooperative model does not pump the event loop while a coroutine runs -
  // a just-armed one-shot (e.g. the blocking-pool probe timer left armed
  // after the last pool item completed, or a sleep/watchdog timer armed
  // right before a long compute phase) legitimately stays overdue until
  // the coroutine next blocks. Aborting on that shape kills healthy
  // compute-bound runs: the ASan build's multi-MB verification scans trip
  // it in ~30s with a fresh heartbeat and an otherwise clean run.
  if (vm_ != nullptr && vm_->eventLoop_ != nullptr && pumpEntered_.load(std::memory_order_acquire) &&
      lang::HasStaleTimer(vm_->eventLoop_, timeoutMs_, &staleId, &staleDeadline)) {
    DumpAndAbort("stale timer (one-shot wakeup lost or event loop wedged)", staleId, staleDeadline);
    return;
  }

  // Quiescent-pump stall: the VM thread has spent the whole timeout
  // inside blocking pump entries during which no coroutine ran
  // instructions and nothing was armed on the event loop at entry (no
  // watchers, timers, or pending posts). The 25ms parallel kick timer
  // keeps such pumps cycling, so the heartbeat stays fresh and the
  // timer that started the wait has already fired and gone - the
  // stale-timer and heartbeat-stall checks cannot see this shape (a
  // one-shot wakeup that fired and was lost, or an app-level deadlock).
  // A coroutine parked through CoroBlockWithCleanup (wrapped native wait
  // context) produces the same pump shape legitimately and is held below;
  // runs in basic mode: the signature is precise, not a heuristic.
  const uint64_t quiescentSince = quiescentSinceMs_.load(std::memory_order_acquire);
  if (quiescentSince != 0) {
    auto now = static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count());
    if (now > quiescentSince && (now - quiescentSince) > timeoutMs_) {
      // Native-park hold: a coroutine parked through CoroBlockWithCleanup
      // (wrapped native wait context - an http serve loop, a pty reader)
      // keeps the pump quiescent by construction - the module's own native
      // loop drives progress and the VM event loop cannot see it. That
      // shape is a legitimate long-lived process, not a wedge: a
      // long-running server was killed here after 30 idle seconds when
      // launched without AL_VM_WATCHDOG=off. Plain VM parks (channel recv,
      // timers, stdin) never wrap a context and stay subject to the check.
      // Reset the streak so the check re-arms from zero once the native
      // park ends; a wedge that outlives the park aborts on a fresh
      // streak, and a lost VM-timer wakeup aborts through the stale-timer
      // check above instead.
      if (vm_ != nullptr && vm_->HasWrappedNativeParkWaiting()) {
        quiescentSinceMs_.store(0, std::memory_order_relaxed);
        return;
      }
      std::string reason = "quiescent blocking pump: no coroutine progress for " +
                           std::to_string((now - quiescentSince) / 1000) + "s and nothing armed on the event loop";
      DumpAndAbort(reason.c_str(), 0, 0, now - quiescentSince);
      return;
    }
  }

  // Heartbeat stall: the VM-thread heartbeat went stale, meaning
  // RunCoroUntilDone has not iterated. This also fires when the VM
  // thread is legitimately blocked in one long native call; a call
  // inside the registered wait-point bracket holds the escalation
  // below, so the threshold must exceed only unregistered blocking
  // calls; opt out via AL_VM_WATCHDOG=off. Gated while the VM thread is
  // inside a blocking pump entry: an armed watcher (interactive stdin
  // wait) legitimately parks the loop past any timeout, and the
  // quiescent-pump check above owns the wedge reporting for
  // pump-resident stalls. Module compilation is exempt the same way: a
  // fresh-checkout first boot compiles every imported module inside one
  // long native region (no slice cadence checks, SIGURG cannot
  // interrupt it), and aborting there loops forever because the aborted
  // run never writes its .alc caches.
  VMExec *mainExecHold = vm_ != nullptr ? vm_->execCtx_ : nullptr;
  const bool vmThreadInRegisteredNativeWait =
    mainExecHold != nullptr && mainExecHold->nativeWaitDepth_.load(std::memory_order_relaxed) > 0;
  if (WatchdogFull() && !pumpEntered_.load(std::memory_order_acquire) && !compiler::CompilerIsCompiling()) {
    auto now = static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count());
    uint64_t last = lastProgressMs_.load(std::memory_order_relaxed);

    // In-flight GC collect: the sweep runs ON the VM thread (the last
    // executor to arrive collects) with every other executor parked at the
    // safepoint, so the heartbeat is stale by design and SIGURG cannot
    // interrupt the sweep's C++ region - preemption rounds cannot recover
    // this shape. Key the escalation on the collector's progress counter
    // instead of the heartbeat: an advancing collect is held (it is
    // finishing, just slow - multi-M-object heaps sweep for minutes under
    // ASan), a counter frozen past the budget aborts as a wedged collector.
    bool gcCollectResident = false;
    if (vm_ != nullptr && vm_->sched_ != nullptr) {
      gcCollectResident = vm_->sched_->collectInFlight_.load(std::memory_order_acquire) != 0;
    }
    bool heartbeatStale = now > last && (now - last) > timeoutMs_;
    if (heartbeatStale && gcCollectResident) {
      const uint64_t progress = GcCollector::instance().CollectProgress();
      if (progress != lastCollectProgress_) {
        // The collector is advancing (mark drain, sweep walk or free loop).
        lastCollectProgress_ = progress;
        collectStallSinceMs_ = 0;
        heartbeatStale = false;
        if (!collectStallNoted_) {
          collectStallNoted_ = true;
          LOG_W << "watchdog: heartbeat stale " << (now - last)
                << " ms during in-flight GC collect - collector is advancing, hold applies";
        }
      } else {
        if (collectStallSinceMs_ == 0) {
          collectStallSinceMs_ = now;
        }
        if (now - collectStallSinceMs_ > kCollectWatchdogMs) {
          LOG_W << "watchdog: GC collect made no progress for " << (now - collectStallSinceMs_)
                << " ms - wedged collector";
        } else {
          heartbeatStale = false;
          if (!collectStallNoted_) {
            collectStallNoted_ = true;
            LOG_W << "watchdog: heartbeat stale " << (now - last)
                  << " ms during in-flight GC collect - collector is advancing, hold applies";
          }
        }
      }
    }

    // Registered native wait on the VM thread (the wait-point protocol):
    // the parked thread executes no bytecode and mutates no heap (the GC
    // quorum counts it as arrived-equivalent), so a stale heartbeat under
    // the registration is a legitimate shape - blocking module calls may
    // outlive the base budget (a modal dialog, a query wait, a slow
    // device). Hold the escalation below: the preempt rounds cannot reach
    // a cadence check from inside the wait anyway, so escalating there
    // only kills healthy applications after their budget. The notice
    // speaks only while the heartbeat is actually stale - the healthy
    // idle pump park on the pixel mediums keeps a depth>0 residence
    // around every hang check, which must stay silent - and re-arms
    // every kNativeWaitHoldRenoticeMs so a wedged filler (the native
    // call never returns) stays visible; kill -USR2 dumps on demand. The
    // hold keys on the VM thread's own executor registration, the same
    // counter the targeted-preempt skip (SysmonPoll) and the GC quorum
    // consume.
    if (heartbeatStale && vmThreadInRegisteredNativeWait) {
      if (nativeWaitHoldSinceMs_ == 0) {
        nativeWaitHoldSinceMs_ = now;
        LOG_W << "watchdog: VM thread parked in a registered native wait - heartbeat-stall escalation held";
      } else if (now - nativeWaitHoldSinceMs_ >= kNativeWaitHoldRenoticeMs) {
        LOG_W << "watchdog: VM thread native wait still held after " << (now - nativeWaitHoldSinceMs_) << " ms";
        nativeWaitHoldSinceMs_ = now;
      }
      heartbeatStale = false;
    } else {
      nativeWaitHoldSinceMs_ = 0;
    }

    if (heartbeatStale) {
      // Async preemption first: flag every runner (per-executor preempt
      // flag; the POSIX SIGURG ping rides along as an EINTR wake). An
      // interpreted slice ends at its cadence check and a compiled trace at
      // its back-edge, so a scheduler-visible wedge recovers and the
      // heartbeat resumes; only a wedge that survives this many preemption
      // rounds (a native call that cannot be interrupted, or something
      // truly lost) escalates to the dump + abort.
      bool preempted = false;
      if (preemptRounds_ < kMaxPreemptRounds) {
        ++preemptRounds_;
        preempted = true;
        LOG_W << "watchdog: stall detected (" << (now - last) << " ms without progress) -> async preempt round "
              << preemptRounds_;
        vm_->SignalAllWorkersPreempt();
      }
      if (!preempted) {
        // Refine a stall that is actually a GC safepoint barrier wait: the
        // VM thread parks at the barrier until the quorum arrives, so its
        // heartbeat goes stale while the real wedge is a straggler executor
        // that never arrived - a long native call SIGURG cannot interrupt
        // (GcGuard regions defer safepoint arrival for their duration).
        // Naming the shape makes the dump read as a barrier stall with a
        // identifiable straggler (the worker stacks follow in the dump),
        // not an undiagnosed VM-thread wedge. Forensic reads without the
        // scheduler lock, same as the dump's Worker Phases section.
        const char *reason = "VM thread heartbeat stall";
        std::string barrierReason;
        if (vm_ != nullptr && vm_->sched_ != nullptr) {
          auto &sched = *vm_->sched_;
          // A wait-point member (blocked in a registered syscall) counts as
          // arrived-equivalent - a stall only exists when the registered set
          // falls short of the full executor count.
          if (sched.gcRequested_ && sched.collectInFlight_.load(std::memory_order_acquire) == 0 &&
              sched.safepointCount_ + sched.waitPointCount_.load(std::memory_order_relaxed) < sched.totalWorkers_) {
            barrierReason = "GC safepoint barrier straggler: quorum " + std::to_string(sched.safepointCount_) + "/" +
                            std::to_string(sched.totalWorkers_) + " reached, no collect in flight";
            reason = barrierReason.c_str();
          }
        }
        DumpAndAbort(reason, 0, 0);
        return;  // abort() should not return, but just in case
      }
    } else if (now > last && (now - last) <= timeoutMs_) {
      // Progress genuinely resumed (heartbeat fresh within the base
      // budget): the preemption worked or the stall cleared. A stale
      // heartbeat inside the collect hold must NOT land here - it would
      // reset the one-shot note and the wedge clock every check.
      preemptRounds_ = 0;
      collectStallNoted_ = false;
      collectStallSinceMs_ = 0;
      lastCollectProgress_ = 0;
    }
  } else {
    // Hang checks gated off (pump residence, compilation): the hold clock
    // has no meaning while this thread's residence is owned by another
    // check.
    nativeWaitHoldSinceMs_ = 0;
  }
}

void SysMon::SysmonPoll() {
  if (vm_ == nullptr) {
    return;
  }
  const uint64_t preemptUs = SysmonPreemptUs();
  if (preemptUs == 0) {
    // AL_CO_PREEMPT_MS=0: the whole observation pass off (debug escape
    // hatch - slices then rely on cooperative yields only).
    return;
  }
  const uint64_t retakeUs = SysmonRetakeUs();
  const auto nowUs =
    std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  // Preemption targets collected under the scheduler lock, flagged after
  // releasing it: the flag store is what ends the slice (at the target's
  // next cadence check) and works on every platform - Windows has no signal
  // equivalent. The POSIX SIGURG ping additionally EINTR-interrupts wrapped
  // native waits so the cadence check is reached sooner. Flagging/pinging a
  // worker that exits right after the snapshot is harmless.
  std::vector<VMExec *> preemptExecs;
#ifndef _WIN32
  std::vector<pthread_t> preemptPings;
#endif
  // Retake candidates: worker ids whose owner executor sat frozen in a
  // native call past the retake threshold. Only the id moves across the
  // lock boundary - the queue move itself re-takes the lock below.
  std::vector<int> retakeWorkerIds;

  // Bounded lock acquisition: sched_->mu_ is shared with the scheduler hot
  // path. One try_lock per pass (2 kHz) instead of an unbounded block - a
  // briefly-held lock succeeds on the next pass, and a lock owned forever
  // (a wedged holder) must not stall this loop: the watchdog hang-abort
  // checks that follow SysmonPoll() inside SysmonLoop are the last-resort
  // reporter for exactly that shape.
  if (vm_->sched_ != nullptr && vm_->sched_->mu_.try_lock()) {
    std::lock_guard<std::mutex> unlocker(vm_->sched_->mu_, std::adopt_lock);
    for (VMExec *e : vm_->sched_->execs_) {
      const int64_t start = e->sliceStartUs_.load(std::memory_order_relaxed);
      if (start == 0) {
        // No live slice on this executor - not frozen-in-native, just idle.
        e->probeFrozenSinceUs_.store(0, std::memory_order_relaxed);
        continue;
      }
      const uint64_t tick = e->dispatchTick_.load(std::memory_order_relaxed);
      const bool frozen = tick == e->probeLastTick_.load(std::memory_order_relaxed);
      e->probeLastTick_.store(tick, std::memory_order_relaxed);

      // Targeted preemption: the slice outlived its fair-share window. The
      // preempt flag (or the SIGURG handler's flag store on POSIX) only
      // marks the target executor; the slice ends at its next cadence check
      // / JIT back-edge tick. A slice inside a long native call keeps
      // getting flagged (flag waits) but is never aborted - per-slice
      // preemption is unlimited by design. Executors inside a native call
      // are skipped: a registered native wait by explicit depth, and an
      // UNREGISTERED one by the frozen tick (no dispatch-tick progress for
      // one poll round = the executor is not running interpreter/JIT code,
      // so the ping cannot reach a cadence check there anyway) - on
      // poll/select-based natives the repeated EINTR only corrupts the
      // blocking call. The flag alone would be harmless there, but the ping
      // is part of the same delivery and is what justifies the skip.
      if (nowUs - start > static_cast<int64_t>(preemptUs) && !frozen &&
          e->nativeWaitDepth_.load(std::memory_order_relaxed) == 0) {
        preemptExecs.push_back(e);
#ifndef _WIN32
        preemptPings.push_back(e->sysThread_);
#endif
      }
      // Retake: a frozen tick means the executor is parked inside a native
      // call while its slice stays live. After the threshold, flush its
      // local queue so the stranded coros remain schedulable. Re-arm the
      // freeze timer after a flush to bound the log rate (10/s per worker).
      if (frozen) {
        const int64_t since = e->probeFrozenSinceUs_.load(std::memory_order_relaxed);
        if (since == 0) {
          e->probeFrozenSinceUs_.store(nowUs, std::memory_order_relaxed);
        } else if (nowUs - since > static_cast<int64_t>(retakeUs) && e->schedWorkerId_ >= 0) {
          retakeWorkerIds.push_back(e->schedWorkerId_);
          e->probeFrozenSinceUs_.store(nowUs, std::memory_order_relaxed);
        }
      } else {
        e->probeFrozenSinceUs_.store(0, std::memory_order_relaxed);
      }
    }
  }

  // The main thread's executor (never in sched_->execs_; workers only): it
  // runs slices in every mode - the coordinator pump, and ALL slices when
  // AL_CO_MAXPROCS=1. Its preempt target is the coordinator's pthread.
  {
    VMExec *mainExec = vm_->execCtx_;
    const int64_t start = mainExec->sliceStartUs_.load(std::memory_order_relaxed);
    if (start == 0) {
      mainExec->probeFrozenSinceUs_.store(0, std::memory_order_relaxed);
    } else {
      const uint64_t tick = mainExec->dispatchTick_.load(std::memory_order_relaxed);
      const bool frozen = tick == mainExec->probeLastTick_.load(std::memory_order_relaxed);
      mainExec->probeLastTick_.store(tick, std::memory_order_relaxed);
      if (nowUs - start > static_cast<int64_t>(preemptUs) && !frozen &&
          mainExec->nativeWaitDepth_.load(std::memory_order_relaxed) == 0) {
        preemptExecs.push_back(mainExec);
#ifndef _WIN32
        preemptPings.push_back(vm_->vmPthread_);
#endif
      }
      // Retake for the main executor is unnecessary: the coordinator's
      // readyQueue_ is drained by the coordinator itself between slices,
      // and no scheduler queue is bound to it (localQueues_[0] holds
      // coroutine affinity, flushed via stealing when workers go idle).
      if (frozen) {
        if (mainExec->probeFrozenSinceUs_.load(std::memory_order_relaxed) == 0) {
          mainExec->probeFrozenSinceUs_.store(nowUs, std::memory_order_relaxed);
        }
      } else {
        mainExec->probeFrozenSinceUs_.store(0, std::memory_order_relaxed);
      }
    }
  }

  for (VMExec *e : preemptExecs) {
    e->asyncPreempt_.store(1, std::memory_order_relaxed);
  }
#ifndef _WIN32
  for (pthread_t tid : preemptPings) {
    pthread_kill(tid, SIGURG);
  }
#endif

  // Retake execution: move the stranded local queue onto the global queue
  // (under the scheduler lock - same discipline as PopFor's steal path).
  // Same bounded acquisition as above: a skipped flush re-runs after the
  // next retake threshold, while the hang-abort checks keep cycling.
  if (!retakeWorkerIds.empty() && vm_->sched_ != nullptr && vm_->sched_->mu_.try_lock()) {
    std::lock_guard<std::mutex> unlocker(vm_->sched_->mu_, std::adopt_lock);
    for (int wid : retakeWorkerIds) {
      if (wid < 0 || wid >= static_cast<int>(vm_->sched_->localQueues_.size())) {
        continue;
      }
      auto &local = vm_->sched_->localQueues_[static_cast<size_t>(wid)];
      if (local.empty()) {
        continue;
      }
      const size_t moved = local.size();
      for (HeapFrame *hf : local) {
        vm_->sched_->globalQueue_.push_back(hf);
      }
      local.clear();
      LOG_W << "sysmon: retake - worker " << wid << " frozen in a native call past " << (SysmonRetakeUs() / 1000)
            << " ms, moved " << moved << " queued coroutine(s) to the global queue";
      vm_->sched_->cv_.notify_all();
    }
  }

  // GC nudge: a pending safepoint request that has not been reached within
  // 20ms gets a preemption broadcast so every runner ends its slice and
  // arrives at the barrier. Without an instruction budget this is the GC
  // latency backstop - a worker mid-long-slice would otherwise delay the
  // collection by the slice's full length. Under heavy timer/scheduler load
  // a round legitimately needs a few tens of ms to reach quorum, so routine
  // nudges stay at debug level; a full second without quorum is a real
  // wedge candidate and surfaces as a rate-limited warning.
  if (vm_->sched_ != nullptr && vm_->sched_->gcPendingFlag_.load(std::memory_order_acquire)) {
    // A collection in flight means the quorum IS reached and the round is
    // running (gcPendingFlag_ clears only when the round completes):
    // accruing the arrival clock here would report the sweep itself as a
    // stuck quorum. Reset the clock so a follow-up request arms fresh.
    if (vm_->sched_->collectInFlight_.load(std::memory_order_acquire) != 0) {
      gcPendingSinceUs_ = 0;
    } else if (gcPendingSinceUs_ == 0) {
      gcPendingSinceUs_ = nowUs;
      gcNudgeLastUs_ = nowUs;
    } else {
      if (nowUs - gcNudgeLastUs_ > 20000) {  // 20ms
        vm_->SignalAllWorkersPreempt();
        const int64_t pendingMs = (nowUs - gcPendingSinceUs_) / 1000;
        if (pendingMs >= 1000 && nowUs - gcWarnLastUs_ > 1000000) {
          LOG_W << "sysmon: GC safepoint unreached for " << pendingMs << " ms -> preempt broadcast";
          gcWarnLastUs_ = nowUs;
        } else {
          LOG_D << "sysmon: GC safepoint pending " << pendingMs << " ms -> preempt broadcast";
        }
        gcNudgeLastUs_ = nowUs;  // re-arm: nudge again every 20ms while pending
      }
    }
  } else {
    gcPendingSinceUs_ = 0;
  }
}

void SysMon::DumpCoroState(std::string &out) {
  if (vm_ == nullptr) {
    out += "  (VM not initialized)\n";
    return;
  }

  const auto &readyQueue = vm_->readyQueue_;
  out += "  Coroutines in readyQueue_: " + std::to_string(readyQueue.size()) + "\n\n";

  for (size_t ci = 0; ci < readyQueue.size(); ++ci) {
    HeapFrame *hf = readyQueue[ci];
    char hdr[128];
    std::snprintf(hdr, sizeof(hdr), "Coroutine #%zu: %p\n", ci, (void *)hf);
    out += hdr;

    char stateBuf[256];
    std::snprintf(
      stateBuf, sizeof(stateBuf), "  State: %s  retryPc: %zu  coroNativeContext: %p%s\n", CoroStateStr(hf->state),
      hf->retryPc, hf->coroNativeContext.load(std::memory_order_relaxed),
      hf->coroNativeContext.load(std::memory_order_relaxed) != nullptr ? " (blocked in native module)" : "");
    out += stateBuf;

    // Dump call stack
    size_t depth = hf->stackDepth;
    if (depth > hf->stack.size()) {
      depth = hf->stack.size();
    }
    if (depth == 0) {
      out += "  Call stack: (empty)\n";
    } else {
      out += "  Call stack (" + std::to_string(depth) + " frames):\n";
      const auto &codes = vm_->codes_;
      for (size_t fi = 0; fi < depth; ++fi) {
        const Frame &frame = hf->stack[fi];
        if (frame.code >= codes.size()) {
          out += "    [" + std::to_string(fi) + "] (invalid code index)\n";
          continue;
        }
        const Code &code = codes[frame.code];
        int lineno = 0;
        if (frame.pc > 0 && frame.pc <= code.insts.size()) {
          lineno = static_cast<int>(code.insts[frame.pc - 1].lineno);
        }
        char fbuf[512];
        std::snprintf(fbuf, sizeof(fbuf), "    [%zu] %s  %s  pc=%zu  line=%d\n", fi, code.name.c_str(),
                      code.sourceFile.c_str(), frame.pc, lineno);
        out += fbuf;
      }
    }
    out += "\n";
  }

  // Dump stdin-blocked coroutines
  const auto &stdinBlocked = vm_->stdinBlockedCoros_;
  if (!stdinBlocked.empty()) {
    out += "  Stdin-Blocked Coroutines: " + std::to_string(stdinBlocked.size()) + "\n";
    for (size_t i = 0; i < stdinBlocked.size(); ++i) {
      char buf[64];
      std::snprintf(buf, sizeof(buf), "    %p\n", (void *)stdinBlocked[i]);
      out += buf;
    }
    out += "\n";
  }

  // Scheduler queues: what the worker pool can actually dispatch. try_lock so
  // a wedge holding mu_ (e.g. a worker stuck mid-pop) still yields a dump.
  if (vm_->sched_ != nullptr) {
    auto dumpEntry = [&out](HeapFrame *hf) {
      char b[256];
      std::snprintf(b, sizeof(b), "    hf=%p id=%llu state=%s lastRunner=%d schedOwned=%d teardown=%d\n", (void *)hf,
                    (unsigned long long)hf->logCoroId, CoroStateStr(hf->state),
                    hf->lastRunner.load(std::memory_order_relaxed), (int)hf->schedOwned,
                    (int)hf->parkTeardown.load(std::memory_order_relaxed));
      out += b;
    };
    if (vm_->sched_->mu_.try_lock()) {
      std::lock_guard<std::mutex> unlocker(vm_->sched_->mu_, std::adopt_lock);
      char buf[192];
      std::snprintf(buf, sizeof(buf), "  Sched globalQueue_: %zu entr%s\n", vm_->sched_->globalQueue_.size(),
                    vm_->sched_->globalQueue_.size() == 1 ? "y" : "ies");
      out += buf;
      for (HeapFrame *hf : vm_->sched_->globalQueue_) {
        dumpEntry(hf);
      }
      for (size_t qi = 0; qi < vm_->sched_->localQueues_.size(); ++qi) {
        const auto &dq = vm_->sched_->localQueues_[qi];
        if (dq.empty()) {
          continue;
        }
        std::snprintf(buf, sizeof(buf), "  Sched localQueue_[%zu]: %zu entries\n", qi, dq.size());
        out += buf;
        for (HeapFrame *hf : dq) {
          dumpEntry(hf);
        }
      }
    } else {
      out += "  Sched queues: (mu_ held - could not snapshot)\n";
    }
    out += "\n";
    // Staged-wake registries: a READY coroutine that sits in neither the
    // scheduler queues nor readyQueue_ must be findable here, or a wake was
    // lost between staging and merge.
    char wakeBuf[256];
    {
      std::lock_guard<std::mutex> lock(vm_->pendingWakesMutex_);
      std::snprintf(wakeBuf, sizeof(wakeBuf), "  pendingWakes_: %zu entr%s\n", vm_->pendingWakes_.size(),
                    vm_->pendingWakes_.size() == 1 ? "y" : "ies");
      out += wakeBuf;
      for (HeapFrame *hf : vm_->pendingWakes_) {
        dumpEntry(hf);
      }
    }
    {
      std::lock_guard<std::mutex> lock(vm_->earlyWakeMutex_);
      std::snprintf(wakeBuf, sizeof(wakeBuf), "  earlyWakes_: %zu staged\n", vm_->earlyWakes_.size());
      out += wakeBuf;
      for (auto &ew : vm_->earlyWakes_) {
        dumpEntry(ew.first);
      }
    }
    out += "\n";
  }
  // Live-coroutine census: every HeapFrame on the heap with its park state.
  // This is the only place a coro stranded outside every queue and registry
  // (the wedge shape: WAITING with no armed timer, or READY with no queue
  // entry) becomes visible.
  {
    int coroCount = 0;
    char buf[256];
    GcCollector::instance().ForEachHeapObject([&](GcHeader *h) {
      if (h->type != GcType_HeapFrame) {
        return;
      }
      auto *hf = reinterpret_cast<HeapFrame *>(h);
      if (!hf->dispatchedOnce && hf->state == CORO_DONE) {
        return;  // finished frames that never dispatched
      }
      if (coroCount == 0) {
        out += "  Live coroutines (heap walk):\n";
      }
      std::snprintf(buf, sizeof(buf),
                    "    hf=%p id=%llu state=%s schedOwned=%d queued=%d teardown=%d retryPc=%zu selState=%p "
                    "waitAny=%p parkedChan=%d nativeCtx=%p\n",
                    (void *)hf, (unsigned long long)hf->logCoroId, CoroStateStr(hf->state), (int)hf->schedOwned,
                    (int)hf->queuePinned.load(std::memory_order_relaxed),
                    (int)hf->parkTeardown.load(std::memory_order_relaxed), hf->retryPc, hf->selectState,
                    hf->waitAnyState, hf->parkedChannel != nullptr ? 1 : 0,
                    hf->coroNativeContext.load(std::memory_order_relaxed));
      out += buf;
      // Parked or mid-slice coroutines carry their frames in hf->stack -
      // name the top frames so a storming coroutine is identifiable from the
      // dump alone (the readyQueue section only covers the queue head).
      size_t depth = hf->stackDepth;
      if (depth > hf->stack.size()) {
        depth = hf->stack.size();
      }
      if (depth > 0) {
        size_t top = depth < 3 ? depth : 3;
        out += "      frames:";
        for (size_t fi = depth - top; fi < depth; ++fi) {
          const Frame &frame = hf->stack[fi];
          if (frame.code < vm_->codes_.size()) {
            const Code &code = vm_->codes_[frame.code];
            out += " " + code.name + ":" + std::to_string(frame.pc);
          } else {
            out += " (invalid)";
          }
        }
        out += "\n";
      }
      ++coroCount;
    });
    if (coroCount > 0) {
      out += "\n";
    }
  }
}

void SysMon::DumpEventLoopState(std::string &out) {
  if (vm_ == nullptr) {
    out += "  (VM not initialized)\n";
    return;
  }
  out += lang::DumpEventLoopState(vm_->eventLoop_);
  out += vm_->StdoutWatchDumpLine();
  out += "\n";
}

// On-demand diagnostic dump (kill -USR1 <pid>): builds the same state the
// hang path dumps and writes it to the shared out-of-tree dump dir
// (WatchdogDumpWrite) WITHOUT aborting. Runs on the sysmon thread - the VM
// keeps running.
void SysMon::RequestDump() {
  if (!active_.load(std::memory_order_relaxed)) {
    return;
  }
  std::string dump;
  dump += "=== ALang Diagnostic Dump (SIGUSR1 request) ===\n";
  DumpCoroState(dump);
  dump += "\n=== Worker Phases ===\n";
  if (vm_ != nullptr && vm_->sched_ != nullptr) {
    AppendExecDiagnostics(vm_, dump);
    std::lock_guard<std::mutex> lock(vm_->sched_->phaseMutex_);
    int wid = 1;
    for (auto *ph : vm_->sched_->workerPhase_) {
      int v = ph != nullptr ? ph->load(std::memory_order_relaxed) : -1;
      const char *name = v == 0 ? "idle-pop-wait" : v == 4 ? "running-slice" : "other";
      dump += "  worker " + std::to_string(wid) + ": phase " + std::to_string(v) + " (" + name + ")\n";
      ++wid;
    }
    dump += "  gcRequested_=" + std::to_string((int)vm_->sched_->gcRequested_) +
            " collecting_=" + std::to_string((int)vm_->sched_->collecting_) +
            " safepointCount_=" + std::to_string(vm_->sched_->safepointCount_) +
            " waitPointCount_=" + std::to_string(vm_->sched_->waitPointCount_.load(std::memory_order_relaxed)) +
            " idleCount_=" + std::to_string(vm_->sched_->idleCount_) +
            " totalWorkers_=" + std::to_string(vm_->sched_->totalWorkers_) +
            " poolMembers_=" + std::to_string(vm_->sched_->poolMembers_) +
            " poolArrived_=" + std::to_string(vm_->sched_->poolArrived_) +
            " quorumReached_=" + std::to_string((int)vm_->sched_->quorumReached_) + "\n";
  }
  dump += "\n";
  DumpNativeStack(dump);
#ifndef _WIN32
  // Worker-thread stacks + running-coroutine identity: a storm or wedge
  // usually lives in the coroutine a worker is executing, and the VM-thread
  // stack alone cannot show it. Both worker containers must be walked (the
  // primary spawn path is pthread_create - mnThreads_ only holds the
  // std::thread fallback); the same SIGUSR1 capture the abort dump uses.
  if (vm_ != nullptr && (!vm_->mnThreads_.empty() || !vm_->mnPthreadWorkers_.empty())) {
    dump += "\n=== Worker Thread Native Stacks ===\n";
    int wid = 1;
    // Running-coroutine identity per worker (forensic read, same discipline
    // as the phase tags): names the ALang coroutine whose slice the worker
    // is inside, so the churn source is identifiable without a second dump.
    std::unordered_map<int, HeapFrame *> runningCoro;
    if (vm_->sched_ != nullptr) {
      std::lock_guard<std::mutex> lock(vm_->sched_->mu_);
      for (auto *exec : vm_->sched_->execs_) {
        if (exec->schedWorkerId_ >= 0 && exec->currentCoro_ != nullptr) {
          runningCoro[exec->schedWorkerId_] = exec->currentCoro_;
        }
      }
    }
    auto dumpWorker = [&](int wid, pthread_t tid) {
      dump += "  -- worker " + std::to_string(wid) + " --";
      auto rc = runningCoro.find(wid);
      if (rc != runningCoro.end() && rc->second != nullptr) {
        dump += "  [running coro id=" + std::to_string((unsigned long long)rc->second->logCoroId) +
                " state=" + std::to_string((int)rc->second->state) + "]";
      }
      dump += "\n";
      std::string tmp;
      if (!CaptureWorkerStack(tid, tmp)) {
        dump += "  (signal handler did not fire; suspend-capture failed)\n";
      } else {
        dump += tmp;
      }
    };
    for (auto &t : vm_->mnThreads_) {
      dumpWorker(wid, t.native_handle());
      ++wid;
    }
    for (pthread_t h : vm_->mnPthreadWorkers_) {
      dumpWorker(wid, h);
      ++wid;
    }
  }
#endif
  WatchdogDumpWrite(dump);
}

void SysMon::DumpNativeStack(std::string &out) {
  out += "=== VM Thread Native Stack ===\n";

#ifndef _WIN32
  if (!CaptureWorkerStack(vmThreadId_, out)) {
    out += "  (signal handler did not fire; suspend-capture failed - thread may be in uninterruptible state)\n";
    return;
  }
#else
  // Windows: suspend the VM thread, walk its stack with StackWalk64, resume.
  // The budget terminal (dispatch-cadence escalation) calls DumpAndAbort on
  // the VM thread itself, and SuspendThread on the current thread would
  // freeze the caller mid-dump: the re-entry guard then turns every later
  // dump attempt into a no-op and the process spins forever without a
  // banner or dump. When the caller is the VM thread, capture the caller's
  // own stack inline instead - no suspension needed.
  if (vmWinThreadId_ != 0 && GetCurrentThreadId() == vmWinThreadId_) {
    void *frames[64];
    const USHORT captured = RtlCaptureStackBackTrace(0, 64, frames, nullptr);
    HANDLE hProc = GetCurrentProcess();
    SymInitialize(hProc, nullptr, TRUE);
    for (USHORT i = 0; i < captured; ++i) {
      char symBuf[sizeof(SYMBOL_INFO) + 256];
      PSYMBOL_INFO sym = reinterpret_cast<PSYMBOL_INFO>(symBuf);
      sym->SizeOfStruct = sizeof(SYMBOL_INFO);
      sym->MaxNameLen = 255;  // must match the buffer tail, else SymFromAddr yields empty names
      DWORD64 disp = 0;
      const DWORD64 pc = static_cast<DWORD64>(reinterpret_cast<uintptr_t>(frames[i]));
      if (SymFromAddr(hProc, pc, &disp, sym)) {
        char line[512];
        std::snprintf(line, sizeof(line), "  #%u  %s+0x%llx  [0x%llx]\n", static_cast<unsigned>(i), sym->Name,
                      static_cast<unsigned long long>(disp), static_cast<unsigned long long>(pc));
        out += line;
      } else {
        char line[128];
        std::snprintf(line, sizeof(line), "  #%u  0x%llx\n", static_cast<unsigned>(i),
                      static_cast<unsigned long long>(pc));
        out += line;
      }
    }
    SymCleanup(hProc);
    return;
  }
  if (vmThreadHandle_ == nullptr) {
    out += "  (VM thread handle not available)\n";
    return;
  }

  HANDLE hProc = GetCurrentProcess();
  SymInitialize(hProc, nullptr, TRUE);

  DWORD oldSuspend = SuspendThread(vmThreadHandle_);
  if (oldSuspend == (DWORD)-1) {
    out += "  (SuspendThread failed — error " + std::to_string(GetLastError()) + ")\n";
    SymCleanup(hProc);
    return;
  }

  CONTEXT ctx;
  std::memset(&ctx, 0, sizeof(ctx));
  ctx.ContextFlags = CONTEXT_FULL;
  if (!GetThreadContext(vmThreadHandle_, &ctx)) {
    out += "  (GetThreadContext failed — error " + std::to_string(GetLastError()) + ")\n";
    ResumeThread(vmThreadHandle_);
    SymCleanup(hProc);
    return;
  }

  STACKFRAME64 sf;
  std::memset(&sf, 0, sizeof(sf));
  sf.AddrPC.Mode = sf.AddrStack.Mode = sf.AddrFrame.Mode = AddrModeFlat;

#if defined(_M_X64) || defined(_M_AMD64) || defined(__x86_64__)
  sf.AddrPC.Offset = ctx.Rip;
  sf.AddrStack.Offset = ctx.Rsp;
  sf.AddrFrame.Offset = ctx.Rbp;
  DWORD machine = IMAGE_FILE_MACHINE_AMD64;
#else
  sf.AddrPC.Offset = ctx.Eip;
  sf.AddrStack.Offset = ctx.Esp;
  sf.AddrFrame.Offset = ctx.Ebp;
  DWORD machine = IMAGE_FILE_MACHINE_I386;
#endif

  int frameCount = 0;
  while (StackWalk64(machine, hProc, vmThreadHandle_, &sf, &ctx, nullptr, SymFunctionTableAccess64, SymGetModuleBase64,
                     nullptr) &&
         frameCount < 64) {
    char symBuf[sizeof(SYMBOL_INFO) + 256];
    PSYMBOL_INFO sym = reinterpret_cast<PSYMBOL_INFO>(symBuf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;  // must match the buffer tail, else SymFromAddr yields empty names
    DWORD64 disp = 0;
    if (SymFromAddr(hProc, sf.AddrPC.Offset, &disp, sym)) {
      char line[512];
      std::snprintf(line, sizeof(line), "  #%d  %s+0x%llx  [0x%llx]\n", frameCount, sym->Name, (unsigned long long)disp,
                    (unsigned long long)sf.AddrPC.Offset);
      out += line;
    } else {
      char line[128];
      std::snprintf(line, sizeof(line), "  #%d  0x%llx\n", frameCount, (unsigned long long)sf.AddrPC.Offset);
      out += line;
    }
    ++frameCount;
  }

  ResumeThread(vmThreadHandle_);
  SymCleanup(hProc);
#endif
  out += "\n";
}

void SysMon::DumpAndAbort(const char *reason, uint64_t staleTimerId, uint64_t staleDeadlineMs,
                          uint64_t stallOverrideMs) {
  // Prevent double-dump from re-entry.
  static std::atomic<bool> dumping{false};
  if (dumping.exchange(true)) {
    return;
  }

  // Forensic breadcrumb: print the reason immediately, before any dump
  // stage runs. A dump stage that wedges (a lock the stopped thread holds,
  // a capture primitive that stalls) then still leaves the reason visible
  // on stderr, and the AL_DUMP_TRACE stage markers (below) pin down the
  // wedged stage.
  const bool traceStages = std::getenv("AL_DUMP_TRACE") != nullptr;
  auto traceStage = [traceStages](const char *stage) {
    if (traceStages) {
      std::fprintf(stderr, "[DUMPTRACE] %s\n", stage);
      std::fflush(stderr);
    }
  };
  if (traceStages) {
    std::fprintf(stderr, "[DUMPTRACE] enter: %s\n", reason);
    std::fflush(stderr);
  }

  auto now = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  uint64_t last = lastProgressMs_.load(std::memory_order_relaxed);
  uint64_t stalledSec = (now - last) / 1000;
  if (stallOverrideMs != 0) {
    stalledSec = stallOverrideMs / 1000;
  }

  {
    const std::string mode = vm_ != nullptr ? vm_->WatchdogDumpMode() : std::string("full");
    if (mode == "off" || mode == "metadata") {
      char details[256];
      std::snprintf(details, sizeof(details), "{\"reason\":\"%s\",\"stalledSeconds\":%llu,\"mode\":\"%s\"}", reason,
                    (unsigned long long)stalledSec, mode.c_str());
      if (vm_ != nullptr) {
        vm_->EmitEvent("watchdog_termination", details);
        if (!vm_->WatchdogDumpPath().empty()) {
          WatchdogDumpWriteToPath(std::string(details) + "\n", vm_->WatchdogDumpPath());
        }
      }
      if (mode != "off") {
        std::fprintf(stderr, "ALang Watchdog: hang detected (%s, stalled %llu s); full dump disabled by policy\n",
                     reason, (unsigned long long)stalledSec);
        std::fflush(stderr);
      }
#ifdef _WIN32
      _set_error_mode(1);
      SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
      // The managed child processes die with the run: abort() skips ~VM().
      if (vm_ != nullptr) {
        vm_->ReapManagedProcesses();
      }
      std::abort();
    }
  }
  std::string dump;
  dump += "=== ALang Watchdog: Hang Detected ===\n";

  char hdr[320];
  if (staleDeadlineMs != 0) {
    std::snprintf(hdr, sizeof(hdr),
                  "Reason: %s\nStale timer id=%llu, deadline=%llu ms (overdue by %llu s); last heartbeat: %llu ms, "
                  "now: %llu ms\n\n",
                  reason, (unsigned long long)staleTimerId, (unsigned long long)staleDeadlineMs,
                  (unsigned long long)((now - staleDeadlineMs) / 1000), (unsigned long long)last,
                  (unsigned long long)now);
  } else if (stallOverrideMs != 0) {
    // Quiescent-pump abort: the heartbeat is deliberately fresh (the kick
    // timer cycle re-feeds it), so the heartbeat-derived age would read as a
    // false "0 seconds" - report the quiescent streak instead.
    std::snprintf(hdr, sizeof(hdr),
                  "Reason: %s\nQuiescent for %llu seconds with no coroutine progress and nothing armed on the event "
                  "loop (last heartbeat: %llu ms, now: %llu ms)\n\n",
                  reason, (unsigned long long)stalledSec, (unsigned long long)last, (unsigned long long)now);
  } else {
    std::snprintf(hdr, sizeof(hdr),
                  "Reason: %s\nNo VM progress for %llu seconds (last heartbeat: %llu ms, now: %llu ms)\n\n", reason,
                  (unsigned long long)stalledSec, (unsigned long long)last, (unsigned long long)now);
  }
  dump += hdr;

  dump += "=== Coroutine State ===\n";
  traceStage("coro-state");
  DumpCoroState(dump);
  dump += "\n";

  // Faulted coroutines are DONE and never appear in the ready queue above,
  // so a hang caused by an unobserved coroutine fault would otherwise dump
  // with no trace of the fault at all. Surface the deferred-fault record
  // (first fault's site + message) here; empty when nothing is pending.
  if (vm_ != nullptr) {
    std::string faults = vm_->FormatUnobservedFaults();
    if (!faults.empty()) {
      dump += "=== Unobserved Coroutine Faults ===\n";
      dump += faults;
      dump += "\n";
    }
  }

  // Worker phase tags: which loop section each worker is parked in.
  traceStage("faults");
  if (vm_ != nullptr && vm_->sched_ != nullptr) {
    dump += "=== Worker Phases ===\n";
    traceStage("worker-phases");
    AppendExecDiagnostics(vm_, dump);
    std::lock_guard<std::mutex> lock(vm_->sched_->phaseMutex_);
    int wid = 1;
    for (auto *ph : vm_->sched_->workerPhase_) {
      int v = ph != nullptr ? ph->load(std::memory_order_relaxed) : -1;
      const char *name = v == 0 ? "idle-pop-wait" : v == 4 ? "running-slice" : "other";
      dump += "  worker " + std::to_string(wid) + ": phase " + std::to_string(v) + " (" + name + ")\n";
      ++wid;
    }
    dump += "  gcRequested_=" + std::to_string((int)vm_->sched_->gcRequested_) +
            " collecting_=" + std::to_string((int)vm_->sched_->collecting_) +
            " safepointCount_=" + std::to_string(vm_->sched_->safepointCount_) +
            " waitPointCount_=" + std::to_string(vm_->sched_->waitPointCount_.load(std::memory_order_relaxed)) +
            " idleCount_=" + std::to_string(vm_->sched_->idleCount_) +
            " totalWorkers_=" + std::to_string(vm_->sched_->totalWorkers_) +
            " poolMembers_=" + std::to_string(vm_->sched_->poolMembers_) +
            " poolArrived_=" + std::to_string(vm_->sched_->poolArrived_) +
            " collects=" + std::to_string(vm_->sched_->collectCount_.load()) +
            " inFlight=" + std::to_string(vm_->sched_->collectInFlight_.load()) +
            " poolHandoffs=" + std::to_string(vm_->poolHandoffCount_.load());
    if (vm_->sched_->collectInFlight_.load()) {
      int64_t nowMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count();
      dump += " curMs=" + std::to_string(nowMs - vm_->sched_->collectStartMs_.load());
    }
    dump += "\n";
  }

  dump += "=== Event Loop State ===\n";
  traceStage("event-loop");
  DumpEventLoopState(dump);
  dump += "\n";

  traceStage("native-stack");
  DumpNativeStack(dump);
  traceStage("native-stack-done");

#ifndef _WIN32
  // Worker-thread stacks: hangs frequently live in a worker that never
  // reached a safepoint or is stuck in a native wait - the VM-thread stack
  // alone cannot show that. SIGUSR1 capture per worker, same as above.
  // Both worker containers must be walked: the primary spawn path is
  // pthread_create (mnPthreadWorkers_), mnThreads_ only holds the
  // std::thread fallback - filtering on mnThreads_ alone skipped the whole
  // section on every normally-started worker set.
  if (vm_ != nullptr && (!vm_->mnThreads_.empty() || !vm_->mnPthreadWorkers_.empty())) {
    dump += "\n=== Worker Thread Native Stacks ===\n";
    int wid = 1;
    for (auto &t : vm_->mnThreads_) {
      dump += "  -- worker " + std::to_string(wid) + " --\n";
      std::string tmp;
      if (!CaptureWorkerStack(t.native_handle(), tmp)) {
        dump += "  (signal handler did not fire; suspend-capture failed - thread may be in uninterruptible state)\n";
      } else {
        dump += tmp;
      }
      ++wid;
    }
    for (pthread_t h : vm_->mnPthreadWorkers_) {
      dump += "  -- worker " + std::to_string(wid) + " --\n";
      std::string tmp;
      if (!CaptureWorkerStack(h, tmp)) {
        dump += "  (signal handler did not fire; suspend-capture failed - thread may be in uninterruptible state)\n";
      } else {
        dump += tmp;
      }
      ++wid;
    }
  }
#endif

  dump += "Aborting. Set AL_VM_WATCHDOG=off to disable.\n";

  if (vm_ != nullptr) {
    char details[256];
    std::snprintf(details, sizeof(details), "{\"reason\":\"%s\",\"stalledSeconds\":%llu}", reason,
                  (unsigned long long)stalledSec);
    vm_->EmitEvent("watchdog_termination", details);
  }
  // Write dump to file (configured path, else the shared out-of-tree dump dir).
  traceStage("dump-write");
  std::string logPath = (vm_ != nullptr && !vm_->WatchdogDumpPath().empty())
                          ? WatchdogDumpWriteToPath(dump, vm_->WatchdogDumpPath())
                          : WatchdogDumpWrite(dump);
  traceStage("dump-write-done");

  // Print summary to stderr so it's visible in the terminal.
  // Raw fprintf, not lang::log: fires while the VM is hung -- the logger
  // mutex may be held by the stalled thread; abort() follows immediately.
  const char *logPathC = logPath.c_str();
  if (stallOverrideMs != 0) {
    std::fprintf(stderr,
                 "\n=== ALang Watchdog: Hang Detected ===\n"
                 "No coroutine progress for %llu seconds (quiescent blocking pump).\n"
                 "Full diagnostic dump written to: %s\n"
                 "Core dump (if enabled) will follow abort().\n"
                 "Set AL_VM_WATCHDOG=off to disable the watchdog.\n\n",
                 (unsigned long long)stalledSec, logPathC);
  } else {
    std::fprintf(stderr,
                 "\n=== ALang Watchdog: Hang Detected ===\n"
                 "No VM progress for %llu seconds.\n"
                 "Full diagnostic dump written to: %s\n"
                 "Core dump (if enabled) will follow abort().\n"
                 "Set AL_VM_WATCHDOG=off to disable the watchdog.\n\n",
                 (unsigned long long)stalledSec, logPathC);
  }

  // Also print the full dump to stderr for immediate visibility.
  std::fputs(dump.c_str(), stderr);
  std::fflush(stderr);

  // The managed child processes die with the run: abort() skips ~VM().
  if (vm_ != nullptr) {
    vm_->ReapManagedProcesses();
  }
#ifdef _WIN32
  // Suppress the Windows crash dialog (WER popup / "Debug, Abort, Retry") so
  // the abort is silent in CI and test runners. The dump is already written.
  // _set_error_mode(1) = _REPORT_TO_STDERR (avoids SDK macro name differences).
  _set_error_mode(1);
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
  std::abort();
}

}  // namespace vm
}  // namespace lang
