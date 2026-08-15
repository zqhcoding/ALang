#include "http_adapter.h"
#include "http_hv.h"

#include <hv/hlog.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <vector>
#include <memory>

// Default overall/read timeout in seconds for HTTP client calls, aligned with
// the httpx/requests convention. Callers override per-request via the
// `timeout` / `connectTimeout` keyword arguments.
static const double kHttpDefaultTimeoutSec = 5.0;

// Returns the numeric second value of a timeout slot (int/float), or the
// module default for any other type (absent -> Void).
static double HttpTimeoutSeconds(const LangSlot &slot) {
  if (slot.type == LANG_SLOT_INT) {
    return static_cast<double>(slot.value.intVal);
  }
  if (slot.type == LANG_SLOT_FLOAT) {
    return slot.value.floatVal;
  }
  return kHttpDefaultTimeoutSec;
}

// Module-level pointer to the active streaming request (SSE).
// Set when handler returns {stream:true}, used by streamWrite/streamEnd.
#include <string>
static HttpQueueRequest *g_currentStreamReq{nullptr};

// Per-call cleanup functions passed to CoroBlockWithCleanup. VM shutdown
// invokes these for HeapFrames abandoned in CORO_WAITING state, freeing the
// native contexts that would otherwise leak at process exit.
static void HttpContextCleanup(void *ctx) {
  HttpContextFree(static_cast<HttpContext *>(ctx));
}

// Forward declared — definition below where HttpHandlerCtx is in scope.
static void HttpHandlerCtxCleanup(void *ctx);

static void HttpResumeCoro(void *api, void *hf, void *ioContext) {
  auto *alangApi = static_cast<LangModuleApi *>(api);
  alangApi->CoroUnblock(alangApi, hf, ioContext);
  alangApi->StopEventLoop(alangApi->GetEventLoop());
}

static void HttpOnResponse(void *ctxPtr, HttpHvResult *result) {
  HttpContext *ctx = (HttpContext *)ctxPtr;
  if (ctx == nullptr) {
    return;
  }

  if (result != nullptr && result->body != nullptr) {
    ctx->resultStr = result->body;
    result->body = nullptr;
    ctx->resultInt = result->bodyLen;
    ctx->resultType = 3;

    hlogi("[HTTP] <<< status=%d bodyLen=%d", result->status, result->bodyLen);
    if (result->bodyLen == 0) {
      hlogw("[HTTP] Empty body! status=%d", result->status);
    }
  } else {
    ctx->resultStr = nullptr;
    ctx->resultType = 0;

    if (result != nullptr) {
      hloge("[HTTP] <<< status=%d (body is null)", result->status);
    } else {
      hloge("[HTTP] <<< result is null (request failed or timed out)");
    }
  }

  auto *api = (LangModuleApi *)ctx->alangApi;
  HttpResumeCoro(api, ctx->alangCoro, ctx);
}

LangSlot HttpGet(LangModuleApi *api, LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
      if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      HttpContextFree(ctx);
      return result;
    }
    HttpContextFree(ctx);
    return api->MakeVoid();
  }

  const char *url = nullptr;
  if (argc >= 1 && args[0].type == LANG_SLOT_STRING) {
    url = args[0].value.strVal;
  }
  double timeoutSec = kHttpDefaultTimeoutSec;
  double connectTimeoutSec = kHttpDefaultTimeoutSec;
  if (argc >= 2) {
    timeoutSec = HttpTimeoutSeconds(args[1]);
  }
  if (argc >= 3) {
    connectTimeoutSec = HttpTimeoutSeconds(args[2]);
  }
  if (url == nullptr) {
    return api->MakeVoid();
  }

  ctx = HttpContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  HttpHvGetAsync(url, timeoutSec, connectTimeoutSec, api, HttpOnResponse, ctx);

  api->CoroBlockWithCleanup(api, ctx, HttpContextCleanup);
  return api->MakeVoid();
}

LangSlot HttpPost(LangModuleApi *api, LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  // Clear resumeContext so CoroBlockWithCleanup calls made later in this
  // native invocation (e.g. the streaming resume path re-blocking between
  // chunks) actually yield instead of returning 1 (resume-no-op).
  api->resumeContext = nullptr;
  if (ctx != nullptr) {
    // ===== Streaming resume: drain queued chunks, call chunkCb, maybe finish =====
    if (ctx->streamShared != nullptr) {
      auto *ssp = static_cast<std::shared_ptr<HttpStreamState> *>(ctx->streamShared);
      HttpStreamState *s = ssp->get();

      try {
        while (true) {
          std::string chunk;
          {
            std::lock_guard<std::mutex> lock(s->mtx);
            if (s->chunks.empty()) {
              break;
            }
            chunk = s->chunks.front();
            s->chunks.pop_front();
          }
          LangSlot chunkSlot = api->MakeString(chunk.c_str());
          LangSlot cbRes = api->CallFunction(api, s->chunkCb, &chunkSlot, 1);
          // Contract: chunkCb returning bool false aborts the stream early.
          // Stop draining immediately so trailing already-queued chunks are not
          // delivered to the callback; mark inactive so any in-flight wakeup
          // posted by the worker no-ops instead of re-scheduling us.
          if (cbRes.type == LANG_SLOT_BOOL && !cbRes.value.boolVal) {
            std::lock_guard<std::mutex> lock(s->mtx);
            s->abort = true;
            s->active = false;
            break;
          }
        }
      } catch (...) {
        // chunkCb threw: abandon the stream and re-raise to the VM. Mark the
        // stream inactive so pending wakeups no-op; the worker thread keeps the
        // state alive via its own shared_ptr copy.
        {
          std::lock_guard<std::mutex> lock(s->mtx);
          s->active = false;
        }
        if (s->chunkCb.type == LANG_SLOT_FUNCTION && s->chunkCb.value.ptrVal != nullptr) {
          api->FreeFunction(api, s->chunkCb);
          s->chunkCb.value.ptrVal = nullptr;
        }
        delete ssp;
        ctx->streamShared = nullptr;
        HttpContextFree(ctx);
        throw;
      }

      bool done, abort;
      std::string errorMsg;
      {
        std::lock_guard<std::mutex> lock(s->mtx);
        done = s->streamDone;
        abort = s->abort;
        errorMsg = s->errorMsg;
      }

      if (done || abort) {
        std::string body;
        {
          std::lock_guard<std::mutex> lock(s->mtx);
          body = s->fullBody;
          s->active = false;
        }
        if (s->chunkCb.type == LANG_SLOT_FUNCTION && s->chunkCb.value.ptrVal != nullptr) {
          api->FreeFunction(api, s->chunkCb);
          s->chunkCb.value.ptrVal = nullptr;
        }
        delete ssp;
        ctx->streamShared = nullptr;
        HttpContextFree(ctx);
        // The worker posts a final wakeup right after setting streamDone. If
        // that wakeup was posted around the same time this resume (driven by a
        // chunk wakeup) completed the stream and stopped the loop, it would be
        // orphaned in the posted queue, keeping the stream state alive via its
        // shared_ptr. Drain pending callbacks so it is collected immediately.
        api->ProcessPosts(api->GetEventLoop());
        if (abort || !errorMsg.empty()) {
          if (abort) {
            hlogw("[HTTP] streaming aborted");
          } else {
            hloge("[HTTP] streaming failed: %s", errorMsg.c_str());
          }
          return api->MakeVoid();
        }
        hlogi("[HTTP] <<< streaming done bodyLen=%d", (int)body.size());
        return api->MakeString(body.c_str());
      }

      // Not finished yet — block again until the next chunk or completion.
      api->CoroBlockWithCleanup(api, ctx, HttpContextCleanup);
      return api->MakeVoid();
    }

    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      HttpContextFree(ctx);
      return result;
    }
    HttpContextFree(ctx);
    return api->MakeVoid();
  }

  const char *url = nullptr;
  const char *postBody = nullptr;
  int postLen = 0;
  double timeoutSec = kHttpDefaultTimeoutSec;
  double connectTimeoutSec = kHttpDefaultTimeoutSec;
  if (argc >= 1 && args[0].type == LANG_SLOT_STRING) {
    url = args[0].value.strVal;
  }
  if (argc >= 2 && args[1].type == LANG_SLOT_STRING) {
    postBody = args[1].value.strVal;
    postLen = (int)strlen(postBody);
  }
  if (argc >= 5) {
    timeoutSec = HttpTimeoutSeconds(args[4]);
  }
  if (argc >= 6) {
    connectTimeoutSec = HttpTimeoutSeconds(args[5]);
  }
  if (url == nullptr || postBody == nullptr) {
    return api->MakeVoid();
  }

  std::vector<HttpHvHeader> headers;
  if (argc >= 3 && args[2].type == LANG_SLOT_OBJECT) {
    api->DictIter(
      api, &args[2],
      [](LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) -> int {
        (void)api;
        if (key->type == LANG_SLOT_STRING && val->type == LANG_SLOT_STRING) {
          auto *headers = static_cast<std::vector<HttpHvHeader> *>(userCtx);
          headers->push_back({strdup(key->value.strVal), strdup(val->value.strVal)});
        }
        return 0;
      },
      &headers);
  }

  ctx = HttpContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  // ===== Streaming mode: http.post(url, body, headers, chunkCb) =====
  if (argc >= 4 && args[3].type == LANG_SLOT_FUNCTION) {
    auto *ssp = new std::shared_ptr<HttpStreamState>(std::make_shared<HttpStreamState>());
    HttpStreamState *s = ssp->get();
    s->api = api;
    s->alangCoro = api->heapFrame;
    s->httpCtx = ctx;
    s->active = true;
    s->chunkCb = api->MakeFunction(api, args[3]);
    if (s->chunkCb.type != LANG_SLOT_FUNCTION) {
      delete ssp;
      HttpContextFree(ctx);
      for (const auto &h : headers) {
        free((void *)h.name);
        free((void *)h.value);
      }
      return api->MakeVoid();
    }
    ctx->streamShared = ssp;

    HttpHvPostStreamAsync(url, postBody, postLen, headers.data(), (int)headers.size(), timeoutSec, connectTimeoutSec,
                          *ssp);

    for (const auto &h : headers) {
      free((void *)h.name);
      free((void *)h.value);
    }

    api->CoroBlockWithCleanup(api, ctx, HttpContextCleanup);
    return api->MakeVoid();
  }

  // ===== Normal (non-streaming) mode =====
  HttpHvPostAsync(url, postBody, postLen, headers.data(), (int)headers.size(), timeoutSec, connectTimeoutSec, api,
                  HttpOnResponse, ctx);

  for (const auto &h : headers) {
    free((void *)h.name);
    free((void *)h.value);
  }

  api->CoroBlockWithCleanup(api, ctx, HttpContextCleanup);
  return api->MakeVoid();
}

// ========== Wakeup from libhv thread ==========

struct HttpHandlerWakeupCtx {
  void *alangCoro;
  void *alangApi;
  void *handlerCtx;  // The context to pass as ioContext on resume
};

// Marshalled coroutine resume — posted to event loop to avoid
// thread-safety issues with CoroUnblock modifying readyQueue_
// from a libhv worker thread while the scheduler iterates it.
struct HttpCoroResumeCtx {
  void *alangApi;
  void *alangCoro;
  void *ioContext;
};

static void HttpCoroResumeCallback(void *ctx) {
  auto *rc = static_cast<HttpCoroResumeCtx *>(ctx);
  auto *api = static_cast<LangModuleApi *>(rc->alangApi);
  api->CoroUnblock(api, rc->alangCoro, rc->ioContext);
  api->StopEventLoop(api->GetEventLoop());
  delete rc;
}

static void HttpHandlerDoWakeup(void *ctx) {
  auto *w = static_cast<HttpHandlerWakeupCtx *>(ctx);
  auto *api = static_cast<LangModuleApi *>(w->alangApi);
  auto *rc = new HttpCoroResumeCtx();
  rc->alangApi = w->alangApi;
  rc->alangCoro = w->alangCoro;
  rc->ioContext = w->handlerCtx;
  api->PostEventLoopCallback(api->GetEventLoop(), HttpCoroResumeCallback, rc);
}

// ========== HttpServe (dispatches to callback mode for LANG_SLOT_FUNCTION) ==========

static LangSlot HttpServeHandlerImpl(LangModuleApi *api, LangSlot *args, int argc);

LangSlot HttpServe(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  // If 3rd arg is a function, dispatch to callback serve mode (blocking)
  if (argc >= 3 && args[2].type == LANG_SLOT_FUNCTION) {
    return HttpServeHandlerImpl(api, args, argc);
  }

  if (argc >= 3 && args[2].type == LANG_SLOT_STRING) {
    void *server = HttpHvServeDir(host, port, args[2].value.strVal);
    if (server == nullptr) {
      return api->MakeVoid();
    }
    return api->MakePtr(server);
  }

  std::vector<HttpHvRoute> routes;
  if (argc >= 3 && args[2].type == LANG_SLOT_OBJECT) {
    api->DictIter(
      api, &args[2],
      [](LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) -> int {
        (void)api;
        if (key->type == LANG_SLOT_STRING && val->type == LANG_SLOT_STRING) {
          auto *routes = static_cast<std::vector<HttpHvRoute> *>(userCtx);
          routes->push_back({strdup(key->value.strVal), strdup(val->value.strVal)});
        }
        return 0;
      },
      &routes);
  }

  void *server = HttpHvServe(host, port, routes.data(), (int)routes.size());

  for (const auto &r : routes) {
    free((void *)r.path);
    free((void *)r.body);
  }

  if (server == nullptr) {
    return api->MakeVoid();
  }

  return api->MakePtr(server);
}

// Handler context for callback mode (persists across CoroBlock yields)
struct HttpHandlerCtx {
  void *queueServer;
  LangSlot handlerFunc;
  HttpHandlerWakeupCtx *wakeupCtx;
};

// Free a HttpHandlerCtx held in a HeapFrame's coroNativeContext. Passed to
// CoroBlockWithCleanup so VM shutdown can free the server, handler function
// reference, and wakeup context when a coroutine is abandoned in
// CORO_WAITING state (otherwise leaked at process exit). Note: this runs
// only if the coroutine never resumes; on normal resume the native function
// takes ownership of handlerCtx and frees it via its resume path.
static void HttpHandlerCtxCleanup(void *ctx) {
  auto *handlerCtx = static_cast<HttpHandlerCtx *>(ctx);
  if (handlerCtx == nullptr) {
    return;
  }
  if (handlerCtx->queueServer != nullptr) {
    HttpHvClose(handlerCtx->queueServer);
    handlerCtx->queueServer = nullptr;
  }
  if (handlerCtx->handlerFunc.type == LANG_SLOT_FUNCTION) {
    // ApiFreeFunction is not directly accessible here; the LangFuncRef was
    // allocated with `new` in ApiMakeFunction, so delete directly.
    delete static_cast<LangFuncRef *>(handlerCtx->handlerFunc.value.ptrVal);
    handlerCtx->handlerFunc.value.ptrVal = nullptr;
  }
  delete handlerCtx->wakeupCtx;
  handlerCtx->wakeupCtx = nullptr;
  delete handlerCtx;
}

// Build a request dict from an HttpQueueRequest
static LangSlot BuildRequestDict(LangModuleApi *api, HttpQueueRequest *req) {
  LangSlot dict = api->MakeDict(api);

  // method
  {
    LangSlot key = api->MakeString("method");
    LangSlot val = api->MakeString(HttpHvRequestMethod(req));
    api->DictPut(api, &dict, key, val);
  }

  // path
  {
    LangSlot key = api->MakeString("path");
    LangSlot val = api->MakeString(HttpHvRequestPath(req));
    api->DictPut(api, &dict, key, val);
  }

  // body
  {
    const char *body = HttpHvRequestBody(req);
    LangSlot key = api->MakeString("body");
    LangSlot val = api->MakeString(body ? body : "");
    api->DictPut(api, &dict, key, val);
  }

  // headers (as sub-dict)
  {
    LangSlot key = api->MakeString("headers");
    LangSlot headersDict = api->MakeDict(api);
    int numHeaders = HttpHvRequestNumHeaders(req);
    for (int i = 0; i < numHeaders; ++i) {
      const char *hdrName = HttpHvRequestHeaderName(req, i);
      const char *hdrVal = HttpHvRequestHeaderValue(req, i);
      if (hdrName != nullptr && hdrVal != nullptr) {
        LangSlot hk = api->MakeString(hdrName);
        LangSlot hv = api->MakeString(hdrVal);
        api->DictPut(api, &headersDict, hk, hv);
      }
    }
    api->DictPut(api, &dict, key, headersDict);
  }

  return dict;
}

// Process a dequeued request: call handler, send response
static void HandleOneRequest(LangModuleApi *api, HttpHandlerCtx *handlerCtx, HttpQueueRequest *req) {
  // Build request dict
  LangSlot reqDict = BuildRequestDict(api, req);

  // Call handler function. Use RunFunctionToCompletion so the handler may use
  // async I/O (e.g. fs.readFile) that yields/resumes through the event loop —
  // CallFunction runs on the caller's stack and cannot handle yields.
  // IMPORTANT: the result is a LangSlot whose underlying GC object may have
  // ref=0 (the VM's internal Slot destructor can free it). Retain the object
  // to prevent GC collection while we extract attributes.
  LangSlot result;
  if (api->RunFunctionToCompletion != nullptr) {
    result = api->RunFunctionToCompletion(api, handlerCtx->handlerFunc, &reqDict, 1);
  } else {
    result = api->CallFunction(api, handlerCtx->handlerFunc, &reqDict, 1);
  }
  if (result.type == LANG_SLOT_OBJECT) {
    api->RetainObject(api, result.value.objVal);
  }

  // Determine response
  int statusCode = 200;
  const char *responseBody = "";
  const char *contentType = "text/plain";
  bool isStream = false;

  if (result.type == LANG_SLOT_STRING) {
    responseBody = result.value.strVal;
  } else if (result.type == LANG_SLOT_OBJECT) {
    LangSlot streamVal = api->GetAttr(api, result.value.objVal, "stream");
    if (streamVal.type == LANG_SLOT_BOOL && streamVal.value.boolVal) {
      isStream = true;
    } else if (streamVal.type == LANG_SLOT_INT && streamVal.value.intVal != 0) {
      isStream = true;
    }

    LangSlot statusVal = api->GetAttr(api, result.value.objVal, "status");
    if (statusVal.type == LANG_SLOT_INT) {
      statusCode = (int)statusVal.value.intVal;
    } else if (statusVal.type == LANG_SLOT_FLOAT) {
      statusCode = (int)statusVal.value.floatVal;
    }
    LangSlot bodyVal = api->GetAttr(api, result.value.objVal, "body");
    if (bodyVal.type == LANG_SLOT_STRING) {
      responseBody = bodyVal.value.strVal;
    }
    LangSlot ctVal = api->GetAttr(api, result.value.objVal, "contentType");
    if (ctVal.type == LANG_SLOT_STRING) {
      contentType = ctVal.value.strVal;
    }

    api->ReleaseObject(api, result.value.objVal);
  } else if (result.type == LANG_SLOT_VOID) {
    statusCode = 204;
    responseBody = "";
  }

  if (isStream) {
    // Streaming response (SSE): keep connection open.
    // Store the request in the global pointer for streamWrite/streamEnd access.
    // If an old SSE stream exists, end it first to prevent leak.
    // HttpHvStreamStart marks req as isStream=true and signals the ctx_handler.
    // The ctx_handler returns HTTP_STATUS_NEXT (0) so the HttpResponseWriter
    // stays active. Subsequent streamWrite calls use writer->SSEvent() to
    // write data directly to the socket in real time.
    if (g_currentStreamReq != nullptr) {
      HttpHvStreamEnd(g_currentStreamReq);
    }
    g_currentStreamReq = req;
    HttpHvStreamStart(req, statusCode, contentType);
  } else {
    HttpHvRespondRequest(req, statusCode, responseBody, contentType);
  }
}

// HttpServeHandlerImpl: blocking callback-mode HTTP server.
// Uses multi-yield coroutine pattern. On each resume, processes all
// queued requests, then yields until the next request arrives.
static LangSlot HttpServeHandlerImpl(LangModuleApi *api, LangSlot *args, int argc) {
  (void)argc;

  auto *handlerCtx = static_cast<HttpHandlerCtx *>(api->resumeContext);
  // Clear resumeContext immediately so subsequent CoroBlock calls within this
  // native function invocation (e.g. the while-yield loop) can yield properly.
  api->resumeContext = nullptr;

  if (handlerCtx == nullptr) {
    // ===== First call: initialize =====
    if (argc < 3) {
      return api->MakeVoid();
    }
    const char *host = args[0].value.strVal;
    int port = (int)args[1].value.intVal;
    LangSlot handlerFunc = args[2];

    handlerCtx = new HttpHandlerCtx();
    handlerCtx->queueServer = nullptr;
    handlerCtx->wakeupCtx = nullptr;

    // Store handler function reference
    handlerCtx->handlerFunc = api->MakeFunction(api, handlerFunc);
    if (handlerCtx->handlerFunc.type != LANG_SLOT_FUNCTION) {
      delete handlerCtx;
      return api->MakeVoid();
    }

    // Create wakeup context (for CoroUnblock from libhv thread)
    handlerCtx->wakeupCtx = new HttpHandlerWakeupCtx();
    handlerCtx->wakeupCtx->alangCoro = api->heapFrame;
    handlerCtx->wakeupCtx->alangApi = api;
    handlerCtx->wakeupCtx->handlerCtx = handlerCtx;

    // Start queue server
    handlerCtx->queueServer = HttpHvServeQueue(host, port, HttpHandlerDoWakeup, handlerCtx->wakeupCtx);
    if (handlerCtx->queueServer == nullptr) {
      delete handlerCtx->wakeupCtx;
      api->FreeFunction(api, handlerCtx->handlerFunc);
      delete handlerCtx;
      return api->MakeVoid();
    }
  }

  // ===== Process loop: handle all pending requests =====
  while (true) {
    HttpQueueRequest *req = HttpHvDequeueRequest(handlerCtx->queueServer);
    if (req == nullptr) {
      api->CoroBlockWithCleanup(api, handlerCtx, HttpHandlerCtxCleanup);
      return api->MakeVoid();
    }

    HandleOneRequest(api, handlerCtx, req);
  }
}

LangSlot HttpListenAndServe(LangModuleApi *api, LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
    if (ctx->handle != nullptr) {
      HttpHvClose(ctx->handle);
      ctx->handle = nullptr;
    }
    HttpContextFree(ctx);
    return api->MakeVoid();
  }

  if (argc < 2) {
    api->ThrowError(api, "httpListenAndServe: expected at least 2 arguments (host, port)");
  }
  if (args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "httpListenAndServe: argument 'host' must be a string");
  }
  if (args[1].type != LANG_SLOT_INT) {
    api->ThrowError(api, "httpListenAndServe: argument 'port' must be an integer");
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;
  const char *dir = (argc >= 3 && args[2].type == LANG_SLOT_STRING) ? args[2].value.strVal : ".";

  void *server = HttpHvServeDir(host, port, dir);
  if (server == nullptr) {
    return api->MakeVoid();
  }

  ctx = HttpContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
  ctx->handle = server;

  api->CoroBlockWithCleanup(api, ctx, HttpContextCleanup);
  return api->MakeVoid();
}

LangSlot HttpClose(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1) {
    return api->MakeVoid();
  }

  if (args[0].type != LANG_SLOT_PTR) {
    return api->MakeVoid();
  }
  void *server = args[0].value.ptrVal;

  HttpHvClose(server);
  return api->MakeVoid();
}

// Export for http_adapter.h
LangSlot HttpServeHandler(LangModuleApi *api, LangSlot *args, int argc) {
  return HttpServeHandlerImpl(api, args, argc);
}

// ========== HTTP method helpers with shared header-parsing logic ==========

struct HttpMethodCall {
  const char *url;
  const char *body;
  int bodyLen;
  std::vector<HttpHvHeader> headers;
  double timeoutSec{kHttpDefaultTimeoutSec};
  double connectTimeoutSec{kHttpDefaultTimeoutSec};
};

static bool ParseMethodArgs(LangModuleApi *api, LangSlot *args, int argc, HttpMethodCall &call, bool hasBody) {
  int urlIdx = 0;
  int bodyIdx = hasBody ? 1 : -1;
  int hdrIdx = hasBody ? 2 : 1;

  if (argc < (hasBody ? 2 : 1)) {
    return false;
  }
  if (args[urlIdx].type != LANG_SLOT_STRING) {
    return false;
  }
  if (hasBody && args[bodyIdx].type != LANG_SLOT_STRING) {
    return false;
  }

  call.url = args[urlIdx].value.strVal;
  if (hasBody) {
    call.body = args[bodyIdx].value.strVal;
    call.bodyLen = (int)strlen(call.body);
  } else {
    call.body = nullptr;
    call.bodyLen = 0;
  }

  if (argc > hdrIdx && args[hdrIdx].type == LANG_SLOT_OBJECT) {
    api->DictIter(
      api, &args[hdrIdx],
      [](LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) -> int {
        (void)api;
        if (key->type == LANG_SLOT_STRING && val->type == LANG_SLOT_STRING) {
          auto *headers = static_cast<std::vector<HttpHvHeader> *>(userCtx);
          headers->push_back({strdup(key->value.strVal), strdup(val->value.strVal)});
        }
        return 0;
      },
      &call.headers);
  }

  // Optional timeouts follow the headers slot (timeout, connectTimeout).
  if (argc > hdrIdx + 1) {
    call.timeoutSec = HttpTimeoutSeconds(args[hdrIdx + 1]);
  }
  if (argc > hdrIdx + 2) {
    call.connectTimeoutSec = HttpTimeoutSeconds(args[hdrIdx + 2]);
  }

  return true;
}

static LangSlot HttpDoMethod(LangModuleApi *api, LangSlot *args, int argc, const char *method, bool hasBody) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
    if (ctx->resultStr != nullptr) {
      LangSlot result = api->MakeString(ctx->resultStr);
      HttpContextFree(ctx);
      return result;
    }
    HttpContextFree(ctx);
    return api->MakeVoid();
  }

  HttpMethodCall call;
  if (!ParseMethodArgs(api, args, argc, call, hasBody)) {
    return api->MakeVoid();
  }

  ctx = HttpContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;

  HttpHvDoAsync(method, call.url, call.body, call.bodyLen, call.headers.data(), (int)call.headers.size(),
                call.timeoutSec, call.connectTimeoutSec, api, HttpOnResponse, ctx);

  for (const auto &h : call.headers) {
    free((void *)h.name);
    free((void *)h.value);
  }

  api->CoroBlockWithCleanup(api, ctx, HttpContextCleanup);
  return api->MakeVoid();
}

LangSlot HttpPut(LangModuleApi *api, LangSlot *args, int argc) { return HttpDoMethod(api, args, argc, "PUT", true); }

LangSlot HttpDelete(LangModuleApi *api, LangSlot *args, int argc) {
  return HttpDoMethod(api, args, argc, "DELETE", false);
}

LangSlot HttpPatch(LangModuleApi *api, LangSlot *args, int argc) {
  return HttpDoMethod(api, args, argc, "PATCH", true);
}

LangSlot HttpHead(LangModuleApi *api, LangSlot *args, int argc) { return HttpDoMethod(api, args, argc, "HEAD", false); }

LangSlot HttpOptions(LangModuleApi *api, LangSlot *args, int argc) {
  return HttpDoMethod(api, args, argc, "OPTIONS", false);
}

// ========== http.streamWrite and http.streamEnd ==========

LangSlot HttpStreamWrite(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeVoid();
  }

  if (g_currentStreamReq == nullptr) {
    return api->MakeVoid();
  }

  const char *data = args[0].value.strVal;
  int dataLen = (int)strlen(data);

  HttpHvStreamWrite(g_currentStreamReq, data, dataLen);
  return api->MakeVoid();
}

LangSlot HttpStreamEnd(LangModuleApi *api, LangSlot *args, int argc) {
  (void)argc;

  if (g_currentStreamReq == nullptr) {
    return api->MakeVoid();
  }

  HttpHvStreamEnd(g_currentStreamReq);
  g_currentStreamReq = nullptr;
  return api->MakeVoid();
}
