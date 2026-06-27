/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#ifndef __CORO_COMPLETION_H__
#define __CORO_COMPLETION_H__

#include <stddef.h>

#ifdef __cplusplus

#include <atomic>
#include <functional>
#include <mutex>
#include <vector>

enum CoroCompletionMode { kModeUninitialized, kModeHloop, kModeStandalone };

class CoroCompletionHub {
 public:
  static CoroCompletionHub &Instance();

  // Detect mode: check if net module's hloop is available via dlsym
  void Initialize();

  CoroCompletionMode Mode() const { return mode_; }
  bool IsHloopMode() const { return mode_ == kModeHloop; }

  // Thread-safe: post a completion callback. Routes to hloop or standalone.
  void PostCompletion(void (*cb)(void *ctx), void *ctx);

  // hloop mode: add a timer (for time.sleep). Returns timer handle.
  void *AddTimer(uint32_t delayMs, void (*cb)(void *ctx), void *ctx);

  // Delete a previously added timer.
  void DelTimer(void *handle);

  // Register standalone blocking pump if no pump is registered yet.
  // api is the LangModuleApi struct pointer.
  void RegisterStandalonePumpIfNeeded(void *api);

  // Standalone blocking pump function — called by RunCoroUntilDone
  static void StandalonePumpFunc(void *ctx);

 private:
  CoroCompletionHub();
  ~CoroCompletionHub();

  void ProcessCompletions();

  CoroCompletionMode mode_{kModeUninitialized};

  // hloop mode: dlsym'd function pointers (set during Initialize)
  void *(*getLoopFn_)() = nullptr;
  void (*postCallbackFn_)(void *loop, void (*cb)(void *), void *) = nullptr;
  void *(*addTimerFn_)(void *loop, uint32_t, void (*)(void *), void *, uint32_t) = nullptr;
  void (*delTimerFn_)(void *) = nullptr;
  void (*stopLoopFn_)(void *) = nullptr;

  // standalone mode: eventfd for blocking pump wakeup + completion queue
  int eventFd_{-1};
  std::vector<std::pair<void (*)(void *), void *>> pendingCompletions_;
  std::mutex completionMutex_;
  std::atomic<bool> pumpRegistered_{false};
};

#endif  // __cplusplus

#endif  // __CORO_COMPLETION_H__
