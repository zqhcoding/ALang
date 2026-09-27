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

CoroCompletionHub &CoroCompletionHub::Instance() {
  static CoroCompletionHub instance;
  return instance;
}

CoroCompletionHub::CoroCompletionHub() {}

CoroCompletionHub::~CoroCompletionHub() {}

void CoroCompletionHub::Initialize(void *api) {
  if (mode_ != kModeUninitialized) {
    return;
  }

  // Extract lang::EventLoop function pointers from the LangModuleApi struct
  if (api != nullptr) {
    auto *langApi = static_cast<LangModuleApi *>(api);
    if (langApi->GetEventLoop != nullptr && langApi->PostEventLoopCallback != nullptr) {
      getLoopFn_ = langApi->GetEventLoop;
      postCallbackFn_ = langApi->PostEventLoopCallback;
      addTimerFn_ = langApi->AddEventLoopTimer;
      delTimerFn_ = langApi->DelEventLoopTimer;
      stopLoopFn_ = langApi->StopEventLoop;
      isShuttingDownFn_ = langApi->IsVmShuttingDown;

      mode_ = kModeEventLoop;
      return;
    }
  }

  // lang::EventLoop not available — remain uninitialized (sync fallback)
  mode_ = kModeUninitialized;
}

void CoroCompletionHub::PostCompletion(void (*cb)(void *ctx), void *ctx) {
  if (mode_ == kModeEventLoop && postCallbackFn_ != nullptr && getLoopFn_ != nullptr) {
    // Teardown latch: once the VM began destruction the loop, the api struct,
    // and the unblock targets are gone or going away. Drop the post entirely.
    if (isShuttingDownFn_ != nullptr && isShuttingDownFn_(nullptr)) {
      return;
    }
    // Route completion through lang::EventLoop
    // The posted callback executes inside RunEventLoop. After it runs
    // (which calls CoroUnblock), we need to stop the loop so the blocking
    // pump returns to RunCoroUntilDone.
    // Wrap user callback: execute it, then stop the loop.
    struct WrapperCtx {
      void (*userCb)(void *);
      void *userCtx;
      void (*stopFn)(void *);
      void *loop;
    };
    auto *wc = new WrapperCtx{cb, ctx, stopLoopFn_, getLoopFn_()};
    postCallbackFn_(
      wc->loop,
      [](void *w) {
        auto *wc = static_cast<WrapperCtx *>(w);
        wc->userCb(wc->userCtx);
        wc->stopFn(wc->loop);
        delete wc;
      },
      wc);
    return;
  }

  // No mode available — call callback directly (synchronous fallback)
  if (cb != nullptr) {
    cb(ctx);
  }
}

void *CoroCompletionHub::AddTimer(uint32_t delayMs, void (*cb)(void *ctx), void *ctx) {
  if (mode_ == kModeEventLoop && addTimerFn_ != nullptr && getLoopFn_ != nullptr) {
    // lang::EventCallback signature: void (*)(void *ctx, int fd, uint32_t events)
    // The completion callback has signature: void (*)(void *ctx)
    // Cast is safe because the timer callback ignores fd and events parameters.
    auto timerCb = reinterpret_cast<void (*)(void *, int, uint32_t)>(cb);
    return addTimerFn_(getLoopFn_(), delayMs, timerCb, ctx);
  }
  return nullptr;
}

void CoroCompletionHub::DelTimer(void *handle) {
  if (mode_ == kModeEventLoop && delTimerFn_ != nullptr && getLoopFn_ != nullptr) {
    delTimerFn_(getLoopFn_(), handle);
  }
}
