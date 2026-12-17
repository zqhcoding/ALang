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

#ifndef __SIGNAL_REGISTRY_H__
#define __SIGNAL_REGISTRY_H__

#include "lang_module.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

// Highest signal number tracked by the registry. POSIX real-time signals may
// reach 64; standard signals stay well below this bound on every supported
// platform.
#define SIGNAL_MAX_NUM 64

// Synthetic SIGWINCH number on Windows: no CRT macro exists there, so the
// waitable table assigns 28 - the same number Linux uses - so
// signal.number("SIGWINCH") stays aligned across platforms.
constexpr int kSigwinchNumber = 28;

namespace alsignal {

// One parked WaitSignal call in coroutine context. Allocated per wait; the
// initial reference is the parked call's own ownership, transferred to the
// resume path or dropped by WaiterCleanup (abandon/shutdown). A rejected
// wake is re-posted through the completion hub; each in-flight post holds
// its own reference and re-checks `dead` before retrying, so a waiter freed
// by the resume/abandon path can never be pumped again.
struct SignalWaiter {
  LangModuleApi *api;
  void *heapFrame;  // HeapFrame of the parked coroutine
  int signum;
  bool timedOut;   // set by the timeout timer before waking
  bool completed;  // exactly-one-wake guard (signal delivery vs timer race)
  std::atomic<void *> timerHandle{nullptr};
  std::atomic<int> refs{1};       // parked-call ownership + in-flight pumps
  std::atomic<bool> dead{false};  // resume/abandon consumed the waiter
};

// Reference helpers for the cross-thread pump path (PostCompletion runs on
// a hub worker while the VM thread may resume or abandon the same waiter).
inline void SignalWaiterRetain(SignalWaiter *w) { w->refs.fetch_add(1, std::memory_order_acq_rel); }
inline void SignalWaiterRelease(SignalWaiter *w) {
  if (w->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
    delete w;
  }
}

// Per-process registry shared by the VM thread and the platform backend
// threads. pending/enabled/handlerInstalled are touched cross-thread as
// atomics; the waiter list is only mutated on the VM thread under mu.
class SignalRegistry {
 public:
  static SignalRegistry &Instance();

  std::atomic<bool> pending[SIGNAL_MAX_NUM + 1];
  std::atomic<bool> enabled[SIGNAL_MAX_NUM + 1];
  std::atomic<bool> handlerInstalled[SIGNAL_MAX_NUM + 1];

  std::mutex mu;
  std::condition_variable nonCoroCv;
  std::vector<SignalWaiter *> waiters;
};

// Start the platform backend (signal delivery thread). Idempotent; safe to
// call from the VM thread only. `api` carries the module API table (used on
// Windows to register the console window-resize hook; unused on POSIX).
// Returns false when the backend cannot start.
bool StartBackend(LangModuleApi *api);

// Install the OS-level handler for one signal so its events reach the
// backend. Idempotent per signal. Returns false on OS failure.
bool InstallHandler(int signum);

// Unblock one signal on the calling thread so kernel delivery can reach a
// thread running the installed handler. Called per enabled signal at
// enableSignals time; a blanket unblock at backend start would clobber the
// signal mask an embedding host installed. Returns false on OS failure.
bool UnblockSignalForDelivery(int signum);

// Entry point for backend threads when a raw signal event arrives. Returns
// true when the signal is enabled and the event was recorded for delivery,
// false when the event was dropped (disabled signal). Async-signal-safe on
// POSIX: the actual handler only writes to the self-pipe; this function runs
// on the watcher thread instead.
bool OnSignalArrived(int signum);

// Resolve a signal name. Accepts "SIGWINCH" and the bare "WINCH" form.
// Returns the signal number (> 0) or -1 when the name is unknown. *waitable
// is set to false for signals that cannot be waited on this platform
// (SIGKILL/SIGSTOP and the synchronous crash class on POSIX; everything
// outside the console ctrl set on Windows).
int LookupSignalName(const std::string &name, bool *waitable);

// Names of every signal waitable on the current platform, in table order.
std::vector<std::string> WaitableSignalNames();

}  // namespace alsignal

#endif  // __SIGNAL_REGISTRY_H__
