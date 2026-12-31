#include "posix_compat.h"
#include "http_adapter.h"
#include "http_hv.h"
#include <hv/hlog.h>
#include <hv/herr.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <thread>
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
// RaiseError wrappers: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}
static void RaiseErrEx(LangModuleApi *api, const char *typeName, const char *msg, const char *const *attrNames,
                       const LangSlot *attrValues, int attrCount) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  info.attrNames = attrNames;
  info.attrValues = attrValues;
  info.attrCount = attrCount;
  api->RaiseError(api, &info);
}
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }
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
// Upper bound for client timeouts in seconds: the transport layer carries
// the timeout fields as 16-bit whole seconds, so a larger value cannot be
// honored (and silently wrapping it to 0 would disable the timeout). The
// adapter rejects out-of-range values instead.
static const double kHttpMaxTimeoutSec = 65535.0;
// Returns the numeric second value of a timeout slot (int/float). An absent
// (void) slot keeps the module default; a non-number is a TypeError (strict
// typing) - silently falling back would hide a mistyped `timeout="abc"`. A
// non-finite, non-positive, or over-range value is a ValueError: the
// transport cannot honor it, and silently clamping would run the request
// under a different budget than the caller asked for.
static bool HttpTimeoutSeconds(LangModuleApi *api, const LangSlot &slot, const char *verb, double &out) {
  if (slot.type == LANG_SLOT_VOID) {
    out = kHttpDefaultTimeoutSec;
    return true;
  }
  double secs = 0.0;
  if (slot.type == LANG_SLOT_INT) {
    secs = static_cast<double>(slot.value.intVal);
  } else if (slot.type == LANG_SLOT_FLOAT) {
    secs = slot.value.floatVal;
  } else {
    std::string msg = std::string(verb) + ": timeout must be a number (seconds)";
    RaiseErr(api, "TypeError", msg.c_str());
    return false;
  }
  if (!(secs > 0.0) || secs > kHttpMaxTimeoutSec) {
    // NaN fails `> 0.0`; infinities and values over the transport cap land
    // in the same branch.
    std::string msg = std::string(verb) + ": timeout must be a finite number of seconds within (0, 65535]";
    RaiseErr(api, "ValueError", msg.c_str());
    return false;
  }
  out = secs;
  return true;
}
// Reads the TLS keyword arguments shared by every request verb: `verify`
// (bool, default true - certificate verification is on by default) and
// `caBundle` (path to a CA bundle file, default none). Absent (void) slots
// keep the defaults; a present slot of the wrong type is a TypeError -
// silently treating `verify=1` or a non-string caBundle as its default
// would flip the security posture the caller asked for.
static bool HttpVerifyKwArgs(LangModuleApi *api, const LangSlot *args, int argc, int verifyIdx, int caBundleIdx,
                             bool &verifyPeer, std::string &caBundle) {
  if (argc > verifyIdx && args[verifyIdx].type != LANG_SLOT_VOID) {
    if (args[verifyIdx].type != LANG_SLOT_BOOL) {
      RaiseErr(api, "TypeError", "verify must be a bool");
      return false;
    }
    verifyPeer = args[verifyIdx].value.boolVal;
  }
  if (argc > caBundleIdx && args[caBundleIdx].type != LANG_SLOT_VOID) {
    if (args[caBundleIdx].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "caBundle must be a string path");
      return false;
    }
    caBundle = args[caBundleIdx].value.strVal;
  }
  return true;
}
// Park release callbacks (LangParkOpts::cleanup). VM shutdown
// invokes these for HeapFrames abandoned in CORO_WAITING state, freeing the
// native contexts that would otherwise leak at process exit.
static void HttpContextCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  HttpContextFree(static_cast<HttpContext *>(info->ctx));
}
// The client functions take an absolute URL by contract: the scheme selects
// plain or TLS transport and the host names the peer. A relative or empty
// URL has no peer - falling back to a transport default host would silently
// send the request somewhere the caller did not name. Rejects anything that
// does not carry an http:// or https:// scheme with a non-empty host.
static bool HttpValidateUrl(LangModuleApi *api, const char *url, const char *verb) {
  bool ok = false;
  if (url != nullptr) {
    const char *rest = nullptr;
    if (strncmp(url, "http://", 7) == 0) {
      rest = url + 7;
    } else if (strncmp(url, "https://", 8) == 0) {
      rest = url + 8;
    }
    // The host run ends at the first '/', '?', or '#'; it must be non-empty.
    ok = rest != nullptr && rest[0] != '\0' && rest[0] != '/' && rest[0] != '?' && rest[0] != '#';
  }
  if (!ok) {
    std::string msg = std::string(verb) + ": url must be an absolute http:// or https:// URL naming a host";
    RaiseErr(api, "ValueError", msg.c_str());
    return false;
  }
  return true;
}
// Request headers go onto the wire verbatim between the request line and
// the body, so a CR or LF inside a name or value would let the caller forge
// extra header lines or terminate the header section early. Both parts are
// checked; a violation is a ValueError, and the collected strdup'd pairs are
// freed before the failure report (error paths bypass the caller's cleanup).
static bool HttpHeaderLineSafe(const char *s) {
  for (const char *p = s; p != nullptr && *p != '\0'; ++p) {
    if (*p == '\r' || *p == '\n') {
      return false;
    }
  }
  return true;
}
static void HttpFreeHeaders(std::vector<HttpHvHeader> &headers) {
  for (const auto &h : headers) {
    free((void *)h.name);
    free((void *)h.value);
  }
  headers.clear();
}
static bool HttpValidateHeaders(LangModuleApi *api, std::vector<HttpHvHeader> &headers, const char *verb) {
  for (const auto &h : headers) {
    if (!HttpHeaderLineSafe(h.name) || !HttpHeaderLineSafe(h.value)) {
      HttpFreeHeaders(headers);
      std::string msg = std::string(verb) + ": header names and values must not contain CR or LF";
      RaiseErr(api, "ValueError", msg.c_str());
      return false;
    }
  }
  return true;
}
static void HttpResumeCoro(void *api, void *hf, void *ioContext) {
  auto *langApi = static_cast<LangModuleApi *>(api);
  LangWakeOpts wakeOpts{};
  wakeOpts.structSize = sizeof(LangWakeOpts);
  wakeOpts.frame = hf;
  wakeOpts.ioContext = ioContext;
  int delivered = LANG_WAKE_REJECTED;
  langApi->coro->Wake(langApi, &wakeOpts, &delivered);
  langApi->loop->Stop(langApi);
}
// Overall-deadline timer callback (event-loop thread): the transport's own
// budgets do not preempt the connect phase on every platform (on Windows the
// stack's unreachable verdict lands inside the budget), so the adapter arms
// a timer at the requested total timeout while the pool worker runs the
// libhv sync request. Whoever resolves first wins; the late side sees
// resolved and drops. Serialized with HttpOnResponse on the event loop.
static void HttpOverallTimeoutTimerCb(LangModuleApi *api, void *ctxPtr) {
  HttpContext *ctx = (HttpContext *)ctxPtr;
  if (ctx == nullptr || ctx->resolved) {
    return;
  }
  if (ctx->streamShared != nullptr) {
    // A streaming wait: abort the stream, then let the resumed native call
    // run its own abort path (it releases the context and the callback).
    auto *ssp = static_cast<std::shared_ptr<HttpStreamState> *>(ctx->streamShared);
    {
      std::lock_guard<std::mutex> lock(ssp->get()->mtx);
      ssp->get()->abort = true;
      ssp->get()->active = false;
      ssp->get()->errClass = kHttpErrTimeout;
      ssp->get()->errcode = ETIMEDOUT;
      ssp->get()->errorMsg = "http.post stream timed out";
    }
    HttpResumeCoro(api, ctx->langCoro, ctx);
    return;
  }
  ctx->resolved = 1;
  if (ctx->cancelled) {
    // The wait was abandoned (a nested-native refusal threw past the park):
    // the context is already scheduled for release; just drop the timer.
    return;
  }
  ctx->cancelled = 1;
  ctx->errcode = ETIMEDOUT;
  ctx->errClass = kHttpErrTimeout;
  // The resume must not free the context: the worker's sync call is still in
  // flight and its late delivery owns the reclaim (resolved makes that
  // delivery drop the result and free the context).
  ctx->deferredFree = 1;
  hlogw("[HttpAdapter] <<< overall deadline fired, resuming with TimeoutError");
  HttpResumeCoro(api, ctx->langCoro, ctx);
}
// True when the VM runs under a host-driven virtual clock: a client timeout
// then passes on virtual time, and the adapter's event-loop timer is the only
// timeout authority (the transport's real-time budgets are disabled).
static bool HttpVirtualClock(LangModuleApi *api) {
  const LangPolicyApi *policy = api->policy;
  return policy != nullptr && policy->IsVirtualClock != nullptr && policy->IsVirtualClock(api) != 0;
}

// Arms the overall-deadline timer of a client wait under a virtual clock.
// The GET path always arms it; the other verbs arm it only there, so an
// ordinary run keeps relying on the transport's own budgets.
static void HttpArmVirtualTimeout(LangModuleApi *api, HttpContext *ctx, double timeoutSec) {
  if (!HttpVirtualClock(api)) {
    return;
  }
  double overallMs = timeoutSec * 1000.0;
  if (overallMs > 0.0 && overallMs <= 4294967295.0) {
    LangLoopTimerOpts to;
    to.structSize = sizeof(LangLoopTimerOpts);
    to.delayMs = (uint32_t)overallMs;
    to.cb = HttpOverallTimeoutTimerCb;
    to.ctx = ctx;
    ctx->timerHandle = api->loop->OpenTimer(api, &to);
  }
}

static void HttpOnResponse(void *ctxPtr, HttpHvResult *result) {
  HttpContext *ctx = (HttpContext *)ctxPtr;
  if (ctx == nullptr) {
    return;
  }
  if (ctx->resolved) {
    // The overall-deadline timer won this wait: the coroutine already
    // resumed with the timeout error and deferred its free to this point
    // (the worker's late delivery reclaims the context). The result itself
    // stays with the marshal callback, which frees it after this returns.
    ctx->cancelled = 1;
    HttpContextFree(ctx);
    return;
  }
  ctx->resolved = 1;
  if (ctx->timerHandle != nullptr && ctx->langApi != nullptr) {
    auto *la = (LangModuleApi *)ctx->langApi;
    la->loop->Close(la, ctx->timerHandle.exchange(nullptr));
  }
  if (ctx->cancelled) {
    // The coroutine that owned this wait abandoned it (a nested-native park
    // refusal threw past the block). The worker still delivered into this
    // context, so it is released here - resuming the dead coroutine would
    // be a use-after-free. The result itself stays with the marshal
    // callback, which frees it after this returns.
    HttpContextFree(ctx);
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
    // Record the failure classification so the resume path can report the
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
static void RaiseHttpError(LangModuleApi *api, int errClass, int errcode, const std::string &host, int port,
                           double timeoutSec) {
  if (errClass == kHttpErrTimeout) {
    const char *names[] = {"timeoutSec"};
    LangSlot tVal = api->MakeFloat(api, timeoutSec);
    RaiseErrEx(api, "TimeoutError", "http request timed out", names, &tVal, 1);
    return;
  }
  if (errClass == kHttpErrDns) {
    RaiseErr(api, "DnsError", "http request: host resolution failed");
    return;
  }
  if (errClass == kHttpErrRefused) {
    LangSlot hostVal = api->MakeString(api, host.data(), host.size());
    LangSlot portVal = api->MakeInt(api, port);
    const char *names[] = {"peerHost", "peerPort"};
    LangSlot vals[] = {hostVal, portVal};
    RaiseErrEx(api, "ConnectionRefusedError", "http request: connection refused", names, vals, 2);
    return;
  }
  if (errClass == kHttpErrTls) {
    // TLS setup never got far enough to verify anything: a caBundle named by
    // the request could not be loaded (fail-closed, no request sent). Other
    // TLS failures are handshake/verification failures against the target.
    const char *msg = errcode == -ERR_NEW_SSL_CTX ? "http request: TLS setup failed (caBundle could not be loaded)"
                                                  : "http request: TLS certificate verification failed";
    LangSlot hostVal = api->MakeString(api, host.data(), host.size());
    LangSlot portVal = api->MakeInt(api, port);
    const char *names[] = {"peerHost", "peerPort"};
    LangSlot vals[] = {hostVal, portVal};
    RaiseErrEx(api, "VerifyError", msg, names, vals, 2);
    return;
  }
  LangSlot errnoVal = api->MakeInt(api, errcode);
  const char *names[] = {"errno"};
  RaiseErrEx(api, "OSError", "http request failed", names, &errnoVal, 1);
}
// Report the typed request failure recorded on a coroutine-resumed context.
// Frees the context first; the report copies the recorded strings, so the
// caller returns right after the call and the boundary raises the error.
static void RaiseHttpCtxError(LangModuleApi *api, HttpContext *ctx) {
  int errClass = ctx->errClass;
  int errcode = ctx->errcode;
  double secs = ctx->timeoutSec;
  std::string host = ctx->errHost != nullptr ? ctx->errHost : "";
  int port = ctx->errPort;
  // A deadline-timer resume defers the free: the worker's sync call is still
  // in flight and its late delivery reclaims the context.
  if (!ctx->deferredFree) {
    HttpContextFree(ctx);
  }
  RaiseHttpError(api, errClass, errcode, host, port, secs);
}
// -----------------------------------------------------------------------------
// Response object construction helpers.
// -----------------------------------------------------------------------------
// SPEC contract for Response.body: the response bytes are delivered as UTF-8
// text, with byte sequences that are not valid UTF-8 replaced by U+FFFD
// (EF BF BD) instead of surfacing raw mojibake. .bytes() exposes the raw
// payload for binary consumers; this normalization applies to the text
// views (.body and the .json() parse input).
static std::string HttpUtf8Sanitize(const char *data, size_t len) {
  static const char kRepl[] = "\xEF\xBF\xBD";
  std::string out;
  out.reserve(len);
  size_t i = 0;
  const unsigned char *p = (const unsigned char *)data;
  while (i < len) {
    unsigned char c = p[i];
    if (c < 0x80) {
      out.push_back((char)c);
      ++i;
      continue;
    }
    size_t need = 0;
    unsigned cp = 0;
    unsigned minCp = 0;
    if (c >= 0xC2 && c <= 0xDF) {
      need = 1;
      cp = c & 0x1Fu;
      minCp = 0x80;
    } else if (c >= 0xE0 && c <= 0xEF) {
      need = 2;
      cp = c & 0x0Fu;
      minCp = 0x800;
    } else if (c >= 0xF0 && c <= 0xF4) {
      need = 3;
      cp = c & 0x07u;
      minCp = 0x10000;
    }
    if (need == 0 || i + need >= len) {
      out.append(kRepl, 3);
      ++i;
      continue;
    }
    bool ok = true;
    for (size_t k = 1; k <= need; ++k) {
      unsigned char cc = p[i + k];
      if ((cc & 0xC0) != 0x80) {
        ok = false;
        break;
      }
      cp = (cp << 6) | (cc & 0x3Fu);
    }
    if (!ok || cp < minCp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
      out.append(kRepl, 3);
      ++i;
      continue;
    }
    out.append((const char *)p + i, need + 1);
    i += need + 1;
  }
  return out;
}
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
static LangSlot HttpResponseBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto *rc = static_cast<HttpResponseCtx *>(data);
  if (rc == nullptr) {
    return api->MakeBytes(api, "", 0);
  }
  return api->MakeBytes(api, rc->bodyStr, rc->bodyLen);
}
// Response.json() -> any (parses body via the json module; throws on failure)
static LangSlot HttpResponseJson(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  auto *rc = static_cast<HttpResponseCtx *>(data);
  if (rc == nullptr) {
    return api->MakeVoid(api);
  }
  // The http module owns its json dependency: load json on demand so
  // Response.json() works without the user importing json first. The body
  // is the sanitized UTF-8 text view (invalid sequences became U+FFFD).
  std::string bodyText = HttpUtf8Sanitize(rc->bodyStr, rc->bodyLen);
  LangSlot bodyArg = api->MakeString(api, bodyText.data(), bodyText.size());
  // Import loads the json module on demand and Get hands out parse as a
  // borrow; a load failure lands as a pending ImportError the boundary
  // raises after this call returns.
  LangSlot jsonNs = api->MakeVoid(api);
  LangSlot parseFn = api->MakeVoid(api);
  LangSlot parseResult = api->MakeVoid(api);
  if (api->vm->Import(api, "json", &jsonNs) == LANG_OK) {
    parseFn = api->Get(api, jsonNs, api->MakeString(api, "parse", strlen("parse")), LANG_READ_HAND_OUT);
    api->Call(api, parseFn, &bodyArg, 1, &parseResult);
  }
  return parseResult;
}
// Finalizer -- free the HttpResponseCtx when the object is GC'd. Runs once
// per object through the collector's finalizer pass, so no re-run guard is
// needed beyond the null check.
static LangSlot HttpResponseFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  (void)args;
  (void)argc;
  HttpResponseCtxFree(static_cast<HttpResponseCtx *>(data));
  return api->MakeVoid(api);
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
    return api->MakeVoid(api);
  }
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  // Body as string (UTF-8; NUL-terminated by adapter contract). Falls back
  // to "" when the request produced no body (e.g. HEAD). Invalid UTF-8 byte
  // sequences are replaced with U+FFFD per the SPEC contract; the raw bytes
  // stay available through .bytes() below.
  const char *bodyCStr = (ctx != nullptr && ctx->resultStr != nullptr) ? ctx->resultStr : "";
  long bodyLen = (ctx != nullptr) ? static_cast<long>(ctx->resultInt) : 0;
  int status = (ctx != nullptr) ? ctx->resultStatus : 0;
  std::string bodyText = HttpUtf8Sanitize(bodyCStr, (size_t)(bodyLen > 0 ? bodyLen : 0));
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "body", strlen("body")),
           api->MakeString(api, bodyText.data(), bodyText.size()), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "status", strlen("status")),
           api->MakeInt(api, static_cast<int64_t>(status)), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "ok", strlen("ok")),
           api->MakeBool(api, (status >= 200 && status <= 299) ? 1 : 0), LANG_SET_PUT);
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
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "contentType", strlen("contentType")),
           MkStr(api, contentType), LANG_SET_PUT);
  // headers dict: copy each header (skip __ctx which we add below).
  LangSlot headersDict = api->NewContainer(api, LANG_CONTAINER_DICT);
  if (ctx != nullptr && ctx->resultHeaderNames != nullptr) {
    for (int i = 0; i < ctx->resultNumHeaders; ++i) {
      const char *hn = ctx->resultHeaderNames[i];
      const char *hv = ctx->resultHeaderValues[i];
      if (hn == nullptr || hv == nullptr) {
        continue;
      }
      api->Set(api, headersDict, MkStr(api, hn), MkStr(api, hv), LANG_SET_PUT);
    }
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "headers", strlen("headers")), headersDict,
           LANG_SET_PUT);
  // Per-object side context holding the raw body bytes for .bytes()/.json().
  auto *rc = static_cast<HttpResponseCtx *>(calloc(1, sizeof(HttpResponseCtx)));
  rc->bodyLen = static_cast<size_t>(bodyLen > 0 ? bodyLen : 0);
  rc->bodyStr = (char *)malloc(rc->bodyLen + 1);
  if (rc->bodyStr != nullptr) {
    memcpy(rc->bodyStr, bodyCStr, rc->bodyLen);
    rc->bodyStr[rc->bodyLen] = '\0';
  }
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "bytes", strlen("bytes")),
           NewFn(api, HttpResponseBytes, rc, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "json", strlen("json")),
           NewFn(api, HttpResponseJson, rc, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(obj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, HttpResponseFinalize, rc, 0, nullptr), LANG_SET_PUT);
  hlogd("[HttpAdapter] making response: status=%d bodyLen=%ld contentType=%s", status, bodyLen, contentType);
  return obj;
}
LangSlot HttpGet(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->coro->ResumeContext(api);
  if (ctx != nullptr) {
    // Request failed before any HTTP response: the transport failure
    // surfaces as its typed error instead of returning a null response.
    if (ctx->errcode != 0) {
      RaiseHttpCtxError(api, ctx);
      return api->MakeVoid(api);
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
  if (argc >= 2 && !HttpTimeoutSeconds(api, args[1], "http.get", timeoutSec)) {
    return api->MakeVoid(api);
  }
  if (argc >= 3 && !HttpTimeoutSeconds(api, args[2], "http.get", connectTimeoutSec)) {
    return api->MakeVoid(api);
  }
  if (!HttpVerifyKwArgs(api, args, argc, 3, 4, verifyPeer, caBundle)) {
    return api->MakeVoid(api);
  }
  if (url == nullptr) {
    // argument type mismatches throw TypeError.
    RaiseErr(api, "TypeError", "http.get requires (url: str[, timeout: num[, connectTimeout: num]])");
    return api->MakeVoid(api);
  }
  if (!HttpValidateUrl(api, url, "http.get")) {
    return api->MakeVoid(api);
  }
  hlogd("[HttpAdapter] GET %s timeout=%.1fs connectTimeout=%.1fs verify=%d", url, timeoutSec, connectTimeoutSec,
        (int)verifyPeer);
  ctx = HttpContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->timeoutSec = timeoutSec;
  HttpHvGetAsync(url, timeoutSec, connectTimeoutSec, verifyPeer, caBundle.c_str(), api, HttpOnResponse, ctx);
  // Overall-deadline timer: the transport's own budgets do not preempt the
  // connect phase on every platform (on Windows the stack's unreachable
  // verdict lands inside the budget), so the adapter enforces the requested
  // total timeout itself and resumes with TimeoutError when it fires. The
  // worker's late delivery reclaims the context (see HttpOnResponse).
  double overallMs = timeoutSec * 1000.0;
  if (overallMs > 0.0 && overallMs <= 4294967295.0) {
    LangLoopTimerOpts to;
    to.structSize = sizeof(LangLoopTimerOpts);
    to.delayMs = (uint32_t)overallMs;
    to.cb = HttpOverallTimeoutTimerCb;
    to.ctx = ctx;
    ctx->timerHandle = api->loop->OpenTimer(api, &to);
  }
  try {
    {
      LangParkOpts parkOpts{};
      parkOpts.structSize = sizeof(LangParkOpts);
      parkOpts.ioContext = ctx;
      parkOpts.cleanup = HttpContextCleanup;
      int resumed = LANG_RESUMED;
      if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
        // A nested-native park refusal: the pending RuntimeError is raised at
        // the call boundary; return MakeVoid without further VM calls.
        return api->MakeVoid(api);
      }
    }
  } catch (...) {
    // A nested-native park refusal throws past the block: no resume will
    // ever come. Mark abandoned so the worker's completion callback releases
    // the context instead of resuming the dead coroutine.
    ctx->cancelled = 1;
    throw;
  }
  return api->MakeVoid(api);
}
LangSlot HttpPost(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->coro->ResumeContext(api);
  // Clear resumeContext so Park calls made later in this
  // native invocation (e.g. the streaming resume path re-blocking between
  // chunks) actually yield instead of returning 1 (resume-no-op).
  api->coro->SetResumeContext(api, nullptr);
  if (ctx != nullptr) {
    // Request failed before any HTTP response: the transport failure
    // surfaces as its typed error instead of returning a null response.
    // This check runs before the streaming drain - a failure recorded here
    // means no stream state was ever created.
    if (ctx->errcode != 0) {
      RaiseHttpCtxError(api, ctx);
      return api->MakeVoid(api);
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
      bool done = false;
      bool abort = false;
      // Delivers the queued chunks to chunkCb. Returns 0 when the queue is
      // empty or the callback aborted the stream (the abort flag is set), 1
      // when a callback that never returned released the stream state.
      auto drainQueued = [&]() -> int {
        while (true) {
          std::string chunk;
          {
            std::lock_guard<std::mutex> lock(s->mtx);
            if (s->chunks.empty()) {
              return 0;
            }
            chunk = s->chunks.front();
            s->chunks.pop_front();
            s->deliveredBody += chunk;
          }
          LangSlot chunkSlot = api->MakeBytes(api, chunk.data(), (int)chunk.size());
          LangSlot cbRes = api->MakeVoid(api);
          api->Call(api, s->chunkCb, &chunkSlot, 1, &cbRes);
          // Nested-call pending contract: a chunkCb that dies before
          // returning a decision reaches this module as a pending error
          // report on this api state (ApiCall catches the exception and
          // stashes it) AND as a void result slot - the SPEC callback shape
          // is n(chunk) -> bool, so void means the callback never returned.
          // The report must surface: leaving it set makes the error's
          // delivery depend on timing - the next chunk's Call entry or the
          // next resume's CallNative entry clears it, so the callback's
          // failure silently vanished whenever the stream outlived the
          // failing callback by one wake (the nested-chunkCb silent-pass
          // report). Abort the stream like the bool-false path and return
          // with the pending report still set - the native-call boundary
          // raises it verbatim, which keeps a raw thrown value's identity
          // (consuming it here through PendingError would clear the report,
          // and a re-raise through RaiseErrEx would wrap it and lose the
          // payload).
          if (cbRes.type == LANG_SLOT_VOID) {
            {
              std::lock_guard<std::mutex> lock(s->mtx);
              s->abort = true;
              s->active = false;
            }
            hlogw("[HttpAdapter] POST stream: chunkCb died before returning a decision; aborting the stream");
            if (s->chunkCb.type == LANG_SLOT_FUNCTION && s->chunkCb.value.ptrVal != nullptr) {
              api->Release(api, s->chunkCb);
              s->chunkCb.value.ptrVal = nullptr;
            }
            delete ssp;
            ctx->streamShared = nullptr;
            HttpContextFree(ctx);
            return 1;
          }
          // Contract: chunkCb returning bool false aborts the stream early.
          // Stop draining immediately so trailing already-queued chunks are not
          // delivered to the callback; mark inactive so any in-flight wakeup
          // posted by the worker no-ops instead of re-scheduling us.
          if (cbRes.type == LANG_SLOT_BOOL && !cbRes.value.boolVal) {
            std::lock_guard<std::mutex> lock(s->mtx);
            s->abort = true;
            s->active = false;
            hlogw("[HttpAdapter] POST stream: chunkCb requested abort");
            return 0;
          }
        }
      };
      try {
        // The worker pushes its last chunk before it marks the stream done,
        // but the drain loop stops at an empty queue: chunks the worker pushes
        // between that stop and the done read would never be delivered, and
        // the Response would be built without them. So once the stream reads
        // done with chunks still queued, the queue is drained once more; no
        // further push can follow a done stream.
        for (;;) {
          if (drainQueued() == 1) {
            return api->MakeVoid(api);
          }
          {
            std::lock_guard<std::mutex> lock(s->mtx);
            done = s->streamDone;
            abort = s->abort;
            if (!done || abort || s->chunks.empty()) {
              break;
            }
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
          api->Release(api, s->chunkCb);
          s->chunkCb.value.ptrVal = nullptr;
        }
        delete ssp;
        ctx->streamShared = nullptr;
        HttpContextFree(ctx);
        // Same orphaned-wakeup drain as the done||abort path below: the
        // worker may have posted a final chunk wakeup (or a rejected-wait
        // retry) while this resume was executing a failing chunkCb. With
        // active already false the drained wakeups release themselves and
        // the shared state instead of lingering in the posted queue.
        api->loop->RunOnce(api);
        throw;
      }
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
          api->Release(api, s->chunkCb);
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
        api->loop->RunOnce(api);
        if (!errorMsg.empty()) {
          // Request failed before any response head was received: nothing to
          // return a Response from. Report the typed transport failure
          // instead of silently returning void.
          hloge("[HttpAdapter] streaming failed: %s", errorMsg.c_str());
          RaiseHttpError(api, errClass, errcode, errHost, errPort, timeoutSec);
          return api->MakeVoid(api);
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
        LangSlot streamObj = api->NewContainer(api, LANG_CONTAINER_NONE);
        std::string bodyText = HttpUtf8Sanitize(body.data(), body.size());
        api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "body", strlen("body")),
                 api->MakeString(api, bodyText.data(), bodyText.size()), LANG_SET_PUT);
        api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "status", strlen("status")),
                 api->MakeInt(api, streamStatus), LANG_SET_PUT);
        api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "ok", strlen("ok")),
                 api->MakeBool(api, (streamStatus >= 200 && streamStatus <= 299) ? 1 : 0), LANG_SET_PUT);
        // contentType: scan response headers for Content-Type (case-insensitive).
        const char *contentType = "";
        for (const auto &kv : streamHeaders) {
          if (strcasecmp(kv.first.c_str(), "Content-Type") == 0) {
            contentType = kv.second.c_str();
            break;
          }
        }
        api->Set(api, LangSlotObject(streamObj.value.ptrVal),
                 api->MakeString(api, "contentType", strlen("contentType")), MkStr(api, contentType), LANG_SET_PUT);
        LangSlot headersDict = api->NewContainer(api, LANG_CONTAINER_DICT);
        for (const auto &kv : streamHeaders) {
          api->Set(api, headersDict, api->MakeString(api, kv.first.data(), kv.first.size()),
                   api->MakeString(api, kv.second.data(), kv.second.size()), LANG_SET_PUT);
        }
        api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "headers", strlen("headers")),
                 headersDict, LANG_SET_PUT);
        auto *rc = static_cast<HttpResponseCtx *>(calloc(1, sizeof(HttpResponseCtx)));
        rc->bodyLen = body.size();
        rc->bodyStr = (char *)malloc(rc->bodyLen + 1);
        if (rc->bodyStr != nullptr) {
          memcpy(rc->bodyStr, body.c_str(), rc->bodyLen);
          rc->bodyStr[rc->bodyLen] = '\0';
        }
        api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "bytes", strlen("bytes")),
                 NewFn(api, HttpResponseBytes, rc, 0, nullptr), LANG_SET_PUT);
        api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "json", strlen("json")),
                 NewFn(api, HttpResponseJson, rc, 0, nullptr), LANG_SET_PUT);
        api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
                 NewFn(api, HttpResponseFinalize, rc, 0, nullptr), LANG_SET_PUT);
        return streamObj;
      }
      // Not finished yet -- block again until the next chunk or completion.
      {
        LangParkOpts parkOpts{};
        parkOpts.structSize = sizeof(LangParkOpts);
        parkOpts.ioContext = ctx;
        parkOpts.cleanup = HttpContextCleanup;
        int resumed = LANG_RESUMED;
        if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
          // A nested-native park refusal: the pending RuntimeError is raised at
          // the call boundary; return MakeVoid without further VM calls.
          return api->MakeVoid(api);
        }
      }
      return api->MakeVoid(api);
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
    // Length-aware read (the same accessor the fs/socket write paths use):
    // a str body may contain NUL bytes and a strlen here silently truncated
    // binary bodies at the first NUL.
    postLen = (int)LangSlotStrLen(&args[1]);
  } else if (argc >= 2 && args[1].type == LANG_SLOT_BYTES) {
    // A bytes body is sent byte-for-byte (NUL bytes included), matching the
    // http.request contract.
    const auto *buf = static_cast<const LangBytesBuffer *>(args[1].value.ptrVal);
    postBody = buf->data;
    postLen = (int)buf->len;
  }
  if (argc >= 5 && !HttpTimeoutSeconds(api, args[4], "http.post", timeoutSec)) {
    return api->MakeVoid(api);
  }
  if (argc >= 6 && !HttpTimeoutSeconds(api, args[5], "http.post", connectTimeoutSec)) {
    return api->MakeVoid(api);
  }
  bool verifyPeer = true;
  std::string caBundle;
  if (!HttpVerifyKwArgs(api, args, argc, 6, 7, verifyPeer, caBundle)) {
    return api->MakeVoid(api);
  }
  if (url == nullptr || postBody == nullptr) {
    // argument type mismatches throw TypeError.
    RaiseErr(api, "TypeError", "http.post requires (url: str, body: str[, headers: dict[, chunkCb: fn]])");
    return api->MakeVoid(api);
  }
  if (!HttpValidateUrl(api, url, "http.post")) {
    return api->MakeVoid(api);
  }
  std::vector<HttpHvHeader> headers;
  if (argc >= 3 && args[2].type == LANG_SLOT_OBJECT) {
    LangSlot iterSlot11 = api->Iter(api, args[2], LANG_READ_HAND_OUT);
    LangSlot iterKey11{};
    iterKey11.type = LANG_SLOT_VOID;
    LangSlot iterVal11{};
    iterVal11.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot11, &iterKey11, &iterVal11)) {
      if ([](LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) -> int {
            (void)api;
            if (key->type == LANG_SLOT_STRING && val->type == LANG_SLOT_STRING) {
              auto *headers = static_cast<std::vector<HttpHvHeader> *>(userCtx);
              headers->push_back({strdup(key->value.strVal), strdup(val->value.strVal)});
            }
            return 0;
          }(api, &iterKey11, &iterVal11, &headers) != 0) {
        break;
      }
    };
  }
  // CR/LF injection check; a violation frees the pairs and reports.
  if (!HttpValidateHeaders(api, headers, "http.post")) {
    return api->MakeVoid(api);
  }
  ctx = HttpContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->timeoutSec = timeoutSec;
  // ===== Streaming mode: http.post(url, body, headers, chunkCb) =====
  if (argc >= 4 && args[3].type == LANG_SLOT_FUNCTION) {
    hlogd("[HttpAdapter] POST streaming %s bodyLen=%d headers=%d", url, postLen, (int)headers.size());
    auto *ssp = new std::shared_ptr<HttpStreamState>(std::make_shared<HttpStreamState>());
    HttpStreamState *s = ssp->get();
    s->api = api;
    s->langCoro = api->coro->Frame(api);
    s->httpCtx = ctx;
    s->active = true;
    s->isShuttingDown = api->vm->IsVmShuttingDown;
    api->Retain(api, args[3], &s->chunkCb);
    if (s->chunkCb.type != LANG_SLOT_FUNCTION) {
      delete ssp;
      HttpContextFree(ctx);
      for (const auto &h : headers) {
        free((void *)h.name);
        free((void *)h.value);
      }
      return api->MakeVoid(api);
    }
    ctx->streamShared = ssp;
    HttpHvPostStreamAsync(url, postBody, postLen, headers.data(), (int)headers.size(), timeoutSec, connectTimeoutSec,
                          verifyPeer, caBundle.c_str(), *ssp);
    HttpArmVirtualTimeout(api, ctx, timeoutSec);
    for (const auto &h : headers) {
      free((void *)h.name);
      free((void *)h.value);
    }
    try {
      {
        LangParkOpts parkOpts{};
        parkOpts.structSize = sizeof(LangParkOpts);
        parkOpts.ioContext = ctx;
        parkOpts.cleanup = HttpContextCleanup;
        int resumed = LANG_RESUMED;
        if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
          // A nested-native park refusal: the pending RuntimeError is raised at
          // the call boundary; return MakeVoid without further VM calls.
          return api->MakeVoid(api);
        }
      }
    } catch (...) {
      // Nested-native park refusal: no resume will ever come. The stream
      // state survives through the worker's shared_ptr; freeing the context
      // marks the stream inactive (pending wakeups no-op) and releases the
      // chunk callback reference.
      HttpContextFree(ctx);
      throw;
    }
    return api->MakeVoid(api);
  }
  // ===== Normal (non-streaming) mode =====
  hlogd("[HttpAdapter] POST %s bodyLen=%d timeout=%.1fs headers=%d", url, postLen, timeoutSec, (int)headers.size());
  HttpHvPostAsync(url, postBody, postLen, headers.data(), (int)headers.size(), timeoutSec, connectTimeoutSec,
                  verifyPeer, caBundle.c_str(), api, HttpOnResponse, ctx);
  HttpArmVirtualTimeout(api, ctx, timeoutSec);
  for (const auto &h : headers) {
    free((void *)h.name);
    free((void *)h.value);
  }
  try {
    {
      LangParkOpts parkOpts{};
      parkOpts.structSize = sizeof(LangParkOpts);
      parkOpts.ioContext = ctx;
      parkOpts.cleanup = HttpContextCleanup;
      int resumed = LANG_RESUMED;
      if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
        // A nested-native park refusal: the pending RuntimeError is raised at
        // the call boundary; return MakeVoid without further VM calls.
        return api->MakeVoid(api);
      }
    }
  } catch (...) {
    // Nested-native park refusal (see the GET path): the worker's completion
    // callback releases the abandoned context.
    ctx->cancelled = 1;
    throw;
  }
  return api->MakeVoid(api);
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
// Park payload (LangParkOpts::ioContext) for a parked serve() call.
struct HttpServerCtx {
  HttpServerData *data;
};
struct HttpServerData {
  uint64_t id{0};                    // registry key (also stored on the handle object)
  void *queueServer{nullptr};        // HttpHvServeQueue handle (nulled at close)
  LangModuleApi *langApi{nullptr};   // session-stable original api (vtable only)
  LangSlot handlerFunc;              // Retained ref (VM-owned closure)
  void *selfObj{nullptr};            // the Server object (Retain-pinned)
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
static LangSlot HttpServerServe(LangModuleApi *api, void *data, const LangSlot *args, int argc);
static LangSlot HttpServerStop(LangModuleApi *api, void *data, const LangSlot *args, int argc);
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
  LangSlot idSlot =
    api->Get(api, LangSlotObject(obj), api->MakeString(api, "__srvId", strlen("__srvId")), LANG_READ_HAND_OUT);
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
    data->langApi->Release(data->langApi, data->handlerFunc);
    data->handlerFunc.value.ptrVal = nullptr;
  }
  if (data->selfObj != nullptr) {
    LangSlot selfSlot;
    selfSlot.type = LANG_SLOT_OBJECT;
    selfSlot.value.ptrVal = data->selfObj;
    data->langApi->Release(data->langApi, selfSlot);
    data->selfObj = nullptr;
  }
  delete data->serveCtx;
  data->serveCtx = nullptr;
  data->serveCoro = nullptr;
}
// VM-shutdown sweep: close every live server. Parked serve coroutines are
// abandoned by the VM teardown right after this (their park release
// cleanup sees the nulled queueServer and only frees the ctx), so no
// The wake is attempted here - the VM thread no longer pumps the loop.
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
      data->langApi->Release(data->langApi, data->handlerFunc);
      data->handlerFunc.value.ptrVal = nullptr;
    }
    if (data->selfObj != nullptr) {
      LangSlot selfSlot;
      selfSlot.type = LANG_SLOT_OBJECT;
      selfSlot.value.ptrVal = data->selfObj;
      data->langApi->Release(data->langApi, selfSlot);
      data->selfObj = nullptr;
    }
    delete data->serveCtx;
    data->serveCtx = nullptr;
    delete data;
  }
}
// Chained module __finalize: marshal sweep (worker join + pending frees)
// followed by the server-registry sweep.
LangSlot HttpModuleFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)HttpHvPendingMarshalSweep(api, nullptr, args, argc);
  HttpServersShutdownAll();
  return api->MakeVoid(api);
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
    LangSlot stopVal = api->Get(api, LangSlotObject(result.value.ptrVal), api->MakeString(api, "stop", strlen("stop")),
                                LANG_READ_HAND_OUT);
    if (stopVal.type == LANG_SLOT_BOOL && stopVal.value.boolVal) {
      stopRequested = true;
    }
    LangSlot streamVal = api->Get(api, LangSlotObject(result.value.ptrVal),
                                  api->MakeString(api, "stream", strlen("stream")), LANG_READ_HAND_OUT);
    if (streamVal.type == LANG_SLOT_BOOL && streamVal.value.boolVal) {
      isStream = true;
    } else if (streamVal.type == LANG_SLOT_INT && streamVal.value.intVal != 0) {
      isStream = true;
    }
    LangSlot statusVal = api->Get(api, LangSlotObject(result.value.ptrVal),
                                  api->MakeString(api, "status", strlen("status")), LANG_READ_HAND_OUT);
    if (statusVal.type == LANG_SLOT_INT) {
      statusCode = (int)statusVal.value.intVal;
    } else if (statusVal.type == LANG_SLOT_FLOAT) {
      statusCode = (int)statusVal.value.floatVal;
    }
    LangSlot bodyVal = api->Get(api, LangSlotObject(result.value.ptrVal), api->MakeString(api, "body", strlen("body")),
                                LANG_READ_HAND_OUT);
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
    LangSlot ctVal = api->Get(api, LangSlotObject(result.value.ptrVal),
                              api->MakeString(api, "contentType", strlen("contentType")), LANG_READ_HAND_OUT);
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
// The stream handle's methods are registered with the HttpStreamCtx bound
// as their data pointer (NewFunction), so the context arrives per call.
static HttpStreamCtx *HttpStreamCtxOf(void *data) { return static_cast<HttpStreamCtx *>(data); }
LangSlot HttpStreamObjWrite(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  HttpStreamCtx *sctx = HttpStreamCtxOf(data);
  if (sctx == nullptr || sctx->req == nullptr) {
    RaiseErr(api, "OSError", "stream.write: stream is no longer available");
    return api->MakeVoid(api);
  }
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "stream.write requires a string argument");
    return api->MakeVoid(api);
  }
  const char *payload = args[0].value.strVal;
  // Length-aware read: a stream.write payload may contain NUL bytes and a
  // strlen here silently truncated it at the first NUL.
  int dataLen = (int)LangSlotStrLen(&args[0]);
  hlogd("[HttpAdapter] stream.write %d bytes", dataLen);
  if (!HttpHvStreamWrite(sctx->req, payload, dataLen)) {
    RaiseErr(api, "OSError", "stream.write: stream already ended");
    return api->MakeVoid(api);
  }
  return api->MakeVoid(api);
}
LangSlot HttpStreamObjEnd(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  HttpStreamCtx *sctx = HttpStreamCtxOf(data);
  if (sctx == nullptr || sctx->req == nullptr) {
    RaiseErr(api, "OSError", "stream.end: stream is no longer available");
    return api->MakeVoid(api);
  }
  hlogi("[HttpAdapter] stream.end");
  HttpHvStreamEnd(sctx->req);
  return api->MakeVoid(api);
}
LangSlot HttpStreamObjFinalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)api;
  (void)args;
  (void)argc;
  delete static_cast<HttpStreamCtx *>(data);
  return api->MakeVoid(api);
}
// Build a request dict from an HttpQueueRequest
static LangSlot BuildRequestDict(LangModuleApi *api, const HttpQueueRequestPtr &req) {
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  // method
  {
    LangSlot key = MkStr(api, "method");
    LangSlot val = MkStr(api, HttpHvRequestMethod(req));
    api->Set(api, dict, key, val, LANG_SET_PUT);
  }
  // path (query string split off: route matching keys on the bare path) and
  // query (everything after '?', not decoded).
  {
    const char *rawPath = HttpHvRequestPath(req);
    const char *qpos = rawPath != nullptr ? strchr(rawPath, '?') : nullptr;
    std::string barePath =
      qpos != nullptr ? std::string(rawPath, (size_t)(qpos - rawPath)) : std::string(rawPath ? rawPath : "");
    std::string query = qpos != nullptr ? std::string(qpos + 1) : std::string();
    LangSlot key = MkStr(api, "path");
    LangSlot val = api->MakeString(api, barePath.data(), barePath.size());
    api->Set(api, dict, key, val, LANG_SET_PUT);
    LangSlot qkey = MkStr(api, "query");
    LangSlot qval = api->MakeString(api, query.data(), query.size());
    api->Set(api, dict, qkey, qval, LANG_SET_PUT);
  }
  // body
  {
    const char *body = HttpHvRequestBody(req);
    const int bodyLen = HttpHvRequestBodyLen(req);
    LangSlot key = MkStr(api, "body");
    LangSlot val = api->MakeString(api, body != nullptr ? body : "", body != nullptr ? bodyLen : 0);
    api->Set(api, dict, key, val, LANG_SET_PUT);
  }
  // headers (as sub-dict)
  {
    LangSlot key = MkStr(api, "headers");
    LangSlot headersDict = api->NewContainer(api, LANG_CONTAINER_DICT);
    int numHeaders = HttpHvRequestNumHeaders(req);
    for (int i = 0; i < numHeaders; ++i) {
      const char *hdrName = HttpHvRequestHeaderName(req, i);
      const char *hdrVal = HttpHvRequestHeaderValue(req, i);
      if (hdrName != nullptr && hdrVal != nullptr) {
        LangSlot hk = MkStr(api, hdrName);
        LangSlot hv = MkStr(api, hdrVal);
        api->Set(api, headersDict, hk, hv, LANG_SET_PUT);
      }
    }
    api->Set(api, dict, key, headersDict, LANG_SET_PUT);
  }
  // Per-request stream handle (SSE): a native object with
  // write/end methods bound to this request's connection. Created for every
  // request; unless the handler turns the response into a stream by
  // returning {stream:true} the handle stays inert (writes throw once the
  // plain response closed the request).
  {
    LangSlot streamObj = api->NewContainer(api, LANG_CONTAINER_NONE);
    auto *sctx = new HttpStreamCtx{req};
    api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "write", strlen("write")),
             NewFn(api, (LangNativeFunc)HttpStreamObjWrite, sctx, 1, nullptr), LANG_SET_PUT);
    api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "end", strlen("end")),
             NewFn(api, (LangNativeFunc)HttpStreamObjEnd, sctx, 0, nullptr), LANG_SET_PUT);
    api->Set(api, LangSlotObject(streamObj.value.ptrVal), api->MakeString(api, "__finalize", strlen("__finalize")),
             NewFn(api, (LangNativeFunc)HttpStreamObjFinalize, sctx, 0, nullptr), LANG_SET_PUT);
    api->Set(api, dict, MkStr(api, "stream"), streamObj, LANG_SET_PUT);
  }
  return dict;
}
// Runs on the VM event loop thread (posted by the libhv loop thread):
// dequeues every pending request and spawns a handler coroutine per request.
// During a graceful stop the remaining queued requests are still processed
// (that IS the drain); new requests are already rejected by HttpHvStopAccept.
static void HttpProcessQueuedRequests(LangModuleApi *api, void *rawCtx) {
  auto *data = static_cast<HttpServerData *>(rawCtx);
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
      HttpQueueRequestPtr req;
      HttpServerData *data;
    };
    auto *sc = new SpawnCtx{req, data};
    data->inFlight.fetch_add(1, std::memory_order_acq_rel);
    api->Spawn(api, data->handlerFunc, &reqDict, 1, sc,
               [](LangModuleApi *cbApi, void *userData, LangSlot *result, bool faulted) {
                 auto *sc2 = static_cast<SpawnCtx *>(userData);
                 bool stopRequested = HttpApplyHandlerResult(cbApi, sc2->data, sc2->req, *result, faulted);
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
  api->loop->Post(api, HttpProcessQueuedRequests, data);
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
      LangWakeOpts serveWake{};
      serveWake.structSize = sizeof(LangWakeOpts);
      serveWake.frame = data->serveCoro;
      serveWake.ioContext = data->serveCtx;
      int serveDelivered = LANG_WAKE_REJECTED;
      data->langApi->coro->Wake(data->langApi, &serveWake, &serveDelivered);
    } else {
      HttpServerDataTeardown(data);
    }
    return;
  }
  HttpServerMaybeFinishStop(data);
}
// Graceful stop step 2: once nothing is in flight and nothing is queued,
// close the libhv server (frees the port) and wake the parked serve().
// Runs on the VM event loop thread via the loop Post entry.
static void HttpServerFinishStop(LangModuleApi *api, void *rawCtx) {
  auto *data = static_cast<HttpServerData *>(rawCtx);
  if (data->queueServer != nullptr) {
    HttpHvClose(data->queueServer);
    data->queueServer = nullptr;
  }
  if (data->serveCtx != nullptr && data->serveCoro != nullptr) {
    // Data stays alive until the resumed serve() tears it down.
    LangWakeOpts serveWake2{};
    serveWake2.structSize = sizeof(LangWakeOpts);
    serveWake2.frame = data->serveCoro;
    serveWake2.ioContext = data->serveCtx;
    int serveDelivered2 = LANG_WAKE_REJECTED;
    api->coro->Wake(api, &serveWake2, &serveDelivered2);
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
  api->loop->Post(api, HttpServerFinishStop, data);
}
// serve() ctx cleanup (VM shutdown while parked): the sweep already closed
// and destroyed the server data - free only the ctx shell.
static void HttpServerServeCtxCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  auto *ctxp = static_cast<HttpServerCtx *>(info->ctx);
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
static void HttpServerServeCtxAbandon(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  auto *ctxp = static_cast<HttpServerCtx *>(info->ctx);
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
LangSlot HttpServerNew(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 3 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_INT ||
      args[2].type != LANG_SLOT_FUNCTION) {
    RaiseErr(api, "TypeError", "http.server requires (host: str, port: int, handler: fn)");
    return api->MakeVoid(api);
  }
  const char *host = args[0].value.strVal;
  int64_t portInt = args[1].value.intVal;
  if (portInt < 0 || portInt > 65535) {
    // Same 16-bit port contract as the socket module: a wider value would
    // wrap at the htons boundary and bind a port the caller did not name.
    RaiseErr(api, "TypeError", "http.server port must be within [0, 65535]");
    return api->MakeVoid(api);
  }
  int port = (int)portInt;
  // Optional TLS: cert= + key= switch the listener to
  // https (both must be provided together). A present, non-string value is
  // a TypeError: silently dropping a mistyped cert would start a PLAINTEXT
  // listener where the caller asked for TLS.
  const char *certFile = nullptr;
  const char *keyFile = nullptr;
  if (argc >= 4 && args[3].type != LANG_SLOT_VOID) {
    if (args[3].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "http.server cert must be a PEM string path");
      return api->MakeVoid(api);
    }
    certFile = args[3].value.strVal;
  }
  if (argc >= 5 && args[4].type != LANG_SLOT_VOID) {
    if (args[4].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "http.server key must be a PEM string path");
      return api->MakeVoid(api);
    }
    keyFile = args[4].value.strVal;
  }
  if ((certFile != nullptr) != (keyFile != nullptr)) {
    RaiseErr(api, "TypeError", "http.server: cert and key must be provided together");
    return api->MakeVoid(api);
  }
  auto *srv = new HttpServerData();
  srv->langApi = api;
  api->Retain(api, args[2], &srv->handlerFunc);
  if (srv->handlerFunc.type != LANG_SLOT_FUNCTION) {
    hloge("[HttpAdapter] server: invalid handler function");
    delete srv;
    RaiseErr(api, "TypeError", "http.server: handler must be a function");
    return api->MakeVoid(api);
  }
  srv->queueServer = HttpHvServeQueue(host, port, HttpServerDoWakeup, srv, certFile, keyFile);
  if (srv->queueServer == nullptr) {
    // bind failure (port in use, EADDRINUSE) -> OSError,
    // thrown synchronously from the constructor.
    hloge("[HttpAdapter] server start failed %s:%d", host, port);
    api->Release(api, srv->handlerFunc);
    delete srv;
    RaiseErr(api, "OSError", "http.server: failed to bind/listen (port in use?)");
    return api->MakeVoid(api);
  }
  // Build the Server handle object with serve()/stop() methods. The id
  // attribute keys the registry lookup (stable across GC address reuse).
  {
    std::lock_guard<std::mutex> lock(g_serversMutex);
    srv->id = ++g_serverIdSeq;
    g_servers.push_back(srv);
  }
  LangSlot obj = api->NewContainer(api, LANG_CONTAINER_NONE);
  srv->selfObj = obj.value.ptrVal;
  api->Retain(api, obj, nullptr);  // server outlives the user's handle
  api->Set(api, LangSlotObject(srv->selfObj), api->MakeString(api, "__srvId", strlen("__srvId")),
           api->MakeInt(api, (int64_t)srv->id), LANG_SET_PUT);
  api->Set(api, LangSlotObject(srv->selfObj), api->MakeString(api, "serve", strlen("serve")),
           NewFn(api, (LangNativeFunc)HttpServerServe, nullptr, 0, nullptr), LANG_SET_PUT);
  api->Set(api, LangSlotObject(srv->selfObj), api->MakeString(api, "stop", strlen("stop")),
           NewFn(api, (LangNativeFunc)HttpServerStop, nullptr, 0, nullptr), LANG_SET_PUT);
  hlogi("[HttpAdapter] server created %s:%d", host, port);
  return obj;
}
// Server.serve(): dual-mode. Parks the calling coroutine until the server
// stops (stop() initiated or process exit); returns void. Embedded runs with
// no coroutine drive the blocking-dequeue loop instead.
static LangSlot HttpServerServe(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  auto *localData = HttpServerDataFor(api, LangReceiverPtr(api));
  if (localData == nullptr) {
    RaiseErr(api, "TypeError", "Server.serve: unknown server object");
    return api->MakeVoid(api);
  }
  if (localData->queueServer == nullptr) {
    // Already stopped: nothing to wait for.
    return api->MakeVoid(api);
  }
  if (api->coro->Frame(api) == nullptr) {
    // Embedded run without coroutines: synchronous blocking-dequeue loop on
    // the calling thread until the server is closed. Each request is handled
    // synchronously (handler native calls run inline).
    while (true) {
      HttpQueueRequestPtr req = HttpHvDequeueRequestBlocking(localData->queueServer);
      if (req == nullptr) {
        break;  // server closed
      }
      LangSlot reqDict = BuildRequestDict(api, req);
      HttpHvRequestReleasePayload(req);
      LangSlot result = api->MakeVoid(api);
      api->Call(api, localData->handlerFunc, &reqDict, 1, &result);
      if (result.type == LANG_SLOT_OBJECT) {
        api->Retain(api, result, nullptr);
      }
      bool stopRequested = HttpApplyHandlerResult(api, localData, req, result, false);
      if (result.type == LANG_SLOT_OBJECT) {
        api->Release(api, result);
      }
      if (stopRequested) {
        HttpServerBeginStop(localData);
      }
    }
    HttpServerDataTeardown(localData);
    return api->MakeVoid(api);
  }
  if (localData->serveCtx != nullptr) {
    // Re-entry after resume (resumeContext set) OR a second serve() call.
    if (api->coro->ResumeContext(api) == localData->serveCtx) {
      // Normal resume after graceful stop: finalize and return void.
      HttpServerDataTeardown(localData);
      return api->MakeVoid(api);
    }
    RaiseErr(api, "RuntimeError", "Server.serve: server is already being served");
    return api->MakeVoid(api);
  }
  auto *ctx = new HttpServerCtx{localData};
  localData->serveCtx = ctx;
  localData->serveCoro = api->coro->Frame(api);
  {
    LangParkOpts servePark{};
    servePark.structSize = sizeof(LangParkOpts);
    servePark.ioContext = ctx;
    servePark.cleanup = HttpServerServeCtxCleanup;
    servePark.abandon = HttpServerServeCtxAbandon;
    int resumed = LANG_RESUMED;
    if (api->coro->Park(api, &servePark, &resumed) != LANG_OK) {
      // Nested-native park refusal: the serve coroutine never parks, so the
      // serving marker must be released here exactly as the cancel-time
      // abandonment would (implicit graceful stop, reusable server object).
      LangParkInfo refuseInfo{};
      refuseInfo.structSize = sizeof(LangParkInfo);
      refuseInfo.ctx = ctx;
      HttpServerServeCtxAbandon(api, &refuseInfo);
      return api->MakeVoid(api);
    }
  }
  return api->MakeVoid(api);
}
// Server.stop(): synchronous, idempotent, non-blocking. Initiates the
// graceful shutdown; the parked serve() resumes once the drain completed.
static LangSlot HttpServerStop(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  auto *localData = HttpServerDataFor(api, LangReceiverPtr(api));
  if (localData == nullptr) {
    RaiseErr(api, "TypeError", "Server.stop: unknown server object");
    return api->MakeVoid(api);
  }
  if (localData->queueServer == nullptr) {
    return api->MakeVoid(api);  // already stopped (idempotent)
  }
  HttpServerBeginStop(localData);
  return api->MakeVoid(api);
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
  // Extension matching is case-insensitive (IMG.PNG serves image/png); a
  // caller's file naming must not change the declared content type.
  auto endsWith = [&path](const char *suffix) {
    size_t n = std::strlen(suffix);
    return path.size() >= n && strcasecmp(path.c_str() + (path.size() - n), suffix) == 0;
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
LangSlot HttpStaticFile(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_OBJECT || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "http.staticFile requires (req: dict, rootDir: str)");
    return api->MakeVoid(api);
  }
  LangSlot pathSlot = api->Get(api, LangSlotObject(args[0].value.ptrVal), api->MakeString(api, "path", strlen("path")),
                               LANG_READ_HAND_OUT);
  if (pathSlot.type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "http.staticFile: req.path must be a string");
    return api->MakeVoid(api);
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
  if (!fsPath.empty() && api->policy->EnforceCapability != nullptr) {
    // The served path is computed here from the URL, so the call-boundary
    // gate cannot judge it: enforce fs.read on the resolved file itself.
    api->policy->EnforceCapability(api, "fs.read", fsPath.c_str());
  }
  std::string body;
  bool ok = false;
  if (!fsPath.empty()) {
    // Only regular files are served. A FIFO (or device node) planted under
    // the root would otherwise block the handler coroutine inside the open
    // until a writer appears - a non-regular entry is a 404, same as a
    // missing file.
    struct stat rst;
    if (::stat(fsPath.c_str(), &rst) == 0 && S_ISREG(rst.st_mode)) {
      // The whole-file read runs inline in a handler coroutine on an executor
      // thread - a large file or a slow/stale NFS handle would stall the
      // executor outside any safepoint accounting. The stream work is pure
      // C++ I/O (no GC-heap access), so it holds a native wait point.
      api->vm->BeginNativeWait(api);
      std::ifstream f(fsPath, std::ios::binary);
      if (f) {
        std::ostringstream ss;
        ss << f.rdbuf();
        body = ss.str();
        ok = true;
      }
      api->vm->EndNativeWait(api);
    }
  }
  LangSlot resp = api->NewContainer(api, LANG_CONTAINER_DICT);
  {
    LangSlot k = MkStr(api, "status");
    LangSlot v = api->MakeInt(api, ok ? 200 : 404);
    api->Set(api, resp, k, v, LANG_SET_PUT);
  }
  {
    LangSlot k = MkStr(api, "body");
    // Binary-faithful body: a bytes value carries the file bytes whole (NUL
    // bytes included). The response-sending path consumes bytes bodies
    // directly, so images and other binary assets are not cut at the first
    // NUL of a string conversion.
    LangSlot v = ok ? api->MakeBytes(api, body.data(), (int)body.size()) : MkStr(api, "Not Found");
    api->Set(api, resp, k, v, LANG_SET_PUT);
  }
  {
    LangSlot k = MkStr(api, "contentType");
    LangSlot v = MkStr(api, ok ? HttpStaticMimeType(fsPath) : "text/plain");
    api->Set(api, resp, k, v, LANG_SET_PUT);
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
static bool ParseMethodArgs(LangModuleApi *api, const LangSlot *args, int argc, HttpMethodCall &call, bool hasBody) {
  int urlIdx = 0;
  int bodyIdx = hasBody ? 1 : -1;
  int hdrIdx = hasBody ? 2 : 1;
  if (argc < (hasBody ? 2 : 1)) {
    RaiseErr(api, "TypeError", "http request requires (url: str[, body: str|bytes][, headers: dict])");
    return false;
  }
  if (args[urlIdx].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "http request requires (url: str[, body: str|bytes][, headers: dict])");
    return false;
  }
  if (hasBody && args[bodyIdx].type != LANG_SLOT_STRING && args[bodyIdx].type != LANG_SLOT_BYTES) {
    RaiseErr(api, "TypeError", "http request requires (url: str[, body: str|bytes][, headers: dict])");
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
  if (!HttpValidateUrl(api, call.url, "http.request")) {
    return false;
  }
  if (argc > hdrIdx && args[hdrIdx].type == LANG_SLOT_OBJECT) {
    LangSlot iterSlot12 = api->Iter(api, args[hdrIdx], LANG_READ_HAND_OUT);
    LangSlot iterKey12{};
    iterKey12.type = LANG_SLOT_VOID;
    LangSlot iterVal12{};
    iterVal12.type = LANG_SLOT_VOID;
    while (api->Next(api, iterSlot12, &iterKey12, &iterVal12)) {
      if ([](LangModuleApi *api, LangSlot *key, LangSlot *val, void *userCtx) -> int {
            (void)api;
            if (key->type == LANG_SLOT_STRING && val->type == LANG_SLOT_STRING) {
              auto *headers = static_cast<std::vector<HttpHvHeader> *>(userCtx);
              headers->push_back({strdup(key->value.strVal), strdup(val->value.strVal)});
            }
            return 0;
          }(api, &iterKey12, &iterVal12, &call.headers) != 0) {
        break;
      }
    };
  }
  // CR/LF injection check; a violation frees the pairs and reports.
  if (!HttpValidateHeaders(api, call.headers, "http.request")) {
    return false;
  }
  // Optional timeouts follow the headers slot (timeout, connectTimeout).
  if (argc > hdrIdx + 1 && !HttpTimeoutSeconds(api, args[hdrIdx + 1], "http.request", call.timeoutSec)) {
    return false;
  }
  if (argc > hdrIdx + 2 && !HttpTimeoutSeconds(api, args[hdrIdx + 2], "http.request", call.connectTimeoutSec)) {
    return false;
  }
  // TLS keyword arguments (verify, caBundle) follow the timeouts.
  if (!HttpVerifyKwArgs(api, args, argc, hdrIdx + 3, hdrIdx + 4, call.verifyPeer, call.caBundle)) {
    return false;
  }
  return true;
}
static LangSlot HttpDoMethod(LangModuleApi *api, const LangSlot *args, int argc, const char *method, bool hasBody) {
  HttpContext *ctx = (HttpContext *)api->coro->ResumeContext(api);
  if (ctx != nullptr) {
    // Request failed before any HTTP response: throw the typed exception
    // The transport failure throws its typed exception instead of returning a null response.
    if (ctx->errcode != 0) {
      RaiseHttpCtxError(api, ctx);
      return api->MakeVoid(api);
    }
    hlogd("[HttpAdapter] %s resume: status=%d bodyLen=%ld", method, ctx->resultStatus, ctx->resultInt);
    LangSlot result = HttpMakeResponseObject(api, ctx);
    HttpContextFree(ctx);
    return result;
  }
  HttpMethodCall call;
  if (!ParseMethodArgs(api, args, argc, call, hasBody)) {
    // ParseMethodArgs reported the specific failure (argument shape,
    // URL scheme, header injection, timeout type).
    return api->MakeVoid(api);
  }
  hlogd("[HttpAdapter] %s %s timeout=%.1fs headers=%d", method, call.url, call.timeoutSec, (int)call.headers.size());
  ctx = HttpContextNew();
  ctx->langCoro = api->coro->Frame(api);
  ctx->langApi = api;
  ctx->timeoutSec = call.timeoutSec;
  HttpHvDoAsync(method, call.url, call.body, call.bodyLen, call.headers.data(), (int)call.headers.size(),
                call.timeoutSec, call.connectTimeoutSec, call.verifyPeer, call.caBundle.c_str(), api, HttpOnResponse,
                ctx);
  HttpArmVirtualTimeout(api, ctx, call.timeoutSec);
  for (const auto &h : call.headers) {
    free((void *)h.name);
    free((void *)h.value);
  }
  try {
    {
      LangParkOpts parkOpts{};
      parkOpts.structSize = sizeof(LangParkOpts);
      parkOpts.ioContext = ctx;
      parkOpts.cleanup = HttpContextCleanup;
      int resumed = LANG_RESUMED;
      if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
        // A nested-native park refusal: the pending RuntimeError is raised at
        // the call boundary; return MakeVoid without further VM calls.
        return api->MakeVoid(api);
      }
    }
  } catch (...) {
    // Nested-native park refusal (see the GET path): the worker's completion
    // callback releases the abandoned context.
    ctx->cancelled = 1;
    throw;
  }
  return api->MakeVoid(api);
}
LangSlot HttpPut(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return HttpDoMethod(api, args, argc, "PUT", true);
}
LangSlot HttpDelete(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return HttpDoMethod(api, args, argc, "DELETE", false);
}
LangSlot HttpPatch(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return HttpDoMethod(api, args, argc, "PATCH", true);
}
LangSlot HttpHead(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return HttpDoMethod(api, args, argc, "HEAD", false);
}
LangSlot HttpOptions(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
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
LangSlot HttpRequest(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  HttpContext *ctx = (HttpContext *)api->coro->ResumeContext(api);
  if (ctx != nullptr) {
    // Resume after the transport answered: the method name only labels the
    // log line, so the original argument array is not needed.
    return HttpDoMethod(api, args, argc, "REQUEST", true);
  }
  if (argc < 2 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "http.request requires (method: str, url: str, ...)");
    return api->MakeVoid(api);
  }
  const char *methodName = args[0].value.strVal;
  if (!IsHttpToken(methodName)) {
    RaiseErr(api, "ValueError",
             "http.request: method must be a non-empty HTTP token without spaces or control characters");
    return api->MakeVoid(api);
  }
  // Resolve to the spelling the request line carries: known methods are sent
  // in their canonical uppercase form, unknown extension methods are refused
  // instead of being rewritten to another verb.
  const char *method = HttpHvCanonicalMethod(methodName);
  if (method == nullptr) {
    std::string msg = std::string("http.request: unsupported HTTP method '") + methodName + "'";
    RaiseErr(api, "ValueError", msg.c_str());
    return api->MakeVoid(api);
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
