#include "http_context.h"
#include "http_hv.h"

#include <cstdlib>
#include <memory>

HttpContext *HttpContextNew(void) { return (HttpContext *)calloc(1, sizeof(HttpContext)); }

void HttpContextFree(HttpContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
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
