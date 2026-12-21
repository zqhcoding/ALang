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
  // below, making the captured state visible to every reader).
  if (mode_.load(std::memory_order_acquire) != kModeUninitialized) {
    return;
  }

  std::lock_guard<std::mutex> lock(initMutex_);
  if (mode_.load(std::memory_order_relaxed) != kModeUninitialized) {
    return;
  }

  // Capture the loop table while the api struct is alive; the table itself
  // is the VM's shared static and stays valid for the whole process. The
  // api pointer value is only passed through to loop entries afterwards
  // (never dereferenced here).
  if (api != nullptr) {
    auto *langApi = static_cast<LangModuleApi *>(api);
    api_ = langApi;
    loopApi_ = langApi->Loop(langApi);
    isShuttingDownFn_ = langApi->IsVmShuttingDown;

    // Publish the captured state before announcing the event-loop mode.
    mode_.store(kModeEventLoop, std::memory_order_release);
  }
}

// Hub-owned timer handle: carries the consumer's one-argument callback and
// the api pointer value captured at AddTimer time. Freed by DelTimer, or by
// the fire itself when freeAfterFire is set (the self-rearming probe).
namespace {
struct HubTimerHandle {
  LangModuleApi *api;
  void (*cb)(void *ctx);
  void *ctx;
  void *loopHandle;
  bool freeAfterFire;
};

// Runs on the loop thread when the timer fires. Nothing after the user
// callback touches the wrapper: the callback may DelTimer it (the probe's
// rearm path does exactly that) and the wrapper is freed under its feet.
void HubTimerAdapter(LangModuleApi *, void *hctx) {
  auto *h = static_cast<HubTimerHandle *>(hctx);
  h->cb(h->ctx);
  if (h->freeAfterFire) {
    // The one-shot entry was consumed by the fire (the loop releases it in
    // the dispatch, after the invoke); only the wrapper is freed here.
    // DelTimer was not called, so nothing else owns it.
    delete h;
  }
}
}  // namespace

void CoroCompletionHub::PostCompletion(void (*cb)(void *ctx), void *ctx) {
  if (IsEventLoopMode() && loopApi_ != nullptr) {
    // Teardown latch: once the VM began destruction the loop, the api struct,
    // and the unblock targets are gone or going away. Drop the post entirely.
    if (isShuttingDownFn_ != nullptr && isShuttingDownFn_(nullptr)) {
      return;
    }
    // Route completion through the VM event loop.
    // The posted callback executes inside the loop run. After it runs
    // (which wakes the parked caller), we need to stop the loop so the blocking
    // wait returns to its drive loop.
    // Wrap user callback: execute it, then stop the loop. Late-running code
    // here only uses the captured table pointer; the api value is passed
    // through untouched.
    struct WrapperCtx {
      void (*userCb)(void *);
      void *userCtx;
      const LangLoopApi *loopApi;
    };
    auto *wc = new WrapperCtx{cb, ctx, loopApi_};
    loopApi_->Post(
      api_,
      [](LangModuleApi *api, void *w) {
        auto *wc = static_cast<WrapperCtx *>(w);
        wc->userCb(wc->userCtx);
        wc->loopApi->Stop(api);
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
  return AddTimerInternal(delayMs, cb, ctx, false);
}

void *CoroCompletionHub::AddTimerInternal(uint32_t delayMs, void (*cb)(void *ctx), void *ctx, bool freeAfterFire) {
  if (IsEventLoopMode() && loopApi_ != nullptr) {
    auto *h = new HubTimerHandle();
    h->api = api_;
    h->cb = cb;
    h->ctx = ctx;
    h->freeAfterFire = freeAfterFire;
    LangLoopTimerOpts opts;
    opts.structSize = sizeof(LangLoopTimerOpts);
    opts.delayMs = delayMs;
    opts.cb = HubTimerAdapter;
    opts.ctx = h;
    h->loopHandle = loopApi_->Open(api_, LANG_LOOP_TIMER, &opts);
    if (h->loopHandle == nullptr) {
      delete h;
      return nullptr;
    }
    return h;
  }
  return nullptr;
}

void CoroCompletionHub::DelTimer(void *handle) {
  if (handle == nullptr || !IsEventLoopMode() || loopApi_ == nullptr) {
    return;
  }
  auto *h = static_cast<HubTimerHandle *>(handle);
  // Closing a fired timer is allowed: the loop-side entry is already gone
  // and only the wrapper is freed here.
  loopApi_->Close(api_, h->loopHandle);
  delete h;
}

// --- Blocking-pool completion probe (quiescent-pump exemption) ---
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
// - the firing wrapper frees itself, no teardown races. A 500ms probe adds at
// most two loop wakeups per second while any pool wait is outstanding.
namespace {
constexpr uint32_t kPoolProbeIntervalMs = 500;
}  // namespace

void CoroCompletionHub::PoolProbeFired(void *) {
  auto &self = Instance();
  if (!self.IsEventLoopMode()) {
    return;
  }
  std::lock_guard<std::mutex> lock(self.poolProbeMutex_);
  self.poolProbeTimer_ = nullptr;
  self.ArmPoolProbeLocked();
}

void CoroCompletionHub::ArmPoolProbeLocked() {
  // Caller holds poolProbeMutex_.
  if (poolProbeTimer_ != nullptr || poolInFlight_ <= 0) {
    return;
  }
  if (!IsEventLoopMode() || loopApi_ == nullptr) {
    return;
  }
  // Teardown latch: after the VM began destruction the loop is gone; posting
  // would dereference freed state. The probe is best-effort anyway - the
  // watchdog is meaningless during shutdown.
  if (isShuttingDownFn_ != nullptr && isShuttingDownFn_(nullptr)) {
    return;
  }
  poolProbeTimer_ = AddTimerInternal(kPoolProbeIntervalMs, PoolProbeFired, nullptr, true);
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
