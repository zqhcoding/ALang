#include "http_context.h"
#include "http_hv.h"

#include <hv/hlog.h>
#include <cstdlib>
#include <memory>

HttpContext *HttpContextNew(void) {
  HttpContext *ctx = (HttpContext *)calloc(1, sizeof(HttpContext));
  hlogd("[HttpContext] new %p", ctx);
  return ctx;
}

void HttpContextFree(HttpContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  hlogd("[HttpContext] free %p (stream=%s)", ctx, ctx->streamShared ? "yes" : "no");
  // Delete an armed overall-deadline timer: a free before the timer fired
  // (the worker's completion won, or an abandoned wait) must not leave a
  // callback pointing at freed memory on the event loop.
  if (ctx->timerHandle != nullptr && ctx->langApi != nullptr) {
    auto *api = static_cast<LangModuleApi *>(ctx->langApi);
    if (api->DelEventLoopTimer != nullptr) {
      api->DelEventLoopTimer(ctx->timerHandle);
    }
    ctx->timerHandle = nullptr;
  }
  // Revoke staged early wakes carrying this context before the free: a
  // completion staged while the coroutine was RUNNING mid-native (the
  // arm-then-park race, e.g. a chunk wake hitting the streaming drain)
  // holds the raw context pointer, and after the free a replay against a
  // future wait whose context reuses the address would deliver freed
  // memory as resumeContext. Unclaimed completions re-arm by stream
  // protocol (the wake callback re-posts until active flips false) or are
  // intentionally dropped (the request is over).
  if (ctx->langCoro != nullptr && ctx->langApi != nullptr) {
    auto *api = static_cast<LangModuleApi *>(ctx->langApi);
    if (api->Coro(api)->CancelStagedNativeWake != nullptr) {
      api->Coro(api)->CancelStagedNativeWake(api, ctx->langCoro, ctx);
    }
  }
  ctx->langCoro = nullptr;
  if (ctx->streamShared != nullptr) {
    auto *ssp = static_cast<std::shared_ptr<HttpStreamState> *>(ctx->streamShared);
    HttpStreamState *s = ssp->get();
    // Mark the stream inactive so any pending event-loop wakeups no-op
    // instead of resuming a coroutine that is being torn down.
    {
      std::lock_guard<std::mutex> lock(s->mtx);
      s->active = false;
    }
    // Free the chunk callback reference if the coroutine was abandoned before
    // the streaming resume path could free it (mirrors HttpHandlerCtxCleanup).
    if (s->chunkCb.type == LANG_SLOT_FUNCTION && s->chunkCb.value.ptrVal != nullptr) {
      auto *api = static_cast<LangModuleApi *>(ctx->langApi);
      if (api != nullptr && api->FreeFunction != nullptr) {
        api->FreeFunction(api, s->chunkCb);
      }
      s->chunkCb.value.ptrVal = nullptr;
    }
    // Drop the caller's shared_ptr copy. The worker thread (and any pending
    // wakeups) keep the state alive until they finish.
    delete ssp;
    ctx->streamShared = nullptr;
  }
  if (ctx->resultStr != nullptr) {
    free((void *)ctx->resultStr);
  }
  if (ctx->errHost != nullptr) {
    free(ctx->errHost);
    ctx->errHost = nullptr;
  }
  if (ctx->resultHeaderNames != nullptr) {
    for (int i = 0; i < ctx->resultNumHeaders; ++i) {
      free(ctx->resultHeaderNames[i]);
    }
    free(ctx->resultHeaderNames);
  }
  if (ctx->resultHeaderValues != nullptr) {
    for (int i = 0; i < ctx->resultNumHeaders; ++i) {
      free(ctx->resultHeaderValues[i]);
    }
    free(ctx->resultHeaderValues);
  }
  free(ctx);
}
