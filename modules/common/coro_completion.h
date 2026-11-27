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

#ifndef __CORO_COMPLETION_H__
#define __CORO_COMPLETION_H__

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus

#include <atomic>
#include <mutex>

struct LangModuleApi;

enum CoroCompletionMode { kModeUninitialized, kModeEventLoop };

class CoroCompletionHub {
 public:
  static CoroCompletionHub &Instance();

  // Initialize with the LangModuleApi struct from the VM.
  // Sets the event-loop function pointers directly from the api struct (no dlsym needed).
  void Initialize(void *api = nullptr);

  CoroCompletionMode Mode() const { return mode_.load(std::memory_order_acquire); }
  bool IsEventLoopMode() const { return Mode() == kModeEventLoop; }

  // Thread-safe: post a completion callback via the VM event loop
  void PostCompletion(void (*cb)(void *ctx), void *ctx);

  // Add a one-shot timer via the VM event loop. Returns timer handle (void*).
  void *AddTimer(uint32_t delayMs, void (*cb)(void *ctx), void *ctx);

  // Delete a previously added timer.
  void DelTimer(void *handle);

  // Blocking-pool completion probe (quiescent-pump exemption).
  // Submit/FinishPair bracket every work item whose completion is posted
  // back by a background thread only AFTER it finishes: while items are
  // in flight, a self-rearming probe timer stays armed on the event loop,
  // so the blocking pump entry counts as "wakeups armed" and the watchdog
  // quiescent check does not fire on a legitimate pool-backed wait.
  void NotePoolWorkSubmitted();
  void NotePoolWorkFinished();

 private:
  CoroCompletionHub();
  ~CoroCompletionHub();

  void ArmPoolProbeLocked();
  static void PoolProbeFired(void *ctx, int, uint32_t);

  // Lazy-init state. Readers use acquire loads; Initialize publishes the
  // function pointers with a release store of kModeEventLoop, so no reader
  // can observe the event-loop mode through half-written pointers.
  std::atomic<CoroCompletionMode> mode_{kModeUninitialized};
  std::mutex initMutex_;

  // Event loop function pointers (set from LangModuleApi during Initialize;
  // the loop itself is the VM default, so no loop handle is passed around)
  void (*postCallbackFn_)(void (*callback)(void *), void *ctx) = nullptr;
  void *(*addTimerFn_)(uint32_t delayMs, void (*cb)(void *ctx, int, uint32_t), void *ctx) = nullptr;
  void (*delTimerFn_)(void *handle) = nullptr;
  void (*stopLoopFn_)(void) = nullptr;
  bool (*isShuttingDownFn_)(LangModuleApi *api) = nullptr;

  // Pool completion probe state (see NotePoolWorkSubmitted).
  std::mutex poolProbeMutex_;
  int poolInFlight_{0};
  void *poolProbeTimer_{nullptr};
};

#endif  // __cplusplus

#endif  // __CORO_COMPLETION_H__
