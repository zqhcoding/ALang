#include "http_adapter.h"
#include "http_hv.h"

#include <hv/hlog.h>
#include <hv/herr.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <vector>
#include <memory>
#include <atomic>
#include <fstream>
#include <sstream>
#include <condition_variable>
#include <mutex>
#include <sys/stat.h>
#include <sys/types.h>
#include <filesystem>

#ifdef _WIN32
#define strcasecmp _stricmp
// MSVC's sys/stat.h has the S_IF* constants but not the POSIX S_IS* macros.
#ifndef S_ISDIR
#define S_ISDIR(m) ((m) & _S_IFDIR)
#endif
#ifndef S_ISREG
#define S_ISREG(m) ((m) & _S_IFREG)
#endif
#endif

// Default overall/read timeout in seconds for HTTP client calls, aligned with
// the httpx/requests convention. Callers override per-request via the
// `timeout` / `connectTimeout` keyword arguments.
static const double kHttpDefaultTimeoutSec = 5.0;

// Returns the numeric second value of a timeout slot (int/float). An absent
// (void) slot keeps the module default; any other type is a TypeError
// (strict typing) - silently falling back would hide a mistyped
// `timeout="abc"`.
static double HttpTimeoutSeconds(LangModuleApi *api, const LangSlot &slot, const char *verb) {
  if (slot.type == LANG_SLOT_VOID) {
    return kHttpDefaultTimeoutSec;
  }
  if (slot.type == LANG_SLOT_INT) {
    return static_cast<double>(slot.value.intVal);
  }
  if (slot.type == LANG_SLOT_FLOAT) {
    return slot.value.floatVal;
  }
  std::string msg = std::string(verb) + ": timeout must be a number (seconds)";
  api->ThrowTypedError(api, "TypeError", msg.c_str());
  return kHttpDefaultTimeoutSec;
}

// Reads the TLS keyword arguments shared by every request verb: `verify`
// (bool, default true - certificate verification is on by
// default) and `caBundle` (path to a CA bundle file, default none). Absent
// (void) slots keep the defaults.
static void HttpVerifyKwArgs(LangSlot *args, int argc, int verifyIdx, int caBundleIdx, bool &verifyPeer,
                             std::string &caBundle) {
  if (argc > verifyIdx && args[verifyIdx].type == LANG_SLOT_BOOL) {
    verifyPeer = args[verifyIdx].value.boolVal;
  }
  if (argc > caBundleIdx && args[caBundleIdx].type == LANG_SLOT_STRING) {
    caBundle = args[caBundleIdx].value.strVal;
  }
}

// Per-call cleanup functions passed to CoroBlockWithCleanup. VM shutdown
// invokes these for HeapFrames abandoned in CORO_WAITING state, freeing the
// native contexts that would otherwise leak at process exit.
static void HttpContextCleanup(void *ctx) { HttpContextFree(static_cast<HttpContext *>(ctx)); }

static void HttpResumeCoro(void *api, void *hf, void *ioContext) {
  auto *langApi = static_cast<LangModuleApi *>(api);
  langApi->CoroUnblock(langApi, hf, ioContext);
  langApi->StopEventLoop();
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
    // typed exception contract (DnsError, ConnectionRefused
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

// Throw the typed request failure:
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
  if (errClass == kHttpErrTls) {
    // TLS setup never got far enough to verify anything: a caBundle named by
    // the request could not be loaded (fail-closed, no request sent). Other
    // TLS failures are handshake/verification failures against the target.
    const char *msg = errcode == -ERR_NEW_SSL_CTX ? "http request: TLS setup failed (caBundle could not be loaded)"
                                                  : "http request: TLS certificate verification failed";
    LangSlot hostVal = api->MakeString(host.c_str());
    LangSlot portVal = api->MakeInt(port);
    const char *names[] = {"peerHost", "peerPort"};
    LangSlot vals[] = {hostVal, portVal};
    api->ThrowTypedErrorEx(api, "VerifyError", msg, names, vals, 2);
    return;
  }
  LangSlot errnoVal = api->MakeInt(errcode);
  const char *names[] = {"errno"};
  api->ThrowTypedErrorEx(api, "OSError", "http request failed", names, &errnoVal, 1);
}

// Throw the typed request failure recorded on a coroutine-resumed context,
// Frees the context BEFORE throwing (the throw unwinds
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
// Response object construction helpers.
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
  // The http module owns its json dependency: load json on demand so
  // Response.json() works without the user importing json first.
  api->EnsureNativeModuleLoaded(api, "json");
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

  api->RegisterObjectMethodN(api, obj.value.objVal, "bytes", HttpResponseBytes, 0, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "json", HttpResponseJson, 0, nullptr);
  api->RegisterObjectMethodN(api, obj.value.objVal, "__finalize", HttpResponseFinalize, 0, nullptr);

  hlogd("[HttpAdapter] making response: status=%d bodyLen=%ld contentType=%s", status, bodyLen, contentType);
  return obj;
}

LangSlot HttpGet(LangModuleApi *api, LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Request failed before any HTTP response: throw the typed exception
    // The transport failure throws its typed exception instead of returning a null response.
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
  bool verifyPeer = true;
  std::string caBundle;
  if (argc >= 2) {
    timeoutSec = HttpTimeoutSeconds(api, args[1], "http.get");
  }
  if (argc >= 3) {
    connectTimeoutSec = HttpTimeoutSeconds(api, args[2], "http.get");
  }
  HttpVerifyKwArgs(args, argc, 3, 4, verifyPeer, caBundle);
  if (url == nullptr) {
    // argument type mismatches throw TypeError.
    api->ThrowTypedError(api, "TypeError", "http.get requires (url: str[, timeout: num[, connectTimeout: num]])");
    return api->MakeVoid();
  }

  hlogd("[HttpAdapter] GET %s timeout=%.1fs connectTimeout=%.1fs verify=%d", url, timeoutSec, connectTimeoutSec,
        (int)verifyPeer);

  ctx = HttpContextNew();
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->timeoutSec = timeoutSec;

  HttpHvGetAsync(url, timeoutSec, connectTimeoutSec, verifyPeer, caBundle.c_str(), api, HttpOnResponse, ctx);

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
    // The transport failure throws its typed exception instead of returning a null response. This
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
      // live in a local). A callback returning false aborts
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
          LangSlot chunkSlot = api->MakeBytes(api, chunk.data(), (int)chunk.size());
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
        // Same orphaned-wakeup drain as the done||abort path below: the
        // worker may have posted a final chunk wakeup (or a rejected-wait
        // retry) while this resume was executing the throwing chunkCb. With
        // active already false the drained wakeups release themselves and
        // the shared state instead of lingering in the posted queue.
        api->ProcessPosts();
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
        api->ProcessPosts();
        if (!errorMsg.empty()) {
          // Request failed before any response head was received: nothing to
          // return a Response from. Throw the typed exception SPEC
          // sec.12.3.3 promises instead of silently returning void.
          hloge("[HttpAdapter] streaming failed: %s", errorMsg.c_str());
          ThrowHttpError(api, errClass, errcode, errHost, errPort, timeoutSec);
          return api->MakeVoid();  // unreachable: ThrowHttpError always throws
        }
        if (abort) {
          // a chunkCb returning false aborts the stream and
          // http.post returns the partial Response (body = delivered prefix).
          hlogw("[HttpAdapter] streaming aborted; returning partial Response bodyLen=%d", (int)body.size());
        }
        hlogi("[HttpAdapter] streaming POST done bodyLen=%d status=%d", (int)body.size(), streamStatus);
        // Build a Response object with the real streamed body + status +
        // headers captured by the worker (any HTTP status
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
        api->RegisterObjectMethodN(api, streamObj.value.objVal, "bytes", HttpResponseBytes, 0, nullptr);
        api->RegisterObjectMethodN(api, streamObj.value.objVal, "json", HttpResponseJson, 0, nullptr);
        api->RegisterObjectMethodN(api, streamObj.value.objVal, "__finalize", HttpResponseFinalize, 0, nullptr);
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
  } else if (argc >= 2 && args[1].type == LANG_SLOT_BYTES) {
    // A bytes body is sent byte-for-byte (NUL bytes included), matching the
    // http.request contract.
    const auto *buf = static_cast<const LangBytesBuffer *>(args[1].value.ptrVal);
    postBody = buf->data;
    postLen = (int)buf->len;
  }
  if (argc >= 5) {
    timeoutSec = HttpTimeoutSeconds(api, args[4], "http.post");
  }
  if (argc >= 6) {
    connectTimeoutSec = HttpTimeoutSeconds(api, args[5], "http.post");
  }
  bool verifyPeer = true;
  std::string caBundle;
  HttpVerifyKwArgs(args, argc, 6, 7, verifyPeer, caBundle);
  if (url == nullptr || postBody == nullptr) {
    // argument type mismatches throw TypeError.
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
    s->isShuttingDown = api->IsVmShuttingDown;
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
                          verifyPeer, caBundle.c_str(), *ssp);

    for (const auto &h : headers) {
      free((void *)h.name);
      free((void *)h.value);
    }

    api->CoroBlockWithCleanup(api, ctx, HttpContextCleanup);
    return api->MakeVoid();
  }

  // ===== Normal (non-streaming) mode =====
  hlogd("[HttpAdapter] POST %s bodyLen=%d timeout=%.1fs headers=%d", url, postLen, timeoutSec, (int)headers.size());
  HttpHvPostAsync(url, postBody, postLen, headers.data(), (int)headers.size(), timeoutSec, connectTimeoutSec,
                  verifyPeer, caBundle.c_str(), api, HttpOnResponse, ctx);

  for (const auto &h : headers) {
    free((void *)h.name);
    free((void *)h.value);
  }

  api->CoroBlockWithCleanup(api, ctx, HttpContextCleanup);
  return api->MakeVoid();
}

// ========== HTTP server (http.server / Server.serve / Server.stop) ==========
// One blocking entry point per server instance. http.server() binds and
// returns a handle immediately (synchronous); Server.serve() parks the calling
// coroutine until the server stops (dual-mode); Server.stop() initiates a
// graceful shutdown and returns immediately (synchronous). Requests are
// handled by independent per-request coroutines spawned on the scheduler -
// the serve coroutine is never woken per request, so serve works identically
// on the legacy single-worker runtime and the parallel M:N runtime.

struct HttpServerData;

// CoroBlockWithCleanup payload for a parked serve() call.
struct HttpServerCtx {
  HttpServerData *data;
};

struct HttpServerData {
  uint64_t id{0};                    // registry key (also stored on the handle object)
  void *queueServer{nullptr};        // HttpHvServeQueue handle (nulled at close)
  LangModuleApi *langApi{nullptr};   // session-stable original api (vtable only)
  LangSlot handlerFunc;              // MakeFunction ref (VM-owned closure)
  void *selfObj{nullptr};            // the Server object (RetainObject-pinned)
  HttpServerCtx *serveCtx{nullptr};  // non-null while a serve() is parked
  void *serveCoro{nullptr};          // parked serve coroutine handle
  std::atomic<bool> stopping{false};
  std::atomic<int> inFlight{0};  // spawned-but-unfinished handler coroutines
  // Live SSE streams (weak refs: ended/responded requests drop out). The
  // graceful stop force-ends whatever is still live so it cannot block the
  // drain. Multiple concurrent streams are supported (per-request context).
  std::mutex streamMtx;
  std::vector<std::weak_ptr<HttpQueueRequest>> activeStreams;
};

// Register a freshly started SSE stream and prune expired entries. Called
// from the handler-completion path (VM thread).
static void HttpServerTrackStream(HttpServerData *data, const HttpQueueRequestPtr &req) {
  std::lock_guard<std::mutex> lock(data->streamMtx);
  data->activeStreams.erase(std::remove_if(data->activeStreams.begin(), data->activeStreams.end(),
                                           [](const std::weak_ptr<HttpQueueRequest> &wp) { return wp.expired(); }),
                            data->activeStreams.end());
  data->activeStreams.push_back(req);
}

// Force-end every still-live stream of this server (graceful stop path).
// HttpHvStreamEnd is idempotent, so a stream that ended concurrently is a
// no-op; the request object is released when its last shared reference drops.
static void HttpServerForceEndStreams(HttpServerData *data) {
  std::vector<HttpQueueRequestPtr> live;
  {
    std::lock_guard<std::mutex> lock(data->streamMtx);
    for (auto &wp : data->activeStreams) {
      if (auto sp = wp.lock()) {
        live.push_back(std::move(sp));
      }
    }
    data->activeStreams.clear();
  }
  for (auto &req : live) {
    HttpHvStreamEnd(req);
  }
}

static std::mutex g_serversMutex;
static std::vector<HttpServerData *> g_servers;
static uint64_t g_serverIdSeq = 0;

static LangSlot HttpServerServe(LangModuleApi *api, LangSlot *args, int argc);
static LangSlot HttpServerStop(LangModuleApi *api, LangSlot *args, int argc);

static void HttpServerDataTeardown(HttpServerData *data);
static void HttpServerBeginStop(HttpServerData *data);
static void HttpServerMaybeFinishStop(HttpServerData *data);

// Registry lookup: the Server handle object carries its id as an attribute,
// so a destroyed (stopped) server's entry stays resolvable and a GC-reused
// object address can never false-match a stale pointer.
static HttpServerData *HttpServerDataFor(LangModuleApi *api, void *obj) {
  if (obj == nullptr) {
    return nullptr;
  }
  LangSlot idSlot = api->GetAttr(api, obj, "__srvId");
  if (idSlot.type != LANG_SLOT_INT) {
    return nullptr;
  }
  uint64_t id = (uint64_t)idSlot.value.intVal;
  std::lock_guard<std::mutex> lock(g_serversMutex);
  for (auto *d : g_servers) {
    if (d->id == id) {
      return d;
    }
  }
  return nullptr;
}

// Release the server resources (hv server, handler ref, handle pin). The
// registry entry itself stays until the shutdown sweep: a serve() call that
// was queued but not yet parked resolves the stopped entry and returns void
// instead of failing, and the id-keyed lookup cannot be fooled by a GC-reused
// object address.
static void HttpServerDataTeardown(HttpServerData *data) {
  if (data == nullptr) {
    return;
  }
  if (data->queueServer != nullptr) {
    HttpHvClose(data->queueServer);
    data->queueServer = nullptr;
  }
  if (data->handlerFunc.type == LANG_SLOT_FUNCTION) {
    // Release the VM-owned closure retain together with the opaque reference.
    data->langApi->FreeFunction(data->langApi, data->handlerFunc);
    data->handlerFunc.value.ptrVal = nullptr;
  }
  if (data->selfObj != nullptr) {
    data->langApi->ReleaseObject(data->langApi, data->selfObj);
    data->selfObj = nullptr;
  }
  delete data->serveCtx;
  data->serveCtx = nullptr;
  data->serveCoro = nullptr;
}

// VM-shutdown sweep: close every live server. Parked serve coroutines are
// abandoned by the VM teardown right after this (their CoroBlockWithCleanup
// cleanup sees the nulled queueServer and only frees the ctx), so no
// CoroUnblock is attempted here - the VM thread no longer pumps the loop.
static void HttpServersShutdownAll() {
  std::vector<HttpServerData *> servers;
  {
    std::lock_guard<std::mutex> lock(g_serversMutex);
    servers.swap(g_servers);
  }
  for (auto *data : servers) {
    if (data->queueServer != nullptr) {
      HttpHvClose(data->queueServer);
      data->queueServer = nullptr;
    }
    if (data->handlerFunc.type == LANG_SLOT_FUNCTION) {
      data->langApi->FreeFunction(data->langApi, data->handlerFunc);
      data->handlerFunc.value.ptrVal = nullptr;
    }
    if (data->selfObj != nullptr) {
      data->langApi->ReleaseObject(data->langApi, data->selfObj);
      data->selfObj = nullptr;
    }
    delete data->serveCtx;
    data->serveCtx = nullptr;
    delete data;
  }
}

// Chained module __finalize: marshal sweep (worker join + pending frees)
// followed by the server-registry sweep.
LangSlot HttpModuleFinalize(LangModuleApi *api, LangSlot *args, int argc) {
  (void)HttpHvPendingMarshalSweep(api, args, argc);
  HttpServersShutdownAll();
  return api->MakeVoid();
}

// Finalize the response for a finished handler invocation. 'faulted' means
// the handler coroutine died with an uncaught exception -> 500. Returns true
// when the handler asked the server to stop (returned false, or a response
// dict with stop=true).
static bool HttpApplyHandlerResult(LangModuleApi *api, HttpServerData *data, const HttpQueueRequestPtr &req,
                                   LangSlot &result, bool faulted) {
  int statusCode = 200;
  const char *responseBody = "";
  int responseBodyLen = 0;
  const char *contentType = "text/plain";
  bool isStream = false;
  bool stopRequested = false;

  if (faulted) {
    statusCode = 500;
    responseBody = "Internal Server Error";
    responseBodyLen = (int)strlen(responseBody);
    contentType = "text/plain";
  } else if (result.type == LANG_SLOT_BOOL) {
    // Stop signal: respond 204 and shut the server down gracefully.
    if (!result.value.boolVal) {
      statusCode = 204;
      responseBody = "";
      responseBodyLen = 0;
      stopRequested = true;
    }
  } else if (result.type == LANG_SLOT_STRING) {
    responseBody = result.value.strVal;
    responseBodyLen = (int)LangSlotStrLen(&result);
  } else if (result.type == LANG_SLOT_OBJECT) {
    LangSlot stopVal = api->GetAttr(api, result.value.objVal, "stop");
    if (stopVal.type == LANG_SLOT_BOOL && stopVal.value.boolVal) {
      stopRequested = true;
    }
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
      responseBodyLen = (int)LangSlotStrLen(&bodyVal);
    } else if (bodyVal.type == LANG_SLOT_BYTES) {
      // A bytes body is the binary-faithful response shape: it goes out
      // byte-for-byte (NUL bytes included) instead of being cut at the first
      // NUL of a string conversion.
      const auto *buf = static_cast<const LangBytesBuffer *>(bodyVal.value.ptrVal);
      responseBody = buf->data;
      responseBodyLen = (int)buf->len;
    }
    LangSlot ctVal = api->GetAttr(api, result.value.objVal, "contentType");
    if (ctVal.type == LANG_SLOT_STRING) {
      contentType = ctVal.value.strVal;
    }
  } else if (result.type == LANG_SLOT_VOID) {
    statusCode = 204;
    responseBody = "";
    responseBodyLen = 0;
  }

  if (isStream) {
    // Streaming response (SSE): keep the connection open. Each request owns
    // its stream via req["stream"] (write/end methods); multiple streams run
    // concurrently. Writes issued before this start are buffered in the
    // request and flushed here in order.
    HttpHvStreamStart(req, statusCode, contentType);
    HttpServerTrackStream(data, req);
  } else {
    HttpHvRespondRequest(req, statusCode, responseBody, responseBodyLen, contentType);
  }
  return stopRequested;
}

// Native state behind a per-request stream handle (req["stream"]): keeps the
// request alive as long as the object is reachable. Freed by the object's
// __finalize.
struct HttpStreamCtx {
  HttpQueueRequestPtr req;
};

// Locate the stream state of the receiver object (namespaceObj is set to the
// receiver when a method is called as obj.method(...)).
static HttpStreamCtx *HttpStreamCtxOf(LangModuleApi *api) {
  LangSlot slot = api->GetAttr(api, api->namespaceObj, "__ctx");
  if (slot.type != LANG_SLOT_PTR || slot.value.ptrVal == nullptr) {
    return nullptr;
  }
  return static_cast<HttpStreamCtx *>(slot.value.ptrVal);
}

LangSlot HttpStreamObjWrite(LangModuleApi *api, LangSlot *args, int argc) {
  HttpStreamCtx *sctx = HttpStreamCtxOf(api);
  if (sctx == nullptr || sctx->req == nullptr) {
    api->ThrowTypedError(api, "OSError", "stream.write: stream is no longer available");
    return api->MakeVoid();
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "stream.write requires a string argument");
    return api->MakeVoid();
  }
  const char *data = args[0].value.strVal;
  int dataLen = (int)strlen(data);
  hlogd("[HttpAdapter] stream.write %d bytes", dataLen);
  if (!HttpHvStreamWrite(sctx->req, data, dataLen)) {
    api->ThrowTypedError(api, "OSError", "stream.write: stream already ended");
    return api->MakeVoid();
  }
  return api->MakeVoid();
}

LangSlot HttpStreamObjEnd(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  HttpStreamCtx *sctx = HttpStreamCtxOf(api);
  if (sctx == nullptr || sctx->req == nullptr) {
    api->ThrowTypedError(api, "OSError", "stream.end: stream is no longer available");
    return api->MakeVoid();
  }
  hlogi("[HttpAdapter] stream.end");
  HttpHvStreamEnd(sctx->req);
  return api->MakeVoid();
}

LangSlot HttpStreamObjFinalize(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  LangSlot slot = api->GetAttr(api, api->namespaceObj, "__ctx");
  if (slot.type == LANG_SLOT_PTR && slot.value.ptrVal != nullptr) {
    delete static_cast<HttpStreamCtx *>(slot.value.ptrVal);
    api->SetAttr(api, api->namespaceObj, "__ctx", api->MakePtr(nullptr));
  }
  return api->MakeVoid();
}

// Build a request dict from an HttpQueueRequest
static LangSlot BuildRequestDict(LangModuleApi *api, const HttpQueueRequestPtr &req) {
  LangSlot dict = api->MakeDict(api);

  // method
  {
    LangSlot key = api->MakeString("method");
    LangSlot val = api->MakeString(HttpHvRequestMethod(req));
    api->DictPut(api, &dict, key, val);
  }

  // path (query string split off: route matching keys on the bare path) and
  // query (everything after '?', not decoded).
  {
    const char *rawPath = HttpHvRequestPath(req);
    const char *qpos = rawPath != nullptr ? strchr(rawPath, '?') : nullptr;
    std::string barePath =
      qpos != nullptr ? std::string(rawPath, (size_t)(qpos - rawPath)) : std::string(rawPath ? rawPath : "");
    std::string query = qpos != nullptr ? std::string(qpos + 1) : std::string();
    LangSlot key = api->MakeString("path");
    LangSlot val = api->MakeString(barePath.c_str());
    api->DictPut(api, &dict, key, val);
    LangSlot qkey = api->MakeString("query");
    LangSlot qval = api->MakeString(query.c_str());
    api->DictPut(api, &dict, qkey, qval);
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

  // Per-request stream handle (SSE): a native object with
  // write/end methods bound to this request's connection. Created for every
  // request; unless the handler turns the response into a stream by
  // returning {stream:true} the handle stays inert (writes throw once the
  // plain response closed the request).
  {
    LangSlot streamObj = api->MakeObject(api);
    auto *sctx = new HttpStreamCtx{req};
    api->SetAttr(api, streamObj.value.objVal, "__ctx", api->MakePtr(sctx));
    api->RegisterObjectMethodN(api, streamObj.value.objVal, "write", (LangNativeFunc)HttpStreamObjWrite, 1, nullptr);
    api->RegisterObjectMethodN(api, streamObj.value.objVal, "end", (LangNativeFunc)HttpStreamObjEnd, 0, nullptr);
    api->RegisterObjectMethodN(api, streamObj.value.objVal, "__finalize", (LangNativeFunc)HttpStreamObjFinalize, 0,
                               nullptr);
    api->DictPut(api, &dict, api->MakeString("stream"), streamObj);
  }

  return dict;
}

// Runs on the VM event loop thread (posted by the libhv loop thread):
// dequeues every pending request and spawns a handler coroutine per request.
// During a graceful stop the remaining queued requests are still processed
// (that IS the drain); new requests are already rejected by HttpHvStopAccept.
static void HttpProcessQueuedRequests(void *rawCtx) {
  auto *data = static_cast<HttpServerData *>(rawCtx);
  auto *api = data->langApi;  // session-stable original api (vtable only)

  while (true) {
    HttpQueueRequestPtr req = HttpHvDequeueRequest(data->queueServer);
    if (req == nullptr) {
      break;
    }
    LangSlot reqDict = BuildRequestDict(api, req);
    // The dict copied what it needs (method/path/body/headers + the stream
    // handle); release the raw payload copies so a large request body is not
    // held twice until the dict is collected.
    HttpHvRequestReleasePayload(req);

    struct SpawnCtx {
      LangModuleApi *api;
      HttpQueueRequestPtr req;
      HttpServerData *data;
    };
    auto *sc = new SpawnCtx{api, req, data};
    data->inFlight.fetch_add(1, std::memory_order_acq_rel);
    api->SpawnFunctionCoro(api, data->handlerFunc, &reqDict, 1, sc, [](void *userData, LangSlot *result, bool faulted) {
      auto *sc2 = static_cast<SpawnCtx *>(userData);
      bool stopRequested = HttpApplyHandlerResult(sc2->api, sc2->data, sc2->req, *result, faulted);
      if (stopRequested) {
        HttpServerBeginStop(sc2->data);
      }
      int remaining = sc2->data->inFlight.fetch_sub(1, std::memory_order_acq_rel) - 1;
      if (sc2->data->stopping.load(std::memory_order_acquire) && remaining == 0) {
        HttpServerMaybeFinishStop(sc2->data);
      }
      delete sc2;
    });
  }
  if (data->stopping.load(std::memory_order_acquire) && data->inFlight.load(std::memory_order_acquire) == 0 &&
      HttpHvPendingCount(data->queueServer) == 0) {
    HttpServerMaybeFinishStop(data);
  }
}

static void HttpServerDoWakeup(void *ctx) {
  auto *data = static_cast<HttpServerData *>(ctx);
  auto *api = data->langApi;
  // Post the request processing to the VM event loop (main thread): the
  // callback builds request dicts and spawns handler coros.
  api->PostEventLoopCallback(HttpProcessQueuedRequests, data);
}

// Graceful stop step 1 (called from any ALang context): reject new requests,
// force-end every still-live SSE stream, keep draining what is already in
// flight. When nothing is in flight and nothing is queued the libhv server
// is closed SYNCHRONOUSLY so the port is free before stop() returns
// (immediate rebind works). Otherwise the finish is posted to the event loop
// after the drain.
static void HttpServerBeginStop(HttpServerData *data) {
  bool already = data->stopping.exchange(true, std::memory_order_acq_rel);
  if (already) {
    return;
  }
  // Force-end all live SSE streams so they cannot block the drain. Each
  // request is closed (writes throw afterwards); the objects are released
  // when their last shared reference drops.
  HttpServerForceEndStreams(data);
  if (data->queueServer != nullptr) {
    HttpHvStopAccept(data->queueServer);
  }
  if (data->queueServer != nullptr && data->inFlight.load(std::memory_order_acquire) == 0 &&
      HttpHvPendingCount(data->queueServer) == 0) {
    // Empty drain: close inline (port freed synchronously).
    HttpHvClose(data->queueServer);
    data->queueServer = nullptr;
    if (data->serveCtx != nullptr && data->serveCoro != nullptr) {
      // Data stays alive until the resumed serve() tears it down.
      data->langApi->CoroUnblock(data->langApi, data->serveCoro, data->serveCtx);
    } else {
      HttpServerDataTeardown(data);
    }
    return;
  }
  HttpServerMaybeFinishStop(data);
}

// Graceful stop step 2: once nothing is in flight and nothing is queued,
// close the libhv server (frees the port) and wake the parked serve().
// Runs on the VM event loop thread via PostEventLoopCallback.
static void HttpServerFinishStop(void *rawCtx) {
  auto *data = static_cast<HttpServerData *>(rawCtx);
  if (data->queueServer != nullptr) {
    HttpHvClose(data->queueServer);
    data->queueServer = nullptr;
  }
  if (data->serveCtx != nullptr && data->serveCoro != nullptr) {
    // Data stays alive until the resumed serve() tears it down.
    data->langApi->CoroUnblock(data->langApi, data->serveCoro, data->serveCtx);
  } else {
    // Nobody parked in serve(): tear down here (un-served stop).
    HttpServerDataTeardown(data);
  }
}

static void HttpServerMaybeFinishStop(HttpServerData *data) {
  if (!data->stopping.load(std::memory_order_acquire)) {
    return;
  }
  if (data->inFlight.load(std::memory_order_acquire) != 0) {
    return;
  }
  if (data->queueServer != nullptr && HttpHvPendingCount(data->queueServer) != 0) {
    return;  // queued-but-unprocessed requests still draining
  }
  auto *api = data->langApi;
  api->PostEventLoopCallback(HttpServerFinishStop, data);
}

// serve() ctx cleanup (VM shutdown while parked): the sweep already closed
// and destroyed the server data - free only the ctx shell.
static void HttpServerServeCtxCleanup(void *ctx) {
  auto *ctxp = static_cast<HttpServerCtx *>(ctx);
  if (ctxp == nullptr) {
    return;
  }
  if (ctxp->data != nullptr) {
    ctxp->data->serveCtx = nullptr;
    ctxp->data->serveCoro = nullptr;
  }
  delete ctxp;
}

// Cancel-time abandonment of a parked serve(): the serve coroutine will
// never resume, so the serving marker must be released now (a stop() or a
// second serve() afterwards must see a free server, not unblock a dead
// coroutine or reject with "already being served"). Cancelling the serving
// loop acts as an implicit graceful stop: accept closes, in-flight requests
// drain, and the server object stays reusable.
static void HttpServerServeCtxAbandon(void *ctx) {
  auto *ctxp = static_cast<HttpServerCtx *>(ctx);
  if (ctxp == nullptr) {
    return;
  }
  HttpServerData *data = ctxp->data;
  ctxp->data = nullptr;
  delete ctxp;
  if (data == nullptr) {
    return;
  }
  data->serveCtx = nullptr;
  data->serveCoro = nullptr;
  HttpServerBeginStop(data);
}

// http.server(host, port, handler): synchronous constructor. Binds
// immediately (bind failure -> OSError) and returns the Server handle.
LangSlot HttpServerNew(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 3 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT ||
      args[2].type != LANG_SLOT_FUNCTION) {
    api->ThrowTypedError(api, "TypeError", "http.server requires (host: str, port: int, handler: fn)");
    return api->MakeVoid();
  }
  const char *host = args[0].value.strVal;
  int port = (int)args[1].value.intVal;
  // Optional TLS: cert= + key= switch the listener to
  // https (both must be provided together).
  const char *certFile = nullptr;
  const char *keyFile = nullptr;
  if (argc >= 4 && args[3].type == LANG_SLOT_STRING) {
    certFile = args[3].value.strVal;
  }
  if (argc >= 5 && args[4].type == LANG_SLOT_STRING) {
    keyFile = args[4].value.strVal;
  }
  if ((certFile != nullptr) != (keyFile != nullptr)) {
    api->ThrowTypedError(api, "TypeError", "http.server: cert and key must be provided together");
    return api->MakeVoid();
  }

  auto *data = new HttpServerData();
  data->langApi = api;
  data->handlerFunc = api->MakeFunction(api, args[2]);
  if (data->handlerFunc.type != LANG_SLOT_FUNCTION) {
    hloge("[HttpAdapter] server: invalid handler function");
    delete data;
    api->ThrowTypedError(api, "TypeError", "http.server: handler must be a function");
    return api->MakeVoid();
  }

  data->queueServer = HttpHvServeQueue(host, port, HttpServerDoWakeup, data, certFile, keyFile);
  if (data->queueServer == nullptr) {
    // bind failure (port in use, EADDRINUSE) -> OSError,
    // thrown synchronously from the constructor.
    hloge("[HttpAdapter] server start failed %s:%d", host, port);
    api->FreeFunction(api, data->handlerFunc);
    delete data;
    api->ThrowTypedError(api, "OSError", "http.server: failed to bind/listen (port in use?)");
    return api->MakeVoid();
  }

  // Build the Server handle object with serve()/stop() methods. The id
  // attribute keys the registry lookup (stable across GC address reuse).
  {
    std::lock_guard<std::mutex> lock(g_serversMutex);
    data->id = ++g_serverIdSeq;
    g_servers.push_back(data);
  }
  LangSlot obj = api->MakeObject(api);
  data->selfObj = obj.value.objVal;
  api->RetainObject(api, data->selfObj);  // server outlives the user's handle
  api->SetAttr(api, data->selfObj, "__srvId", api->MakeInt((int64_t)data->id));
  api->RegisterObjectMethodN(api, data->selfObj, "serve", (LangNativeFunc)HttpServerServe, 0, nullptr);
  api->RegisterObjectMethodN(api, data->selfObj, "stop", (LangNativeFunc)HttpServerStop, 0, nullptr);

  hlogi("[HttpAdapter] server created %s:%d", host, port);
  return obj;
}

// Server.serve(): dual-mode. Parks the calling coroutine until the server
// stops (stop() initiated or process exit); returns void. Embedded runs with
// no coroutine drive the blocking-dequeue loop instead.
static LangSlot HttpServerServe(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  auto *data = HttpServerDataFor(api, api->namespaceObj);
  if (data == nullptr) {
    api->ThrowTypedError(api, "TypeError", "Server.serve: unknown server object");
    return api->MakeVoid();
  }
  if (data->queueServer == nullptr) {
    // Already stopped: nothing to wait for.
    return api->MakeVoid();
  }

  if (api->heapFrame == nullptr) {
    // Embedded run without coroutines: synchronous blocking-dequeue loop on
    // the calling thread until the server is closed. Each request is handled
    // synchronously (handler native calls run inline).
    while (true) {
      HttpQueueRequestPtr req = HttpHvDequeueRequestBlocking(data->queueServer);
      if (req == nullptr) {
        break;  // server closed
      }
      LangSlot reqDict = BuildRequestDict(api, req);
      HttpHvRequestReleasePayload(req);
      LangSlot result = api->CallFunction(api, data->handlerFunc, &reqDict, 1);
      if (result.type == LANG_SLOT_OBJECT) {
        api->RetainObject(api, result.value.objVal);
      }
      bool stopRequested = HttpApplyHandlerResult(api, data, req, result, false);
      if (result.type == LANG_SLOT_OBJECT) {
        api->ReleaseObject(api, result.value.objVal);
      }
      if (stopRequested) {
        HttpServerBeginStop(data);
      }
    }
    HttpServerDataTeardown(data);
    return api->MakeVoid();
  }

  if (data->serveCtx != nullptr) {
    // Re-entry after resume (resumeContext set) OR a second serve() call.
    if (api->resumeContext == data->serveCtx) {
      // Normal resume after graceful stop: finalize and return void.
      HttpServerDataTeardown(data);
      return api->MakeVoid();
    }
    api->ThrowTypedError(api, "RuntimeError", "Server.serve: server is already being served");
    return api->MakeVoid();
  }

  auto *ctx = new HttpServerCtx{data};
  data->serveCtx = ctx;
  data->serveCoro = api->heapFrame;
  api->CoroBlockWithCleanup2(api, ctx, HttpServerServeCtxCleanup, HttpServerServeCtxAbandon);
  return api->MakeVoid();
}

// Server.stop(): synchronous, idempotent, non-blocking. Initiates the
// graceful shutdown; the parked serve() resumes once the drain completed.
static LangSlot HttpServerStop(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  auto *data = HttpServerDataFor(api, api->namespaceObj);
  if (data == nullptr) {
    api->ThrowTypedError(api, "TypeError", "Server.stop: unknown server object");
    return api->MakeVoid();
  }
  if (data->queueServer == nullptr) {
    return api->MakeVoid();  // already stopped (idempotent)
  }
  HttpServerBeginStop(data);
  return api->MakeVoid();
}

// http.staticFile(req, rootDir): synchronous helper for handler-mode static
// file serving. Resolves req.path against rootDir with lexical traversal
// protection, guesses the MIME type from the extension, and returns a
// response dict ({status, body, contentType}) ready to be returned from a
// handler. Directory requests resolve to index.html; missing files return
// 404.
static void HttpStaticPathDecode(const std::string &in, std::string &out) {
  out.clear();
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] == '%' && i + 2 < in.size()) {
      auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') {
          return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
          return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F') {
          return c - 'A' + 10;
        }
        return -1;
      };
      int hi = hex(in[i + 1]);
      int lo = hex(in[i + 2]);
      if (hi >= 0 && lo >= 0) {
        out.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    out.push_back(in[i]);
  }
}

// Lexically normalize "." and ".." segments; returns false when the path
// escapes above the root.
static bool HttpStaticNormalize(const std::vector<std::string> &segs, std::vector<std::string> &out) {
  out.clear();
  for (const auto &seg : segs) {
    if (seg.empty() || seg == ".") {
      continue;
    }
    if (seg == "..") {
      if (out.empty()) {
        return false;
      }
      out.pop_back();
      continue;
    }
    out.push_back(seg);
  }
  return true;
}

static const char *HttpStaticMimeType(const std::string &path) {
  auto endsWith = [&path](const char *suffix) {
    size_t n = std::strlen(suffix);
    return path.size() >= n && path.compare(path.size() - n, n, suffix) == 0;
  };
  if (endsWith(".html") || endsWith(".htm")) {
    return "text/html";
  }
  if (endsWith(".css")) {
    return "text/css";
  }
  if (endsWith(".js") || endsWith(".mjs")) {
    return "application/javascript";
  }
  if (endsWith(".json")) {
    return "application/json";
  }
  if (endsWith(".png")) {
    return "image/png";
  }
  if (endsWith(".jpg") || endsWith(".jpeg")) {
    return "image/jpeg";
  }
  if (endsWith(".gif")) {
    return "image/gif";
  }
  if (endsWith(".svg")) {
    return "image/svg+xml";
  }
  if (endsWith(".ico")) {
    return "image/x-icon";
  }
  if (endsWith(".txt") || endsWith(".md")) {
    return "text/plain";
  }
  if (endsWith(".xml")) {
    return "application/xml";
  }
  if (endsWith(".pdf")) {
    return "application/pdf";
  }
  if (endsWith(".wasm")) {
    return "application/wasm";
  }
  if (endsWith(".woff")) {
    return "font/woff";
  }
  if (endsWith(".woff2")) {
    return "font/woff2";
  }
  if (endsWith(".mp3")) {
    return "audio/mpeg";
  }
  if (endsWith(".mp4")) {
    return "video/mp4";
  }
  return "application/octet-stream";
}

LangSlot HttpStaticFile(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_OBJECT || args[1].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "http.staticFile requires (req: dict, rootDir: str)");
    return api->MakeVoid();
  }
  LangSlot pathSlot = api->GetAttr(api, args[0].value.objVal, "path");
  if (pathSlot.type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "http.staticFile: req.path must be a string");
    return api->MakeVoid();
  }

  std::string urlPath = pathSlot.value.strVal;
  auto qpos = urlPath.find('?');
  if (qpos != std::string::npos) {
    urlPath = urlPath.substr(0, qpos);
  }
  std::string decoded;
  HttpStaticPathDecode(urlPath, decoded);

  // Split + lexically normalize; reject traversal escapes.
  std::vector<std::string> segs;
  size_t start = 0;
  while (start <= decoded.size()) {
    size_t slash = decoded.find('/', start);
    if (slash == std::string::npos) {
      segs.push_back(decoded.substr(start));
      break;
    }
    segs.push_back(decoded.substr(start, slash - start));
    start = slash + 1;
  }
  std::vector<std::string> norm;
  std::string fsPath = args[1].value.strVal;
  if (!HttpStaticNormalize(segs, norm)) {
    fsPath.clear();  // escaped the root -> 404 (never serve outside rootDir)
  } else {
    for (const auto &seg : norm) {
      fsPath += "/";
      fsPath += seg;
    }
  }

  bool isDir = false;
  if (!fsPath.empty()) {
    struct stat st;
    if (::stat(fsPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
      isDir = true;
    }
  }
  if (isDir) {
    // Directory request: resolve to index.html (no listing).
    std::string idx = fsPath + (fsPath.back() == '/' ? "" : "/") + "index.html";
    fsPath = idx;
  }

  if (!fsPath.empty()) {
    // A NUL byte truncates at the syscall boundary and would silently serve
    // a different name than the URL asked for - refuse instead.
    if (fsPath.find('\0') != std::string::npos) {
      fsPath.clear();
    }
  }
  if (!fsPath.empty()) {
    // Root containment: the file must resolve inside the root after symlink
    // resolution. A symlink planted inside rootDir pointing at an arbitrary
    // file is exactly the "escaped the root" shape the lexical guard above
    // exists for - it must 404 the same way.
    std::error_code rootEc;
    std::filesystem::path realRoot =
      std::filesystem::weakly_canonical(std::filesystem::u8path(args[1].value.strVal), rootEc);
    std::error_code fileEc;
    std::filesystem::path realFile = std::filesystem::weakly_canonical(std::filesystem::u8path(fsPath), fileEc);
    if (rootEc || fileEc) {
      fsPath.clear();  // unresolvable root or file -> 404
    } else {
      // u8string() yields std::u8string under the MSVC C++20 arm and
      // std::string under the POSIX C++17 arm; the iterator-pair copy
      // normalizes both to a narrow UTF-8 buffer.
      auto rootBytes = realRoot.u8string();
      auto fileBytes = realFile.u8string();
      std::string rootStr(rootBytes.begin(), rootBytes.end());
      std::string fileStr(fileBytes.begin(), fileBytes.end());
      if (rootStr.empty() || fileStr.empty()) {
        fsPath.clear();
      } else {
        if (rootStr.back() != std::filesystem::path::preferred_separator) {
          rootStr += std::filesystem::path::preferred_separator;
        }
        if (fileStr.compare(0, rootStr.size(), rootStr) != 0) {
          fsPath.clear();  // resolves outside the root -> 404
        }
      }
    }
  }
  if (!fsPath.empty() && api->EnforceCapability != nullptr) {
    // The served path is computed here from the URL, so the call-boundary
    // gate cannot judge it: enforce fs.read on the resolved file itself.
    api->EnforceCapability(api, "fs.read", fsPath.c_str());
  }

  std::string body;
  bool ok = false;
  if (!fsPath.empty()) {
    // The whole-file read runs inline in a handler coroutine on an executor
    // thread - a large file or a slow/stale NFS handle would stall the
    // executor outside any safepoint accounting. The stream work is pure
    // C++ I/O (no GC-heap access), so it holds a native wait point.
    api->BeginNativeWait(api);
    std::ifstream f(fsPath, std::ios::binary);
    if (f) {
      std::ostringstream ss;
      ss << f.rdbuf();
      body = ss.str();
      ok = true;
    }
    api->EndNativeWait(api);
  }

  LangSlot resp = api->MakeDict(api);
  {
    LangSlot k = api->MakeString("status");
    LangSlot v = api->MakeInt(ok ? 200 : 404);
    api->DictPut(api, &resp, k, v);
  }
  {
    LangSlot k = api->MakeString("body");
    // Binary-faithful body: a bytes value carries the file bytes whole (NUL
    // bytes included). The response-sending path consumes bytes bodies
    // directly, so images and other binary assets are not cut at the first
    // NUL of a string conversion.
    LangSlot v = ok ? api->MakeBytes(api, body.data(), (int)body.size()) : api->MakeString("Not Found");
    api->DictPut(api, &resp, k, v);
  }
  {
    LangSlot k = api->MakeString("contentType");
    LangSlot v = api->MakeString(ok ? HttpStaticMimeType(fsPath) : "text/plain");
    api->DictPut(api, &resp, k, v);
  }
  return resp;
}

// ========== HTTP method helpers with shared header-parsing logic ==========

struct HttpMethodCall {
  const char *url;
  const char *body;
  int bodyLen;
  std::vector<HttpHvHeader> headers;
  double timeoutSec{kHttpDefaultTimeoutSec};
  double connectTimeoutSec{kHttpDefaultTimeoutSec};
  bool verifyPeer{true};
  std::string caBundle;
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
  if (hasBody && args[bodyIdx].type != LANG_SLOT_STRING && args[bodyIdx].type != LANG_SLOT_BYTES) {
    return false;
  }

  call.url = args[urlIdx].value.strVal;
  if (hasBody) {
    if (args[bodyIdx].type == LANG_SLOT_BYTES) {
      const auto *buf = static_cast<const LangBytesBuffer *>(args[bodyIdx].value.ptrVal);
      call.body = buf->data;
      call.bodyLen = (int)buf->len;
    } else {
      call.body = args[bodyIdx].value.strVal;
      call.bodyLen = (int)LangSlotStrLen(&args[bodyIdx]);
    }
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
    call.timeoutSec = HttpTimeoutSeconds(api, args[hdrIdx + 1], "http.request");
  }
  if (argc > hdrIdx + 2) {
    call.connectTimeoutSec = HttpTimeoutSeconds(api, args[hdrIdx + 2], "http.request");
  }

  // TLS keyword arguments (verify, caBundle) follow the timeouts.
  HttpVerifyKwArgs(args, argc, hdrIdx + 3, hdrIdx + 4, call.verifyPeer, call.caBundle);

  return true;
}

static LangSlot HttpDoMethod(LangModuleApi *api, LangSlot *args, int argc, const char *method, bool hasBody) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Request failed before any HTTP response: throw the typed exception
    // The transport failure throws its typed exception instead of returning a null response.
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
    // argument type mismatches throw TypeError.
    api->ThrowTypedError(api, "TypeError", "http request requires (url: str[, body: str|bytes][, headers: dict])");
    return api->MakeVoid();
  }

  hlogd("[HttpAdapter] %s %s timeout=%.1fs headers=%d", method, call.url, call.timeoutSec, (int)call.headers.size());

  ctx = HttpContextNew();
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->timeoutSec = call.timeoutSec;

  HttpHvDoAsync(method, call.url, call.body, call.bodyLen, call.headers.data(), (int)call.headers.size(),
                call.timeoutSec, call.connectTimeoutSec, call.verifyPeer, call.caBundle.c_str(), api, HttpOnResponse,
                ctx);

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

// RFC 7230 token characters: any VCHAR except the separators
// "()<>@,;:\\\"/[]?={} SP HT". The method ends up in the request line, so
// anything outside this set (spaces, CR, LF, control bytes) is rejected here
// instead of corrupting the request.
static bool IsHttpToken(const char *s) {
  if (s == nullptr || s[0] == '\0') {
    return false;
  }
  for (const char *p = s; *p != '\0'; ++p) {
    unsigned char c = static_cast<unsigned char>(*p);
    if (c <= 0x20 || c >= 0x7f) {
      return false;
    }
    if (strchr("()<>@,;:\\\"/[]?={}", c) != nullptr) {
      return false;
    }
  }
  return true;
}

LangSlot HttpRequest(LangModuleApi *api, LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->resumeContext;
  if (ctx != nullptr) {
    // Resume after the transport answered: the method name only labels the
    // log line, so the original argument array is not needed.
    return HttpDoMethod(api, args, argc, "REQUEST", true);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "http.request requires (method: str, url: str, ...)");
    return api->MakeVoid();
  }
  const char *methodName = args[0].value.strVal;
  if (!IsHttpToken(methodName)) {
    api->ThrowTypedError(api, "ValueError",
                         "http.request: method must be a non-empty HTTP token without spaces or control characters");
    return api->MakeVoid();
  }
  // Resolve to the spelling the request line carries: known methods are sent
  // in their canonical uppercase form, unknown extension methods are refused
  // instead of being rewritten to another verb.
  const char *method = HttpHvCanonicalMethod(methodName);
  if (method == nullptr) {
    std::string msg = std::string("http.request: unsupported HTTP method '") + methodName + "'";
    api->ThrowTypedError(api, "ValueError", msg.c_str());
    return api->MakeVoid();
  }
  if (argc > 2 && args[2].type != LANG_SLOT_VOID) {
    return HttpDoMethod(api, args + 1, argc - 1, method, true);
  }
  // Body absent or explicitly void: drop the method and the body slot so the
  // remaining slots line up with the body-less verbs (url, headers, ...).
  LangSlot shifted[8];
  int shiftedArgc = 0;
  shifted[shiftedArgc++] = args[1];
  for (int i = 3; i < argc && shiftedArgc < 8; ++i) {
    shifted[shiftedArgc++] = args[i];
  }
  return HttpDoMethod(api, shifted, shiftedArgc, method, false);
}
