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

#ifndef __VM_SYSMON_H__
#define __VM_SYSMON_H__

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <thread>

#ifndef _WIN32
#include <pthread.h>
#endif

namespace lang {
namespace vm {

class VM;

// The coroutine runtime's service thread (a design cousin of Go's sysmon).
// The thread ALWAYS starts with the VM and every 500us polls the registered
// executors:
// - targeted preemption: a slice live past AL_CO_PREEMPT_MS (default 2ms;
//   AL_CO_SCHED_STRESS lowers it to 100us as a preemption-storm amplifier)
//   gets a SIGURG on its own thread, ending the slice at its next cadence
//   check / JIT back-edge tick. Short slices get zero signals. Per-slice
//   preemption is unlimited - a long native call keeps being signaled but is
//   never aborted (defer-to-completion).
// - retake: an executor whose dispatch tick is frozen across polls while a
//   slice is live (parked inside a native call) for more than
//   AL_CO_RETAKE_MS (default 100ms) has its local queue flushed to the
//   global queue, so its stranded coros stay schedulable.
// - GC nudge: a pending safepoint request that has not been reached within
//   5ms triggers a preemption broadcast, bounding GC latency now that slices
//   carry no instruction budget.
// Riding on the same thread at a 500ms cadence is the classic watchdog
// hang-abort feature (AL_VM_WATCHDOG), with three checks:
// - stale timer    : a registered one-shot timer's deadline is overdue by
//                    more than the timeout (lost one-shot wakeup or wedged
//                    event loop, the whole-coroutine freeze class)
// - heartbeat stall: the VM thread stopped iterating RunCoroUntilDone (a
//                    wedge with no pending timers; skipped while the VM
//                    thread is inside a blocking pump, where an armed
//                    watcher legitimately parks the loop indefinitely)
// - quiescent pump : the VM thread entered the blocking pump with nothing
//                    runnable and nothing armed, and that state held for the
//                    whole timeout (lost wakeup downstream of a fired timer,
//                    or an app-level deadlock; invisible to both checks
//                    above because the parallel kick timer re-feeds the
//                    heartbeat and leaves no stale timer behind)
// Timeout configurable via AL_VM_WATCHDOG_TIMEOUT (seconds, default 30). When
// triggered, the sysmon writes a full diagnostic dump to
// <dump dir>/al_watchdog_dump_<pid>.log (coroutine state, event-loop state,
// native C++ stack trace; the dir is the shared crash-dump contract -
// AL_CRASH_DUMP_DIR verbatim, else <temp>/alang_crash) and then calls
// abort() to produce a core dump.
class SysMon {
 public:
  SysMon() = default;
  ~SysMon();

  // Start the sysmon thread. timeoutMs is the hang-abort staleness threshold
  // (watchdog feature). vm is the VM instance for state dumping (may be null
  // in early init). After Start, the caller should call Heartbeat()
  // periodically from the VM thread.
  void Start(uint64_t timeoutMs, VM *vm);

  // Install the kill -USR2 external-dump signal handler without starting the
  // sysmon thread. MUST run for every VM (the SIGUSR2 default action is
  // process termination - an unhandled USR2 kills a plain `al` run). Idempotent.
  static void InstallDumpRequestSignalHandler();

  // Install the SIGURG async-preemption handler (POSIX). The handler flags
  // the signaled thread's own TLS word; the interpreter's slice-cadence check
  // consumes it and ends the running slice. Idempotent.
  static void InstallAsyncPreemptSignalHandler();

  // Stop the sysmon thread (joins). Safe to call even if never started.
  void Stop();

  // Update the heartbeat timestamp. Called from the VM thread at the top of
  // every RunCoroUntilDone iteration. Must be cheap: one atomic store.
  void Heartbeat();
  // Quiescent-pump tracking, fed by the VM thread around each blocking
  // event-loop pump entry. PumpEntry(true) starts a streak clock that only
  // a non-quiescent entry or NoteProgress resets: the parallel kick-timer
  // cycle re-enters the pump every 25ms, so entry/exit pairs must PRESERVE
  // the clock and the streak spans the whole "pump entered with nothing
  // able to make progress" window, not a single entry.
  void PumpEntry(bool quiescent);
  void PumpExit();
  // Real coroutine progress: clears the quiescent streak. Fed from two
  // places - a coordinator round that ran instructions, and every dispatched
  // slice in RunCoroSlice (any runner, workers included: the parallel wait
  // pump parks the coordinator while the waited targets run on workers, so
  // worker slices are the only progress marker in that window). Deliberately
  // separate from Heartbeat(), which the kick-timer cycle refreshes without
  // any coroutine having run.
  void NoteProgress();
  // Build a full diagnostic dump on demand (SIGUSR1 request) without
  // aborting; runs on the sysmon thread.
  void RequestDump();

  // Hard wall-clock run budget (--timeout-ms + --timeout-hard / the --agent
  // bundle): expire via the watchdog terminal so even a hot loop or a long
  // native call cannot outrun the deadline. Runs on the sysmon thread.
  void AbortRunBudgetExpired() { DumpAndAbort("run wall-clock budget exhausted (--timeout-ms, hard)", 0, 0); }

  // Per-executor forensics for the dump's Worker Phases section: native
  // wait depth, running coroutine identity, worker-busy census. Static so
  // both the abort dump and the on-demand dump share one implementation.
  static void AppendExecDiagnostics(VM *vm, std::string &out);

  // True if Start() was called and the thread is running.
  bool IsActive() const { return active_.load(std::memory_order_relaxed); }

 private:
  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<bool> active_{false};
  std::atomic<uint64_t> lastProgressMs_{0};
  // Quiescent-pump streak start in ms (0 = no streak). See PumpEntry().
  std::atomic<uint64_t> quiescentSinceMs_{0};
  // True while the VM thread is inside a blocking pump entry: gates the
  // heartbeat-stall check (an armed watcher legitimately parks the pump
  // without any loop-top heartbeat refresh for its whole duration).
  std::atomic<bool> pumpEntered_{false};
  // Wakes the loop instantly from Stop(); the loop waits on this with a
  // capped timeout instead of sleeping, so the join in Stop() never waits
  // out a full poll interval.
  std::mutex wakeMutex_;
  std::condition_variable wakeCv_;
  uint64_t timeoutMs_{30000};
  VM *vm_{nullptr};

  // Async-preemption escalation: preemption rounds fired before the stall
  // escalates to the dump + abort. Reset whenever progress resumes.
  static constexpr int kMaxPreemptRounds = 4;
  int preemptRounds_{0};

  // Heartbeat budget for an in-flight GC collect: the sweep runs on the VM
  // thread (the last executor to arrive collects), so the heartbeat is
  // stale by design and SIGURG cannot interrupt the sweep's C++ region.
  // While collectInFlight_ is set, the escalation keys on the collector's
  // progress counter instead of the heartbeat: a collect whose counter
  // advances is held indefinitely (it is finishing, just slow), a counter
  // frozen for this long aborts as a wedged collector.
  static constexpr uint64_t kCollectWatchdogMs = 120000;
  // One-shot: the base timeout crossed while a collect is in flight.
  bool collectStallNoted_{false};
  // Sysmon-thread-only collect progress tracking (progressive hold).
  uint64_t lastCollectProgress_{0};
  uint64_t collectStallSinceMs_{0};

  // Registered native wait on the VM thread (the wait-point protocol): the
  // heartbeat-stall escalation holds for the whole residence (a blocking
  // module call may legitimately outlive the base budget - a modal dialog,
  // a query wait). The clock anchors the residence notice, re-armed every
  // kNativeWaitHoldRenoticeMs so a wedged filler stays visible; 0 = no
  // hold in effect.
  static constexpr uint64_t kNativeWaitHoldRenoticeMs = 30000;
  uint64_t nativeWaitHoldSinceMs_{0};

  // GC-nudge probe: when the pending safepoint request was first observed
  // (0 = none pending), when the last preemption broadcast fired (20ms
  // cadence while pending), and when the last wedge warning went out
  // (1/s rate limit once a request stays unreached past 1s).
  int64_t gcPendingSinceUs_{0};
  int64_t gcNudgeLastUs_{0};
  int64_t gcWarnLastUs_{0};

  // VM thread identity for native stack capture.
#ifdef _WIN32
  void *vmThreadHandle_{nullptr};   // HANDLE, duplicated at Start
  unsigned long vmWinThreadId_{0};  // Win32 thread id, captured at Start
#else
  pthread_t vmThreadId_{};
#endif

  // The observation pass (every poll): targeted preemption of overlong
  // slices, retake of local queues stranded by long native calls, and the
  // GC-safepoint nudge. POSIX only for the signal targets; the retake scan
  // is platform-neutral.
  void SysmonPoll();

  void SysmonLoop();
  // The classic hang-abort checks (stale timer, quiescent pump, heartbeat
  // stall), run at their own 500ms real-time cadence from SysmonLoop.
  void RunHangChecks();
  // stallOverrideMs: when nonzero, replaces the heartbeat-derived stall age
  // in the report - the quiescent-pump abort passes the quiescent streak,
  // because the parallel kick-timer cycle keeps the heartbeat fresh while no
  // coroutine has run for the whole timeout.
  void DumpAndAbort(const char *reason, uint64_t staleTimerId, uint64_t staleDeadlineMs, uint64_t stallOverrideMs = 0);
  void DumpCoroState(std::string &out);
  void DumpEventLoopState(std::string &out);
  void DumpNativeStack(std::string &out);
};

// Static one-time-read environment accessors (same pattern as EnableDummyRun).
// WatchdogEnabled(): the hang-abort checks run unless explicitly disabled
// (basic mode). The sysmon polling itself is independent of this knob - it is
// the slice fair-share authority and must not be disableable by accident;
// AL_CO_PREEMPT_MS=0 is the explicit escape hatch for that.
inline bool WatchdogEnabled() {
  static const bool enabled = [] {
    const char *v = std::getenv("AL_VM_WATCHDOG");
    return v == nullptr || !(std::string_view(v) == "off" || std::string_view(v) == "0");
  }();
  return enabled;
}

// WatchdogFull(): heartbeat-stall detection on top of the stale-timer check.
// On by default: a wedged event loop or a lost one-shot wakeup parks every
// coroutine in native waits with no slice to preempt, which the stale-timer
// check alone can miss. The heartbeat also goes stale when the VM thread is
// legitimately blocked in one long native call, so WatchdogTimeoutSec()
// (default 30s) must exceed any legitimate blocking call; opt out via
// AL_VM_WATCHDOG=off|0 (on Windows escalation is immediate dump + abort,
// there is no signal-based preemption).
inline bool WatchdogFull() {
  static const bool full = [] {
    const char *v = std::getenv("AL_VM_WATCHDOG");
    return v == nullptr || !(std::string_view(v) == "off" || std::string_view(v) == "0");
  }();
  return full;
}

inline uint64_t WatchdogTimeoutSec() {
  static const uint64_t sec = [] {
    const char *v = std::getenv("AL_VM_WATCHDOG_TIMEOUT");
    uint64_t s = (v != nullptr) ? std::strtoull(v, nullptr, 10) : 30;
    if (s == 0) {
      s = 30;
    }
    return s;
  }();
  return sec;
}

// SysmonPreemptUs(): targeted-preemption threshold for a live slice, in
// microseconds. Default 2ms (AL_CO_PREEMPT_MS in whole milliseconds, 0 = the
// whole sysmon observation pass off - debug escape hatch); AL_CO_SCHED_STRESS
// forces 100us as a preemption-storm amplifier.
inline uint64_t SysmonPreemptUs() {
  static const uint64_t us = [] {
    const char *stress = std::getenv("AL_CO_SCHED_STRESS");
    if (stress != nullptr && std::string_view(stress) == "on") {
      return uint64_t{100};
    }
    const char *v = std::getenv("AL_CO_PREEMPT_MS");
    uint64_t ms = (v != nullptr) ? std::strtoull(v, nullptr, 10) : 2;
    return ms * 1000;
  }();
  return us;
}

// SysmonRetakeUs(): how long an executor's dispatch tick may stay frozen
// across polls (slice live, parked inside a native call) before its local
// queue is flushed to the global queue. Default 100ms (AL_CO_RETAKE_MS).
inline uint64_t SysmonRetakeUs() {
  static const uint64_t us = [] {
    const char *v = std::getenv("AL_CO_RETAKE_MS");
    uint64_t ms = (v != nullptr) ? std::strtoull(v, nullptr, 10) : 100;
    return ms * 1000;
  }();
  return us;
}

}  // namespace vm
}  // namespace lang

#endif  // __VM_SYSMON_H__
