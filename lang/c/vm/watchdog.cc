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

#include "watchdog.h"
#include "vm.h"
#include "event_loop.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <mutex>
#include <sstream>

#ifndef _WIN32
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>
#else
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif

namespace lang {
namespace vm {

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

static void WatchdogSignalHandler(int sig) {
  (void)sig;
  if (g_dumpRequested.load(std::memory_order_acquire)) {
    // Dump request (kill -USR2): the watchdog thread reacts, the interrupted
    // thread does nothing signal-unsafe here.
    return;
  }
  // backtrace() is listed as async-signal-safe by glibc; this is the standard
  // pattern for capturing a thread's stack from a signal handler.
  g_capturedStack.count = backtrace(g_capturedStack.frames, CapturedStack::kMaxFrames);
  g_capturedStack.ready.store(true, std::memory_order_release);
}

// External on-demand dump trigger: kill -USR2 <pid> raises the flag and the
// watchdog loop builds the state dump on its next poll (never in signal
// context). SIGUSR1 is reserved for the internal per-thread stack capture -
// that handler cannot distinguish an external kill from an internal capture
// request, so the dump request rides on its own signal.
static void WatchdogDumpRequestHandler(int sig) {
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

void Watchdog::InstallAsyncPreemptSignalHandler() {
#ifndef _WIN32
  struct sigaction saPreempt;
  std::memset(&saPreempt, 0, sizeof(saPreempt));
  saPreempt.sa_handler = AsyncPreemptSignalHandler;
  sigemptyset(&saPreempt.sa_mask);
  saPreempt.sa_flags = SA_RESTART;
  sigaction(SIGURG, &saPreempt, nullptr);
#endif
}
#endif

// Ask one thread for its native stack via SIGUSR1 and render it. Not
// signal-safe itself - this runs on the watchdog thread while the target
// handles the signal.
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

Watchdog::~Watchdog() { Stop(); }

// Install the external dump trigger (kill -USR2 <pid>) UNCONDITIONALLY, at
// VM init - not only when the watchdog thread is enabled. The default action
// for SIGUSR2 is process termination, so an unhandled USR2 would kill a
// plain `al` run; with the handler installed and the watchdog off, the flag
// simply stays unconsumed and nothing happens.
void Watchdog::InstallDumpRequestSignalHandler() {
#ifndef _WIN32
  struct sigaction saDump;
  std::memset(&saDump, 0, sizeof(saDump));
  saDump.sa_handler = WatchdogDumpRequestHandler;
  sigemptyset(&saDump.sa_mask);
  saDump.sa_flags = SA_RESTART;
  sigaction(SIGUSR2, &saDump, nullptr);
#endif
}

void Watchdog::Start(uint64_t timeoutMs, VM *vm) {
  timeoutMs_ = timeoutMs;
  vm_ = vm;

#ifdef _WIN32
  // Duplicate the current thread handle so the watchdog thread can suspend
  // it for StackWalk64. The pseudo-handle from GetCurrentThread() is only
  // valid in the calling thread.
  HANDLE hSelf = GetCurrentThread();
  DuplicateHandle(GetCurrentProcess(), hSelf, GetCurrentProcess(), &vmThreadHandle_,
                  THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, 0);
#else
  vmThreadId_ = pthread_self();

  // Install SIGUSR1 handler for native stack capture.
  struct sigaction sa;
  std::memset(&sa, 0, sizeof(sa));
  sa.sa_handler = WatchdogSignalHandler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = SA_RESTART;
  sigaction(SIGUSR1, &sa, nullptr);

  InstallDumpRequestSignalHandler();
#endif

  auto now = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  lastProgressMs_.store(now, std::memory_order_relaxed);

  running_.store(true, std::memory_order_relaxed);
  active_.store(true, std::memory_order_relaxed);
  thread_ = std::thread(&Watchdog::WatchdogLoop, this);
}

void Watchdog::Stop() {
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

void Watchdog::Heartbeat() {
  if (!active_.load(std::memory_order_relaxed)) {
    return;
  }
  auto now = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  lastProgressMs_.store(now, std::memory_order_relaxed);
}

void Watchdog::WatchdogLoop() {
  // Poll cadence must be independent of timeoutMs_: with the default 30s
  // timeout, timeoutMs/10 would be a 3-second sleep, and Stop()'s join would
  // then block every process exit for up to that long before the flag check.
  // The loop waits on a condition variable with a capped 50ms timeout, so
  // Stop()'s notify wakes it immediately while the stale-timer scan (stale
  // threshold = timeoutMs_) still runs every 500ms.
  constexpr int kPollIncrementMs = 50;
  while (running_.load(std::memory_order_relaxed)) {
    // Sleep in small increments so Stop() is responsive.
    for (int i = 0; i < 10 && running_.load(std::memory_order_relaxed); ++i) {
      std::unique_lock<std::mutex> lock(wakeMutex_);
      wakeCv_.wait_for(lock, std::chrono::milliseconds(kPollIncrementMs),
                       [this] { return !running_.load(std::memory_order_relaxed); });
    }
    if (!running_.load(std::memory_order_relaxed)) {
      break;
    }

    // On-demand diagnostic dump: kill -USR2 <pid> makes the signal handler
    // raise g_dumpRequested; the watchdog thread builds the state dump here
    // (never in the signal handler) and writes it without aborting.
    if (g_dumpRequested.exchange(false, std::memory_order_acq_rel)) {
      RequestDump();
    }

    // Primary trigger (all modes): a registered timer whose deadline is
    // overdue by more than the timeout. One-shot timers fire exactly once, so
    // a long-overdue deadline means the wakeup was lost or the event loop can
    // no longer dispatch - either way the VM cannot make progress and only a
    // diagnostic dump + abort helps. Immune to false positives from
    // legitimately long native work: a pending timer that has not fired yet
    // is not overdue by definition.
    uint64_t staleId = 0;
    uint64_t staleDeadline = 0;
    if (vm_ != nullptr && vm_->eventLoop_ != nullptr &&
        lang::HasStaleTimer(vm_->eventLoop_, timeoutMs_, &staleId, &staleDeadline)) {
      DumpAndAbort("stale timer (one-shot wakeup lost or event loop wedged)", staleId, staleDeadline);
      return;
    }

    // Secondary trigger (full mode only): the VM-thread heartbeat went stale,
    // meaning RunCoroUntilDone has not iterated. This also fires when the VM
    // thread is legitimately blocked in a long native call, hence opt-in.
    if (WatchdogFull()) {
      auto now = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
      uint64_t last = lastProgressMs_.load(std::memory_order_relaxed);

      if (now > last && (now - last) > timeoutMs_) {
        // Async preemption first: signal every runner (SIGURG -> TLS flag).
        // An interpreted slice ends at its cadence check and a compiled
        // trace at its back-edge, so a scheduler-visible wedge recovers and
        // the heartbeat resumes; only a wedge that survives this many
        // preemption rounds (a native call that cannot be interrupted, or
        // something truly lost) escalates to the dump + abort. POSIX only:
        // without signals there is no preemption path, so escalate directly.
        bool preempted = false;
#ifndef _WIN32
        if (preemptRounds_ < kMaxPreemptRounds) {
          ++preemptRounds_;
          preempted = true;
          LOG_W << "watchdog: stall detected (" << (now - last) << " ms without progress) -> async preempt round "
                << preemptRounds_;
          vm_->SignalAllWorkersPreempt();
        }
#endif
        if (!preempted) {
          DumpAndAbort("VM thread heartbeat stall", 0, 0);
          return;  // abort() should not return, but just in case
        }
      } else {
        // Progress resumed: the preemption worked (or the stall cleared).
        preemptRounds_ = 0;
      }
    }
  }
}

static const char *CoroStateStr(CoroState s) {
  switch (s) {
    case CORO_READY:
      return "READY";
    case CORO_RUNNING:
      return "RUNNING";
    case CORO_SUSPENDED:
      return "SUSPENDED";
    case CORO_WAITING:
      return "WAITING";
    case CORO_DONE:
      return "DONE";
  }
  return "?";
}

void Watchdog::DumpCoroState(std::string &out) {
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
    std::snprintf(stateBuf, sizeof(stateBuf), "  State: %s  retryPc: %zu  coroNativeContext: %p%s\n",
                  CoroStateStr(hf->state), hf->retryPc, hf->coroNativeContext,
                  hf->coroNativeContext != nullptr ? " (blocked in native module)" : "");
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
}

void Watchdog::DumpEventLoopState(std::string &out) {
  if (vm_ == nullptr) {
    out += "  (VM not initialized)\n";
    return;
  }
  out += lang::DumpEventLoopState(vm_->eventLoop_);
}

// On-demand diagnostic dump (kill -USR1 <pid>): builds the same state the
// hang path dumps and writes it to al_watchdog_dump.log WITHOUT aborting.
// Runs on the watchdog thread - the VM keeps running.
void Watchdog::RequestDump() {
  if (!active_.load(std::memory_order_relaxed)) {
    return;
  }
  std::string dump;
  dump += "=== ALang Diagnostic Dump (SIGUSR1 request) ===\n";
  DumpCoroState(dump);
  dump += "\n=== Worker Phases ===\n";
  if (vm_ != nullptr && vm_->sched_ != nullptr) {
    std::lock_guard<std::mutex> lock(vm_->sched_->phaseMutex_);
    int wid = 1;
    for (auto *ph : vm_->sched_->workerPhase_) {
      int v = ph != nullptr ? ph->load(std::memory_order_relaxed) : -1;
      const char *name = v == 0 ? "idle-pop-wait" : v == 4 ? "running-slice" : "other";
      dump += "  worker " + std::to_string(wid) + ": phase " + std::to_string(v) + " (" + name + ")\n";
      ++wid;
    }
    dump += "  gcRequested=" + std::to_string((int)vm_->sched_->gcRequested) +
            " collecting=" + std::to_string((int)vm_->sched_->collecting) +
            " safepointCount=" + std::to_string(vm_->sched_->safepointCount) +
            " idleCount=" + std::to_string(vm_->sched_->idleCount) +
            " totalWorkers=" + std::to_string(vm_->sched_->totalWorkers) + "\n";
  }
  dump += "\n";
  DumpNativeStack(dump);
#ifndef _WIN32
  if (vm_ != nullptr && !vm_->mnThreads_.empty()) {
    dump += "\n=== Worker Thread Native Stacks ===\n";
    int wid = 1;
    for (auto &t : vm_->mnThreads_) {
      dump += "  -- worker " + std::to_string(wid) + " --\n";
      std::string tmp;
      if (!CaptureThreadStack(t.native_handle(), tmp)) {
        dump += "  (signal handler did not fire)\n";
      } else {
        dump += tmp;
      }
      ++wid;
    }
  }
#endif
  FILE *f = std::fopen("al_watchdog_dump.log", "w");
  if (f != nullptr) {
    std::fputs(dump.c_str(), f);
    std::fflush(f);
    std::fclose(f);
  }
}

void Watchdog::DumpNativeStack(std::string &out) {
  out += "=== VM Thread Native Stack ===\n";

#ifndef _WIN32
  if (!CaptureThreadStack(vmThreadId_, out)) {
    out += "  (signal handler did not fire - thread may be in uninterruptible state)\n";
    return;
  }
#else
  // Windows: suspend the VM thread, walk its stack with StackWalk64, resume.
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

void Watchdog::DumpAndAbort(const char *reason, uint64_t staleTimerId, uint64_t staleDeadlineMs) {
  // Prevent double-dump from re-entry.
  static std::atomic<bool> dumping{false};
  if (dumping.exchange(true)) {
    return;
  }

  auto now = static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
  uint64_t last = lastProgressMs_.load(std::memory_order_relaxed);
  uint64_t stalledSec = (now - last) / 1000;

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
  } else {
    std::snprintf(hdr, sizeof(hdr),
                  "Reason: %s\nNo VM progress for %llu seconds (last heartbeat: %llu ms, now: %llu ms)\n\n", reason,
                  (unsigned long long)stalledSec, (unsigned long long)last, (unsigned long long)now);
  }
  dump += hdr;

  dump += "=== Coroutine State ===\n";
  DumpCoroState(dump);
  dump += "\n";

  // Worker phase tags: which loop section each worker is parked in.
  if (vm_ != nullptr && vm_->sched_ != nullptr) {
    dump += "=== Worker Phases ===\n";
    std::lock_guard<std::mutex> lock(vm_->sched_->phaseMutex_);
    int wid = 1;
    for (auto *ph : vm_->sched_->workerPhase_) {
      int v = ph != nullptr ? ph->load(std::memory_order_relaxed) : -1;
      const char *name = v == 0 ? "idle-pop-wait" : v == 4 ? "running-slice" : "other";
      dump += "  worker " + std::to_string(wid) + ": phase " + std::to_string(v) + " (" + name + ")\n";
      ++wid;
    }
    dump += "  gcRequested=" + std::to_string((int)vm_->sched_->gcRequested) +
            " collecting=" + std::to_string((int)vm_->sched_->collecting) +
            " safepointCount=" + std::to_string(vm_->sched_->safepointCount) +
            " idleCount=" + std::to_string(vm_->sched_->idleCount) +
            " totalWorkers=" + std::to_string(vm_->sched_->totalWorkers) +
            " collects=" + std::to_string(vm_->sched_->collectCount_.load()) +
            " inFlight=" + std::to_string(vm_->sched_->collectInFlight_.load());
    if (vm_->sched_->collectInFlight_.load()) {
      int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count();
      dump += " curMs=" + std::to_string(nowMs - vm_->sched_->collectStartMs_.load());
    }
    dump += "\n";
  }

  dump += "=== Event Loop State ===\n";
  DumpEventLoopState(dump);
  dump += "\n";

  DumpNativeStack(dump);

#ifndef _WIN32
  // Worker-thread stacks: hangs frequently live in a worker that never
  // reached a safepoint or is stuck in a native wait - the VM-thread stack
  // alone cannot show that. SIGUSR1 capture per worker, same as above.
  if (vm_ != nullptr && !vm_->mnThreads_.empty()) {
    dump += "\n=== Worker Thread Native Stacks ===\n";
    int wid = 1;
    for (auto &t : vm_->mnThreads_) {
      dump += "  -- worker " + std::to_string(wid) + " --\n";
      std::string tmp;
      if (!CaptureThreadStack(t.native_handle(), tmp)) {
        dump += "  (signal handler did not fire - thread may be in uninterruptible state)\n";
      } else {
        dump += tmp;
      }
      ++wid;
    }
  }
#endif

  dump += "Aborting. Set AL_VM_WATCHDOG=off to disable.\n";

  // Write dump to file.
  const char *logPath = "al_watchdog_dump.log";
  FILE *f = std::fopen(logPath, "w");
  if (f != nullptr) {
    std::fputs(dump.c_str(), f);
    std::fflush(f);
    std::fclose(f);
  }

  // Print summary to stderr so it's visible in the terminal.
  // Raw fprintf, not lang::log: fires while the VM is hung -- the logger
  // mutex may be held by the stalled thread; abort() follows immediately.
  std::fprintf(stderr,
               "\n=== ALang Watchdog: Hang Detected ===\n"
               "No VM progress for %llu seconds.\n"
               "Full diagnostic dump written to: %s\n"
               "Core dump (if enabled) will follow abort().\n"
               "Set AL_VM_WATCHDOG=off to disable the watchdog.\n\n",
               (unsigned long long)stalledSec, logPath);

  // Also print the full dump to stderr for immediate visibility.
  std::fputs(dump.c_str(), stderr);
  std::fflush(stderr);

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
