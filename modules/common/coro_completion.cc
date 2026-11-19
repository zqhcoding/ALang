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
  // Fast path: already initialized (acquire pairs with the release store
  // below, making the function-pointer writes visible to every reader).
  if (mode_.load(std::memory_order_acquire) != kModeUninitialized) {
    return;
  }

  std::lock_guard<std::mutex> lock(initMutex_);
  if (mode_.load(std::memory_order_relaxed) != kModeUninitialized) {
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

      // Publish the pointers before announcing the event-loop mode.
      mode_.store(kModeEventLoop, std::memory_order_release);
      return;
    }
  }

  // lang::EventLoop not available - remain uninitialized (sync fallback);
  // the next caller with a usable api retries the same window.
}

void CoroCompletionHub::PostCompletion(void (*cb)(void *ctx), void *ctx) {
  if (IsEventLoopMode() && postCallbackFn_ != nullptr && getLoopFn_ != nullptr) {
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

  // No mode available - call callback directly (synchronous fallback)
  if (cb != nullptr) {
    cb(ctx);
  }
}

void *CoroCompletionHub::AddTimer(uint32_t delayMs, void (*cb)(void *ctx), void *ctx) {
  if (IsEventLoopMode() && addTimerFn_ != nullptr && getLoopFn_ != nullptr) {
    // lang::EventCallback signature: void (*)(void *ctx, int fd, uint32_t events)
    // The completion callback has signature: void (*)(void *ctx)
    // Cast is safe because the timer callback ignores fd and events parameters.
    auto timerCb = reinterpret_cast<void (*)(void *, int, uint32_t)>(cb);
    return addTimerFn_(getLoopFn_(), delayMs, timerCb, ctx);
  }
  return nullptr;
}

void CoroCompletionHub::DelTimer(void *handle) {
  if (IsEventLoopMode() && delTimerFn_ != nullptr && getLoopFn_ != nullptr) {
    delTimerFn_(getLoopFn_(), handle);
  }
}

// --- Blocking-pool completion probe (SPEC 19.3.1 quiescent-pump exemption) ---
//
// Pool-backed coroutine parks (os.system / os.sleep / os.popen / fs reads /
// pty / long time.sleep) submit their work to BlockingWorkQueue and park the
// coroutine with NOTHING armed on the event loop: the completion is posted by
// the worker thread only AFTER the blocking operation finishes. A legitimate
// >watchdog-timeout child process therefore parked with an empty loop, and the
// quiescent-pump check (sysmon.cc) correctly reading its own signature killed
// the VM - same semantics as time.sleep produced two different outcomes.
//
// The probe restores the contract "an externally driven wait has an armed,
// loop-observable wakeup source": while pool items are in flight, a single
// self-rearming one-shot timer (kPoolProbeIntervalMs) lives on the loop. Each
// firing stops the blocking pump so the scheduler re-evaluates; the re-entry
// sees the probe still armed (HasWatchers -> timers) and counts the entry as
// non-quiescent. When the last item finishes, the chain simply stops rearming
// - no DelTimer bookkeeping, no teardown races. A 500ms probe adds at most two
// loop wakeups per second while any pool wait is outstanding.
namespace {
constexpr uint32_t kPoolProbeIntervalMs = 500;
}  // namespace

void CoroCompletionHub::PoolProbeFired(void *ctx, int, uint32_t) {
  auto *self = static_cast<CoroCompletionHub *>(ctx);
  std::lock_guard<std::mutex> lock(self->poolProbeMutex_);
  self->poolProbeTimer_ = nullptr;
  self->ArmPoolProbeLocked();
}

void CoroCompletionHub::ArmPoolProbeLocked() {
  // Caller holds poolProbeMutex_.
  if (poolProbeTimer_ != nullptr || poolInFlight_ <= 0) {
    return;
  }
  if (!IsEventLoopMode() || addTimerFn_ == nullptr || getLoopFn_ == nullptr) {
    return;
  }
  // Teardown latch: after the VM began destruction the loop is gone; posting
  // would dereference freed state. The probe is best-effort anyway - the
  // watchdog is meaningless during shutdown.
  if (isShuttingDownFn_ != nullptr && isShuttingDownFn_(nullptr)) {
    return;
  }
  poolProbeTimer_ = addTimerFn_(getLoopFn_(), kPoolProbeIntervalMs, PoolProbeFired, this);
}

void CoroCompletionHub::NotePoolWorkSubmitted() {
  if (!IsEventLoopMode()) {
    return;
  }
  std::lock_guard<std::mutex> lock(poolProbeMutex_);
  ++poolInFlight_;
  ArmPoolProbeLocked();
}

void CoroCompletionHub::NotePoolWorkFinished() {
  if (!IsEventLoopMode()) {
    return;
  }
  std::lock_guard<std::mutex> lock(poolProbeMutex_);
  if (poolInFlight_ > 0) {
    --poolInFlight_;
  }
  // No explicit teardown: with nothing in flight the probe chain stops
  // rearming at its next firing (PoolProbeFired sees poolInFlight_ == 0).
}
