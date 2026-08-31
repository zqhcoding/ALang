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

// Environment-variable driven hang-detection watchdog. Opt-in via
// AL_VM_WATCHDOG=on; timeout configurable via AL_VM_WATCHDOG_TIMEOUT (seconds,
// default 30). When enabled, a dedicated thread monitors a heartbeat updated
// by the VM thread on every scheduler iteration. If the heartbeat goes stale
// beyond the timeout, the watchdog writes a full diagnostic dump to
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

  // Stop the watchdog thread (joins). Safe to call even if never started.
  void Stop();

  // Update the heartbeat timestamp. Called from the VM thread at the top of
  // every RunCoroUntilDone iteration. Must be cheap: one atomic store.
  void Heartbeat();

  // True if Start() was called and the thread is running.
  bool IsActive() const { return active_.load(std::memory_order_relaxed); }

 private:
  std::thread thread_;
  std::atomic<bool> running_{false};
  std::atomic<bool> active_{false};
  std::atomic<uint64_t> lastProgressMs_{0};
  uint64_t timeoutMs_{30000};
  VM *vm_{nullptr};

  // VM thread identity for native stack capture.
#ifdef _WIN32
  void *vmThreadHandle_{nullptr};  // HANDLE, duplicated at Start
#else
  pthread_t vmThreadId_{};
#endif

  void WatchdogLoop();
  void DumpAndAbort();
  void DumpCoroState(std::string &out);
  void DumpEventLoopState(std::string &out);
  void DumpNativeStack(std::string &out);
};

// Static one-time-read environment accessors (same pattern as EnableDummyRun).
inline bool WatchdogEnabled() {
  static const bool enabled = [] {
    const char *v = std::getenv("AL_VM_WATCHDOG");
    return v != nullptr && (std::string_view(v) == "on" || std::string_view(v) == "1");
  }();
  return enabled;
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
