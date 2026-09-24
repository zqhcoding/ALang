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

#ifndef __VM_WATCHDOG_H__
#define __VM_WATCHDOG_H__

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

// Environment-variable driven hang-detection watchdog. Three modes:
// - off/0        : disabled
// - unset        : basic (default) - aborts when a registered timer's deadline
//                  is overdue by more than the timeout (a lost one-shot wakeup
//                  or a wedged event loop; the whole-coroutine freeze class)
// - on/1         : full - basic plus the legacy VM-thread heartbeat stall
//                  check (catches wedges with no pending timers, at the cost
//                  of false positives when the VM thread legitimately blocks
//                  in a native call for longer than the timeout)
// Timeout configurable via AL_VM_WATCHDOG_TIMEOUT (seconds, default 30). When
// triggered, the watchdog writes a full diagnostic dump to
// al_watchdog_dump.log (coroutine state, event-loop state, native C++ stack
// trace) and then calls abort() to produce a core dump.
class Watchdog {
 public:
  Watchdog() = default;
  ~Watchdog();

  // Start the watchdog thread. timeoutMs is the staleness threshold. vm is the
  // VM instance for state dumping (may be null in early init). After Start, the
  // caller should call Heartbeat() periodically from the VM thread.
  void Start(uint64_t timeoutMs, VM *vm);

  // Install the kill -USR2 external-dump signal handler without starting the
  // watchdog thread. MUST run for every VM (the SIGUSR2 default action is
  // process termination - an unhandled USR2 kills a plain `al` run). Idempotent.
  static void InstallDumpRequestSignalHandler();

  // Install the SIGURG async-preemption handler (POSIX). The handler flags
  // the signaled thread's own TLS word; the interpreter's slice-cadence check
  // consumes it and ends the running slice. Idempotent.
  static void InstallAsyncPreemptSignalHandler();

  // Stop the watchdog thread (joins). Safe to call even if never started.
  void Stop();

  // Update the heartbeat timestamp. Called from the VM thread at the top of
  // every RunCoroUntilDone iteration. Must be cheap: one atomic store.
  void Heartbeat();
  // Build a full diagnostic dump on demand (SIGUSR1 request) without
  // aborting; runs on the watchdog thread.
  void RequestDump();

  // True if Start() was called and the thread is running.
  bool IsActive() const { return active_.load(std::memory_order_relaxed); }

 private:
  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<bool> active_{false};
  std::atomic<uint64_t> lastProgressMs_{0};
  // Wakes the loop instantly from Stop(); the loop waits on this with a
  // capped timeout instead of sleeping, so the join in Stop() never waits
  // out a full poll increment.
  std::mutex wakeMutex_;
  std::condition_variable wakeCv_;
  uint64_t timeoutMs_{30000};
  VM *vm_{nullptr};

  // Async-preemption escalation: preemption rounds fired before the stall
  // escalates to the dump + abort. Reset whenever progress resumes.
  static constexpr int kMaxPreemptRounds = 4;
  int preemptRounds_{0};

  // VM thread identity for native stack capture.
#ifdef _WIN32
  void *vmThreadHandle_{nullptr};  // HANDLE, duplicated at Start
#else
  pthread_t vmThreadId_{};
#endif

  void WatchdogLoop();
  void DumpAndAbort(const char *reason, uint64_t staleTimerId, uint64_t staleDeadlineMs);
  void DumpCoroState(std::string &out);
  void DumpEventLoopState(std::string &out);
  void DumpNativeStack(std::string &out);
};

// Static one-time-read environment accessors (same pattern as EnableDummyRun).
// WatchdogEnabled(): the watchdog runs unless explicitly disabled (basic mode).
inline bool WatchdogEnabled() {
  static const bool enabled = [] {
    const char *v = std::getenv("AL_VM_WATCHDOG");
    return v == nullptr || !(std::string_view(v) == "off" || std::string_view(v) == "0");
  }();
  return enabled;
}

// WatchdogFull(): heartbeat-stall detection on top of the stale-timer check;
// only when explicitly opted in via AL_VM_WATCHDOG=on|1.
inline bool WatchdogFull() {
  static const bool full = [] {
    const char *v = std::getenv("AL_VM_WATCHDOG");
    return v != nullptr && (std::string_view(v) == "on" || std::string_view(v) == "1");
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

}  // namespace vm
}  // namespace lang

#endif  // __VM_WATCHDOG_H__
