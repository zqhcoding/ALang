#include "http_adapter.h"
#include "http_hv.h"

#include <hv/hlog.h>


#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <memory>
#include <condition_variable>
#include <mutex>

#ifdef _WIN32
#define strcasecmp _stricmp
#endif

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
static void HttpContextCleanup(void *ctx) { HttpContextFree(static_cast<HttpContext *>(ctx)); }

// Forward declared -- definition below where HttpHandlerCtx is in scope.
static void HttpHandlerCtxCleanup(void *ctx);

static void HttpResumeCoro(void *api, void *hf, void *ioContext) {
  auto *langApi = static_cast<LangModuleApi *>(api);
  langApi->CoroUnblock(langApi, hf, ioContext);
  langApi->StopEventLoop(langApi->GetEventLoop());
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
    ctx->resultStatus = result->status;
    ctx->errcode = 0;
    ctx->errClass = kHttpErrNone;
    // Steal the headers arrays; null out on the result so HttpHvResultFree
    // does not double-free them.
    ctx->resultHeaderNames = result->headerNames;
    ctx->resultHeaderValues = result->headerValues;
    ctx->resultNumHeaders = result->numHeaders;
    result->headerNames = nullptr;
    result->headerValues = nullptr;
    result->numHeaders = 0;

    hlogi("[HttpAdapter] <<< status=%d bodyLen=%d headers=%d", result->status, result->bodyLen, ctx->resultNumHeaders);
    if (result->bodyLen == 0) {
      hlogw("[HttpAdapter] empty body status=%d", result->status);
    }
  } else {
    ctx->resultStr = nullptr;
    ctx->resultType = 0;
    ctx->resultStatus = 0;

    // Record the failure classification so the resume path can throw the
    // typed exception SPEC sec.12.3.3 promises (DnsError, ConnectionRefused
    // Error, TimeoutError, OSError) instead of silently returning void.
    if (result != nullptr) {
      ctx->errcode = result->errcode;
      ctx->errClass = result->errClass;
      ctx->errPort = result->errPort;
      if (ctx->errHost != nullptr) {
        free(ctx->errHost);
      }
      // Take ownership of the worker's strdup instead of copying: a copy here
      // would orphan the original result->errHost block (the marshal frees
      // the struct but the nulled field no longer points at it).
      ctx->errHost = result->errHost;
      result->errHost = nullptr;
      hloge("[HttpAdapter] <<< request failed errcode=%d errClass=%d host=%s", ctx->errcode, ctx->errClass,
            ctx->errHost != nullptr ? ctx->errHost : "");
    } else {
      ctx->errcode = 1;
      ctx->errClass = kHttpErrOther;
      hloge("[HttpAdapter] <<< result is null (request failed or timed out)");
    }
  }

  auto *api = (LangModuleApi *)ctx->langApi;
  HttpResumeCoro(api, ctx->langCoro, ctx);
}

// Throw the typed request failure per SPEC sec.12.3.3:
// TimeoutError(.timeoutSec), DnsError, ConnectionRefusedError(.peerHost/
// .peerPort), OSError(.errno).
static void ThrowHttpError(LangModuleApi *api, int errClass, int errcode, const std::string &host, int port,
                           double timeoutSec) {
  if (errClass == kHttpErrTimeout) {
    const char *names[] = {"timeoutSec"};
    LangSlot tVal = api->MakeFloat(timeoutSec);
    api->ThrowTypedErrorEx(api, "TimeoutError", "http request timed out", names, &tVal, 1);
    return;
  }
  if (errClass == kHttpErrDns) {
    api->ThrowTypedError(api, "DnsError", "http request: host resolution failed");
    return;
  }
  if (errClass == kHttpErrRefused) {
    LangSlot hostVal = api->MakeString(host.c_str());
    LangSlot portVal = api->MakeInt(port);
    const char *names[] = {"peerHost", "peerPort"};
    LangSlot vals[] = {hostVal, portVal};
    api->ThrowTypedErrorEx(api, "ConnectionRefusedError", "http request: connection refused", names, vals, 2);
    return;
  }
  LangSlot errnoVal = api->MakeInt(errcode);
  const char *names[] = {"errno"};
  api->ThrowTypedErrorEx(api, "OSError", "http request failed", names, &errnoVal, 1);
}

// Throw the typed request failure recorded on a coroutine-resumed context,
// per SPEC sec.12.3.3. Frees the context BEFORE throwing (the throw unwinds
// past any later cleanup).
static void ThrowHttpCtxError(LangModuleApi *api, HttpContext *ctx) {
  int errClass = ctx->errClass;
  int errcode = ctx->errcode;
  double secs = ctx->timeoutSec;
  std::string host = ctx->errHost != nullptr ? ctx->errHost : "";
  int port = ctx->errPort;
  HttpContextFree(ctx);

  ThrowHttpError(api, errClass, errcode, host, port, secs);
}

// -----------------------------------------------------------------------------
// Response object construction helpers (SPEC Sec.12.3.3 http Response).
// -----------------------------------------------------------------------------

// Native side-context for a Response object. Holds the raw body bytes (so
// .bytes() can return them) and the body as a UTF-8 string (for .json()).
// Freed by HttpResponseFinalize when the object is GC'd.
struct HttpResponseCtx {
  char *bodyStr;   // NUL-terminated UTF-8 body (for .json/.body fallback)
  size_t bodyLen;  // raw byte length (may differ from strlen if embedded NULs)
};

static void HttpResponseCtxFree(HttpResponseCtx *rc) {
  if (rc == nullptr) {
    return;
  }
  free(rc->bodyStr);
  free(rc);
}

// Response.bytes() -> bytes
static LangSlot HttpResponseBytes(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot ctxSlot = api->GetAttr(api, api->namespaceObj, "__ctx");
  if (ctxSlot.type != LANG_SLOT_PTR || ctxSlot.value.ptrVal == nullptr) {
    return api->MakeBytes(api, "", 0);
  }
  auto *rc = static_cast<HttpResponseCtx *>(ctxSlot.value.ptrVal);
  return api->MakeBytes(api, rc->bodyStr, rc->bodyLen);
}

// Response.json() -> any (parses body via the json module; throws on failure)
static LangSlot HttpResponseJson(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot ctxSlot = api->GetAttr(api, api->namespaceObj, "__ctx");
  if (ctxSlot.type != LANG_SLOT_PTR || ctxSlot.value.ptrVal == nullptr) {
    return api->MakeVoid();
  }
  auto *rc = static_cast<HttpResponseCtx *>(ctxSlot.value.ptrVal);
  LangSlot bodyArg = api->MakeString(rc->bodyStr);
  LangSlot parseResult = api->CallModuleFunction(api, "json", "parse", &bodyArg, 1);
  return parseResult;
}

// Finalizer -- free the HttpResponseCtx when the object is GC'd.
static LangSlot HttpResponseFinalize(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot ctxSlot = api->GetAttr(api, api->namespaceObj, "__ctx");
  if (ctxSlot.type == LANG_SLOT_PTR && ctxSlot.value.ptrVal != nullptr) {
    HttpResponseCtxFree(static_cast<HttpResponseCtx *>(ctxSlot.value.ptrVal));
    LangSlot nullSlot = api->MakeVoid();
    nullSlot.type = LANG_SLOT_PTR;
    nullSlot.value.ptrVal = nullptr;
    api->SetAttr(api, api->namespaceObj, "__ctx", nullSlot);
  }
  return api->MakeVoid();
}

// Build a Response object from a completed HttpContext. Takes ownership of
// nothing -- the body string is copied (deep) into the ResponseCtx so the
// caller is free to release the HttpContext afterwards. Returns void when
// the request failed entirely (no HTTP response received).
static LangSlot HttpMakeResponseObject(LangModuleApi *api, HttpContext *ctx) {
  // No body and no status means the request never produced an HTTP response
  // (connection refused, DNS failure, timeout). Surface void so callers can
  // distinguish a true failure from a successful empty-body response.
  if (ctx == nullptr || (ctx->resultStr == nullptr && ctx->resultStatus == 0 && ctx->resultType == 0)) {
    hlogd("[HttpAdapter] making response: void (no HTTP response)");
    return api->MakeVoid();
  }
  LangSlot obj = api->MakeObject(api);

  // Body as string (UTF-8; NUL-terminated by adapter contract). Falls back
  // to "" when the request produced no body (e.g. HEAD).
  const char *bodyCStr = (ctx != nullptr && ctx->resultStr != nullptr) ? ctx->resultStr : "";
  long bodyLen = (ctx != nullptr) ? static_cast<long>(ctx->resultInt) : 0;
  int status = (ctx != nullptr) ? ctx->resultStatus : 0;

  api->SetAttr(api, obj.value.objVal, "body", api->MakeString(bodyCStr));
  api->SetAttr(api, obj.value.objVal, "status", api->MakeInt(static_cast<int64_t>(status)));
  api->SetAttr(api, obj.value.objVal, "ok", api->MakeBool((status >= 200 && status <= 299) ? 1 : 0));

  // contentType: scan headers for Content-Type (case-insensitive match).
  const char *contentType = "";
  if (ctx != nullptr && ctx->resultHeaderNames != nullptr) {
    for (int i = 0; i < ctx->resultNumHeaders; ++i) {
      const char *hn = ctx->resultHeaderNames[i];
      if (hn == nullptr) {
        continue;
      }
      // Case-insensitive compare against "content-type".
      if (strcasecmp(hn, "content-type") == 0) {
        contentType = ctx->resultHeaderValues[i] != nullptr ? ctx->resultHeaderValues[i] : "";
        break;
      }
    }
  }
  api->SetAttr(api, obj.value.objVal, "contentType", api->MakeString(contentType));

  // headers dict: copy each header (skip __ctx which we add below).
  LangSlot headersDict = api->MakeDict(api);
  if (ctx != nullptr && ctx->resultHeaderNames != nullptr) {
    for (int i = 0; i < ctx->resultNumHeaders; ++i) {
      const char *hn = ctx->resultHeaderNames[i];
      const char *hv = ctx->resultHeaderValues[i];
      if (hn == nullptr || hv == nullptr) {
        continue;
      }
      api->DictPut(api, &headersDict, api->MakeString(hn), api->MakeString(hv));
    }
  }
  api->SetAttr(api, obj.value.objVal, "headers", headersDict);

  // Per-object side context holding the raw body bytes for .bytes()/.json().
  auto *rc = static_cast<HttpResponseCtx *>(calloc(1, sizeof(HttpResponseCtx)));
  rc->bodyLen = static_cast<size_t>(bodyLen > 0 ? bodyLen : 0);
  rc->bodyStr = (char *)malloc(rc->bodyLen + 1);
  if (rc->bodyStr != nullptr) {
    memcpy(rc->bodyStr, bodyCStr, rc->bodyLen);
    rc->bodyStr[rc->bodyLen] = '\0';
  }
  LangSlot ctxSlot;
  ctxSlot.type = LANG_SLOT_PTR;
  ctxSlot.value.ptrVal = rc;
  api->SetAttr(api, obj.value.objVal, "__ctx", ctxSlot);

  api->RegisterObjectMethod(api, obj.value.objVal, "bytes", HttpResponseBytes, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "json", HttpResponseJson, 0);
  api->RegisterObjectMethod(api, obj.value.objVal, "__finalize", HttpResponseFinalize, 0);

  hlogd("[HttpAdapter] making response: status=%d bodyLen=%ld contentType=%s", status, bodyLen, contentType);
  return obj;
}

LangSlot HttpGet(LangModuleApi *api, LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Request failed before any HTTP response: throw the typed exception
    // SPEC sec.12.3.3 promises instead of returning a null response.
    if (ctx->errcode != 0) {
      ThrowHttpCtxError(api, ctx);
      return api->MakeVoid();
    }
    hlogd("[HttpAdapter] GET resume: status=%d bodyLen=%ld", ctx->resultStatus, ctx->resultInt);
    LangSlot result = HttpMakeResponseObject(api, ctx);
    HttpContextFree(ctx);
    return result;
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
    // SPEC sec.12.3.3: argument type mismatches throw TypeError.
    api->ThrowTypedError(api, "TypeError", "http.get requires (url: str[, timeout: num[, connectTimeout: num]])");
    return api->MakeVoid();
  }

  hlogd("[HttpAdapter] GET %s timeout=%.1fs connectTimeout=%.1fs", url, timeoutSec, connectTimeoutSec);

  ctx = HttpContextNew();
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->timeoutSec = timeoutSec;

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
    // Request failed before any HTTP response: throw the typed exception
    // SPEC sec.12.3.3 promises instead of returning a null response. This
    // check runs before the streaming drain — a failure recorded here means
    // no stream state was ever created.
    if (ctx->errcode != 0) {
      ThrowHttpCtxError(api, ctx);
      return api->MakeVoid();
    }
    // ===== Streaming resume: drain queued chunks, call chunkCb, maybe finish =====
    if (ctx->streamShared != nullptr) {
      auto *ssp = static_cast<std::shared_ptr<HttpStreamState> *>(ctx->streamShared);
      HttpStreamState *s = ssp->get();

      // The Response body for both the completed and the aborted case is
      // s->deliveredBody: the content handed to chunkCb across ALL resumes
      // (each resume is a separate native invocation, so the prefix cannot
      // live in a local). SPEC sec.12.3.3: a callback returning false aborts
      // the stream and http.post returns the partial Response; trailing
      // queued chunks were intentionally NOT delivered and stay out of
      // deliveredBody.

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
            s->deliveredBody += chunk;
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
            hlogw("[HttpAdapter] POST stream: chunkCb requested abort");
            break;
          }
        }
      } catch (...) {
        // chunkCb threw: abandon the stream and re-raise to the VM. Mark the
        // stream inactive so pending wakeups no-op; the worker thread keeps the
        // state alive via its own shared_ptr copy.
        hloge("[HttpAdapter] POST stream: chunkCb threw exception");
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
      int errClass = kHttpErrNone;
      int errcode = 0;
      std::string errHost;
      int errPort = 0;
      double timeoutSec = 0;
      {
        std::lock_guard<std::mutex> lock(s->mtx);
        done = s->streamDone;
        abort = s->abort;
        errorMsg = s->errorMsg;
        errClass = s->errClass;
        errcode = s->errcode;
        errHost = s->errHost;
        errPort = s->errPort;
      }
      timeoutSec = ctx->timeoutSec;

      if (done || abort) {
        std::string body;
        int streamStatus = 0;
        std::vector<std::pair<std::string, std::string>> streamHeaders;
        {
          std::lock_guard<std::mutex> lock(s->mtx);
          // Body = the content handed to chunkCb (see the drain loop above).
          body = s->deliveredBody;
          s->active = false;
          // Capture real HTTP status + headers before freeing the shared
          // state (s is invalid after delete ssp below).
          streamStatus = s->responseStatus;
          streamHeaders = s->responseHeaders;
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
        if (!errorMsg.empty()) {
          // Request failed before any response head was received: nothing to
          // return a Response from. Throw the typed exception SPEC
          // sec.12.3.3 promises instead of silently returning void.
          hloge("[HttpAdapter] streaming failed: %s", errorMsg.c_str());
          ThrowHttpError(api, errClass, errcode, errHost, errPort, timeoutSec);
          return api->MakeVoid();  // unreachable: ThrowHttpError always throws
        }
        if (abort) {
          // SPEC sec.12.3.3: a chunkCb returning false aborts the stream and
          // http.post returns the partial Response (body = delivered prefix).
          hlogw("[HttpAdapter] streaming aborted; returning partial Response bodyLen=%d", (int)body.size());
        }
        hlogi("[HttpAdapter] streaming POST done bodyLen=%d status=%d", (int)body.size(), streamStatus);
        // Build a Response object with the real streamed body + status +
        // headers captured by the worker (SPEC Sec.12.3.3: any HTTP status
        // code returns a Response, including 4xx/5xx).
        if (streamStatus == 0) {
          streamStatus = 200;  // fallback if worker didn't capture (shouldn't happen)
        }
        LangSlot streamObj = api->MakeObject(api);
        api->SetAttr(api, streamObj.value.objVal, "body", api->MakeString(body.c_str()));
        api->SetAttr(api, streamObj.value.objVal, "status", api->MakeInt(streamStatus));
        api->SetAttr(api, streamObj.value.objVal, "ok",
                     api->MakeBool((streamStatus >= 200 && streamStatus <= 299) ? 1 : 0));
        // contentType: scan response headers for Content-Type (case-insensitive).
        const char *contentType = "";
        for (const auto &kv : streamHeaders) {
          if (strcasecmp(kv.first.c_str(), "Content-Type") == 0) {
            contentType = kv.second.c_str();
            break;
          }
        }
        api->SetAttr(api, streamObj.value.objVal, "contentType", api->MakeString(contentType));
        LangSlot headersDict = api->MakeDict(api);
        for (const auto &kv : streamHeaders) {
          api->DictPut(api, &headersDict, api->MakeString(kv.first.c_str()), api->MakeString(kv.second.c_str()));
        }
        api->SetAttr(api, streamObj.value.objVal, "headers", headersDict);
        auto *rc = static_cast<HttpResponseCtx *>(calloc(1, sizeof(HttpResponseCtx)));
        rc->bodyLen = body.size();
        rc->bodyStr = (char *)malloc(rc->bodyLen + 1);
        if (rc->bodyStr != nullptr) {
          memcpy(rc->bodyStr, body.c_str(), rc->bodyLen);
          rc->bodyStr[rc->bodyLen] = '\0';
        }
        LangSlot ctxSlot;
        ctxSlot.type = LANG_SLOT_PTR;
        ctxSlot.value.ptrVal = rc;
        api->SetAttr(api, streamObj.value.objVal, "__ctx", ctxSlot);
        api->RegisterObjectMethod(api, streamObj.value.objVal, "bytes", HttpResponseBytes, 0);
        api->RegisterObjectMethod(api, streamObj.value.objVal, "json", HttpResponseJson, 0);
        api->RegisterObjectMethod(api, streamObj.value.objVal, "__finalize", HttpResponseFinalize, 0);
        return streamObj;
      }

      // Not finished yet -- block again until the next chunk or completion.
      api->CoroBlockWithCleanup(api, ctx, HttpContextCleanup);
      return api->MakeVoid();
    }

    LangSlot result = HttpMakeResponseObject(api, ctx);
    HttpContextFree(ctx);
    return result;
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
    // SPEC sec.12.3.3: argument type mismatches throw TypeError.
    api->ThrowTypedError(api, "TypeError", "http.post requires (url: str, body: str[, headers: dict[, chunkCb: fn]])");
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
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->timeoutSec = timeoutSec;

  // ===== Streaming mode: http.post(url, body, headers, chunkCb) =====
  if (argc >= 4 && args[3].type == LANG_SLOT_FUNCTION) {
    hlogd("[HttpAdapter] POST streaming %s bodyLen=%d headers=%d", url, postLen, (int)headers.size());
    auto *ssp = new std::shared_ptr<HttpStreamState>(std::make_shared<HttpStreamState>());
    HttpStreamState *s = ssp->get();
    s->api = api;
    s->langCoro = api->heapFrame;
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
  hlogd("[HttpAdapter] POST %s bodyLen=%d timeout=%.1fs headers=%d", url, postLen, timeoutSec, (int)headers.size());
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
  void *langCoro;
  void *langApi;
  void *handlerCtx;  // The context to pass as ioContext on resume
};

// ========== HttpServe (dual-mode full-blocking; no server handle) ==========

static LangSlot HttpServeHandlerImpl(LangModuleApi *api, LangSlot *args, int argc);
static LangSlot HttpServeBlockByContext(LangModuleApi *api, void *server);

// Data-mode server context (str/dict/void). Holds the libhv wrapper server so
// it can be closed if the coroutine is abandoned (co data-mode serve parks via
// CoroBlockWithCleanup; on VM shutdown the cleanup closes the server).
struct HttpServeCtx {
  void *server;
};

static void HttpServeCtxCleanup(void *ctx) {
  auto *serveCtx = static_cast<HttpServeCtx *>(ctx);
  if (serveCtx == nullptr) {
    return;
  }
  if (serveCtx->server != nullptr) {
    HttpHvClose(serveCtx->server);
    serveCtx->server = nullptr;
  }
  delete serveCtx;
}

LangSlot HttpServe(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT) {
    // SPEC sec.12.3.3: argument type mismatches throw TypeError.
    api->ThrowTypedError(api, "TypeError", "http.serve requires (host: str, port: int[, arg])");
    return api->MakeVoid();
  }

  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;

  // Handler mode (function arg).
  if (argc >= 3 && args[2].type == LANG_SLOT_FUNCTION) {
    hlogi("[HttpAdapter] serve handler %s:%d", host, port);
    return HttpServeHandlerImpl(api, args, argc);
  }

  // Data modes: build the libhv server (autonomous worker thread), then block
  // the caller by context (co -> park; main -> block until process exit).

  // String arg: static directory server.
  if (argc >= 3 && args[2].type == LANG_SLOT_STRING) {
    hlogi("[HttpAdapter] serve dir %s:%d -> %s", host, port, args[2].value.strVal);
    void *server = HttpHvServeDir(host, port, args[2].value.strVal);
    if (server == nullptr) {
      // SPEC sec.12.3.3: port already in use (EADDRINUSE) -> OSError.
      api->ThrowTypedError(api, "OSError", "http.serve: failed to bind/listen (port in use?)");
      return api->MakeVoid();
    }
    return HttpServeBlockByContext(api, server);
  }

  // Dict arg: route table.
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
    // SPEC sec.12.3.3: port already in use (EADDRINUSE) -> OSError.
    api->ThrowTypedError(api, "OSError", "http.serve: failed to bind/listen (port in use?)");
    return api->MakeVoid();
  }

  hlogi("[HttpAdapter] serve routes %s:%d (%d routes)", host, port, (int)routes.size());
  return HttpServeBlockByContext(api, server);
}

// Block the caller context with an already-started data-mode server.
// - coroutine: park via CoroBlockWithCleanup (server runs on its own libhv
//   thread; closed at VM shutdown if the coroutine is abandoned).
// - main: block the VM thread until the process exits (Ctrl-C terminates the
//   process; serve never returns).
static LangSlot HttpServeBlockByContext(LangModuleApi *api, void *server) {
  if (api->heapFrame == nullptr) {
    // Main context with no coroutine (embedded runs): block the VM thread
    // until the process exits. The libhv server thread serves independently.
    (void)server;
    std::mutex m;
    std::condition_variable cv;
    std::unique_lock<std::mutex> lock(m);
    cv.wait(lock);  // never notified; blocks until the process is terminated
    return api->MakeVoid();
  }
  auto *serveCtx = new HttpServeCtx();
  serveCtx->server = server;
  api->CoroBlockWithCleanup(api, serveCtx, HttpServeCtxCleanup);
  return api->MakeVoid();
}

// Handler context for callback mode (persists across CoroBlock yields)
struct HttpHandlerCtx {
  void *queueServer;
  LangModuleApi *langApi;      // session-stable api: the ORIGINAL module api (vtable only)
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
    // Release the VM-owned closure retain together with the opaque reference.
    handlerCtx->langApi->FreeFunction(handlerCtx->langApi, handlerCtx->handlerFunc);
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
  hlogd("[HttpAdapter] handle: %s %s", HttpHvRequestMethod(req), HttpHvRequestPath(req));

  // Build request dict
  LangSlot reqDict = BuildRequestDict(api, req);

  // Call handler function. Use RunFunctionToCompletion so the handler may use
  // async I/O (e.g. fs.readFile) that yields/resumes through the event loop --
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
    hlogd("[HttpAdapter] respond: status=%d bodyLen=%d contentType=%s stream=yes", statusCode,
          (int)strlen(responseBody), contentType);
    if (g_currentStreamReq != nullptr) {
      HttpHvStreamEnd(g_currentStreamReq);
    }
    g_currentStreamReq = req;
    HttpHvStreamStart(req, statusCode, contentType);
  } else {
    hlogd("[HttpAdapter] respond: status=%d bodyLen=%d contentType=%s stream=no", statusCode, (int)strlen(responseBody),
          contentType);
    HttpHvRespondRequest(req, statusCode, responseBody, contentType);
  }
}

// ===== Parallel handler-mode execution (per-request coros) =====
//
// The serve coro completes immediately after starting the queue server; each
// incoming request spawns a fresh handler coroutine on the scheduler. The
// completion callback finalizes the response (thread-safe: HttpHvRespond /
// StreamStart are mutex-guarded) on the worker that finished the handler.

static void HttpHandlerChildDone(LangModuleApi *api, HttpQueueRequest *req, LangSlot &result) {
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
  } else if (result.type == LANG_SLOT_VOID) {
    statusCode = 204;
  }

  if (isStream) {
    if (g_currentStreamReq != nullptr) {
      HttpHvStreamEnd(g_currentStreamReq);
    }
    g_currentStreamReq = req;
    HttpHvStreamStart(req, statusCode, contentType);
  } else {
    HttpHvRespondRequest(req, statusCode, responseBody, contentType);
  }
}

// Runs on the main thread (posted by the libhv loop thread): dequeues every
// pending request and spawns a handler coroutine per request.
static void HttpProcessQueuedRequests(void *rawCtx) {
  auto *handlerCtx = static_cast<HttpHandlerCtx *>(rawCtx);
  auto *api = handlerCtx->langApi;  // session-stable original api (vtable only)

  while (true) {
    HttpQueueRequest *req = HttpHvDequeueRequest(handlerCtx->queueServer);
    if (req == nullptr) {
      break;
    }
    LangSlot reqDict = BuildRequestDict(api, req);

    // Per-request handler coroutine on the parallel scheduler; the completion
    // callback finalizes the response (thread-safe HttpHvRespond).
    struct SpawnCtx {
      LangModuleApi *api;
      HttpQueueRequest *req;
    };
    auto *sc = new SpawnCtx{api, req};
    api->SpawnFunctionCoro(api, handlerCtx->handlerFunc, &reqDict, 1, sc,
                           [](void *userData, LangSlot *result) {
                             auto *sc2 = static_cast<SpawnCtx *>(userData);
                             HttpHandlerChildDone(sc2->api, sc2->req, *result);
                             delete sc2;
                           });
  }
}

static void HttpHandlerDoWakeup(void *ctx) {
  auto *handlerCtx = static_cast<HttpHandlerCtx *>(ctx);
  auto *api = handlerCtx->langApi;
  // Post the request processing to the VM event loop (main thread): the
  // spawn callback builds request dicts and enqueues handler coros.
  api->PostEventLoopCallback(api->GetEventLoop(), HttpProcessQueuedRequests, handlerCtx);
}

// HttpServeHandlerImpl: blocking callback-mode HTTP server.
// - co context: multi-yield coroutine pattern. On each resume, processes all
//   queued requests, then yields until the next request arrives (wakeup from
//   the libhv thread resumes the coroutine via the event loop).
// - main context (no coroutine): blocking-dequeue loop. Each request is
//   handled synchronously on the VM thread; serve blocks until process exit.
static LangSlot HttpServeHandlerImpl(LangModuleApi *api, LangSlot *args, int argc) {
  (void)argc;

  auto *handlerCtx = static_cast<HttpHandlerCtx *>(api->resumeContext);
  // Clear resumeContext immediately so subsequent CoroBlock calls within this
  // native function invocation (e.g. the while-yield loop) can yield properly.
  api->resumeContext = nullptr;
  if (handlerCtx != nullptr) {
    // Parallel handler model: the serve coro completed right after starting
    // the queue server. Requests are processed by per-request handler coros
    // spawned from the VM event loop (HttpProcessQueuedRequests). A resume
    // of the serve coro can only happen at VM shutdown bookkeeping - keep
    // the session alive and return.
    return api->MakeVoid();
  }

  if (handlerCtx == nullptr) {
    // ===== First call: initialize =====
    if (argc < 3 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT ||
        args[2].type != LANG_SLOT_FUNCTION) {
      // SPEC sec.12.3.3: argument type mismatches throw TypeError.
      api->ThrowTypedError(api, "TypeError", "http.serve handler mode requires (host: str, port: int, handler: fn)");
      return api->MakeVoid();
    }
    const char *host = args[0].value.strVal;
    int port = (int)args[1].value.intVal;
    LangSlot handlerFunc = args[2];

    handlerCtx = new HttpHandlerCtx();
    handlerCtx->queueServer = nullptr;
    handlerCtx->langApi = api;
    handlerCtx->wakeupCtx = nullptr;

    // Store handler function reference
    handlerCtx->handlerFunc = api->MakeFunction(api, handlerFunc);
    if (handlerCtx->handlerFunc.type != LANG_SLOT_FUNCTION) {
      hloge("[HttpAdapter] handler server: invalid handler function");
      delete handlerCtx;
      api->ThrowTypedError(api, "TypeError", "http.serve: handler must be a function");
      return api->MakeVoid();
    }

    if (api->heapFrame == nullptr) {
      // Main context with no coroutine: no wakeup ctx; requests are consumed
      // by the blocking-dequeue loop below (cv signaled on each enqueue).
      handlerCtx->queueServer = HttpHvServeQueue(host, port, nullptr, nullptr);
    } else {
      // Coroutine context (parallel runtime): requests spawn handler coros
      // on the scheduler. The wake posts a spawn callback to the VM event
      // loop (main thread); no serve-coro park/resume cycle.
      handlerCtx->langApi = api;

      handlerCtx->queueServer = HttpHvServeQueue(host, port, HttpHandlerDoWakeup, handlerCtx);
    }
    if (handlerCtx->queueServer == nullptr) {
      // SPEC sec.12.3.3: port already in use (EADDRINUSE) → OSError.
      hloge("[HttpAdapter] handler server start failed %s:%d", host, port);
      delete handlerCtx->wakeupCtx;
      api->FreeFunction(api, handlerCtx->handlerFunc);
      delete handlerCtx;
      api->ThrowTypedError(api, "OSError", "http.serve: failed to bind/listen (port in use?)");
      return api->MakeVoid();
    }
    hlogi("[HttpAdapter] handler server starting %s:%d", host, port);
  }

  if (api->heapFrame == nullptr) {
    // ===== Main context: blocking serve loop (never returns) =====
    while (true) {
      HttpQueueRequest *req = HttpHvDequeueRequestBlocking(handlerCtx->queueServer);
      if (req == nullptr) {
        // Server stopped (only happens at VM teardown).
        break;
      }
      HandleOneRequest(api, handlerCtx, req);
    }
    HttpHandlerCtxCleanup(handlerCtx);
    return api->MakeVoid();
  }

  // ===== Coroutine context (parallel runtime): the serve coro completes
  // immediately; each request spawns a fresh handler coroutine on the
  // scheduler (see HttpProcessQueuedRequests). The session context outlives
  // the serve coro and is swept at VM shutdown. =====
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
    // Request failed before any HTTP response: throw the typed exception
    // SPEC sec.12.3.3 promises instead of returning a null response.
    if (ctx->errcode != 0) {
      ThrowHttpCtxError(api, ctx);
      return api->MakeVoid();
    }
    hlogd("[HttpAdapter] %s resume: status=%d bodyLen=%ld", method, ctx->resultStatus, ctx->resultInt);
    LangSlot result = HttpMakeResponseObject(api, ctx);
    HttpContextFree(ctx);
    return result;
  }

  HttpMethodCall call;
  if (!ParseMethodArgs(api, args, argc, call, hasBody)) {
    // SPEC sec.12.3.3: argument type mismatches throw TypeError.
    api->ThrowTypedError(api, "TypeError", "http request requires (url: str[, body: str][, headers: dict])");
    return api->MakeVoid();
  }

  hlogd("[HttpAdapter] %s %s timeout=%.1fs headers=%d", method, call.url, call.timeoutSec, (int)call.headers.size());

  ctx = HttpContextNew();
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->timeoutSec = call.timeoutSec;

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
    hlogw("[HttpAdapter] streamWrite: invalid args");
    return api->MakeVoid();
  }

  if (g_currentStreamReq == nullptr) {
    hlogw("[HttpAdapter] streamWrite: no active stream");
    return api->MakeVoid();
  }

  const char *data = args[0].value.strVal;
  int dataLen = (int)strlen(data);

  hlogd("[HttpAdapter] streamWrite %d bytes", dataLen);
  HttpHvStreamWrite(g_currentStreamReq, data, dataLen);
  return api->MakeVoid();
}

LangSlot HttpStreamEnd(LangModuleApi *api, LangSlot *args, int argc) {
  (void)argc;

  if (g_currentStreamReq == nullptr) {
    hlogw("[HttpAdapter] streamEnd: no active stream");
    return api->MakeVoid();
  }

  hlogi("[HttpAdapter] streamEnd");
  HttpHvStreamEnd(g_currentStreamReq);
  g_currentStreamReq = nullptr;
  return api->MakeVoid();
}
