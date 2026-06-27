/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#include "coro_completion.h"
#include "lang_module.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <sys/eventfd.h>
#include <unistd.h>

CoroCompletionHub &CoroCompletionHub::Instance() {
  static CoroCompletionHub instance;
  return instance;
}

CoroCompletionHub::CoroCompletionHub() {
}

CoroCompletionHub::~CoroCompletionHub() {
  if (eventFd_ >= 0) {
    close(eventFd_);
    eventFd_ = -1;
  }
}

void CoroCompletionHub::Initialize() {
  if (mode_ != kModeUninitialized) {
    return;
  }

  // Try to find net module symbols via dlsym
  getLoopFn_ = (void *(*)(void))dlsym(RTLD_DEFAULT, "NetHvGetLoop");
  postCallbackFn_ =
      (void (*)(void *, void (*)(void *), void *))dlsym(RTLD_DEFAULT, "NetHvPostCallback");

  if (getLoopFn_ != nullptr && postCallbackFn_ != nullptr) {
    // hloop mode — net module is loaded
    addTimerFn_ = (void *(*)(void *, uint32_t, void (*)(void *), void *, uint32_t))
        dlsym(RTLD_DEFAULT, "NetHvAddTimer");
    delTimerFn_ = (void (*)(void *))dlsym(RTLD_DEFAULT, "NetHvDelTimer");
    stopLoopFn_ = (void (*)(void *))dlsym(RTLD_DEFAULT, "NetHvStopLoop");
    mode_ = kModeHloop;
    return;
  }

  // Standalone mode — no net module loaded. Use eventfd + blocking pump.
  mode_ = kModeStandalone;
  eventFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  if (eventFd_ < 0) {
    // Fallback: eventfd creation failed — treat as uninitialized (sync fallback)
    mode_ = kModeUninitialized;
  }
}

void CoroCompletionHub::PostCompletion(void (*cb)(void *ctx), void *ctx) {
  if (mode_ == kModeHloop && postCallbackFn_ != nullptr && getLoopFn_ != nullptr) {
    // Route completion through net module's hloop
    // The callback will be executed inside the event loop, which drives CoroUnblock
    // and stops the loop so RunCoroUntilDone can resume scheduling.
    auto wrapper = new std::pair<void (*)(void *), void *>(cb, ctx);
    postCallbackFn_(getLoopFn_(), [](void *w) {
      auto *pair = static_cast<std::pair<void (*)(void *), void *> *>(w);
      pair->first(pair->second);
      delete pair;
    }, wrapper);
    // After callback fires, need to stop the loop so blocking pump returns
    if (stopLoopFn_ != nullptr) {
      stopLoopFn_(getLoopFn_());
    }
    return;
  }

  if (mode_ == kModeStandalone && eventFd_ >= 0) {
    {
      std::lock_guard<std::mutex> lock(completionMutex_);
      pendingCompletions_.push_back({cb, ctx});
    }
    // Signal eventfd to wake up the blocking pump
    uint64_t val = 1;
    write(eventFd_, &val, sizeof(val));
    return;
  }

  // No mode available — call callback directly (synchronous fallback)
  if (cb != nullptr) {
    cb(ctx);
  }
}

void *CoroCompletionHub::AddTimer(uint32_t delayMs, void (*cb)(void *ctx), void *ctx) {
  if (mode_ == kModeHloop && addTimerFn_ != nullptr && getLoopFn_ != nullptr) {
    return addTimerFn_(getLoopFn_(), delayMs, cb, ctx, 0);
  }
  return nullptr;
}

void CoroCompletionHub::DelTimer(void *handle) {
  if (mode_ == kModeHloop && delTimerFn_ != nullptr) {
    delTimerFn_(handle);
  }
}

void CoroCompletionHub::ProcessCompletions() {
  // Drain eventfd
  if (eventFd_ >= 0) {
    uint64_t val;
    while (read(eventFd_, &val, sizeof(val)) > 0) {
      // Keep draining
    }
  }

  // Execute all pending completions
  std::vector<std::pair<void (*)(void *), void *>> completions;
  {
    std::lock_guard<std::mutex> lock(completionMutex_);
    completions = std::move(pendingCompletions_);
    pendingCompletions_.clear();
  }

  for (auto &pair : completions) {
    if (pair.first != nullptr) {
      pair.first(pair.second);
    }
  }
}

void CoroCompletionHub::StandalonePumpFunc(void *hubPtr) {
  auto *hub = static_cast<CoroCompletionHub *>(hubPtr);

  // Block on eventfd read until a completion is posted
  uint64_t val;
  if (hub->eventFd_ >= 0) {
    // Clear the nonblock flag temporarily so read blocks
    int flags = fcntl(hub->eventFd_, F_GETFL);
    fcntl(hub->eventFd_, F_SETFL, flags & ~EFD_NONBLOCK);
    read(hub->eventFd_, &val, sizeof(val));
    fcntl(hub->eventFd_, F_SETFL, flags);  // Restore nonblock
  }

  hub->ProcessCompletions();
}

void CoroCompletionHub::RegisterStandalonePumpIfNeeded(void *api) {
  if (mode_ == kModeHloop) {
    // hloop mode: net module already registered a pump — no standalone pump needed
    return;
  }

  if (pumpRegistered_.exchange(true)) {
    // Already registered — avoid double registration
    return;
  }

  // api is LangModuleApi* — call RegisterBlockingPump via the struct
  auto *langApi = static_cast<struct LangModuleApi *>(api);
  langApi->RegisterBlockingPump(langApi, StandalonePumpFunc, this);
}
