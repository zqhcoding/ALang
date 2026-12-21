#ifndef __HTTP_HV_H__
#define __HTTP_HV_H__

#include "http_context.h"
#include "lang_module.h"
#include <stdint.h>
#include <stddef.h>
#include <memory>
#include <string>
#include <deque>
#include <mutex>
#include <vector>
#include <utility>

#ifndef AL_API
#ifdef _WIN32
#define AL_API __declspec(dllexport)
#else
#define AL_API __attribute__((visibility("default")))
#endif
#endif

// Request failure classification (result->errClass),
// The adapter maps these to the typed exceptions the module defines.
enum HttpErrClass {
  kHttpErrNone = 0,
  kHttpErrTimeout = 1,  // request timed out (hv ERR_TASK_TIMEOUT)
  kHttpErrDns = 2,      // URL host resolution failed
  kHttpErrRefused = 3,  // connection refused (ECONNREFUSED)
  kHttpErrOther = 4,    // any other failure (protocol, reset, ...)
  kHttpErrTls = 5,      // TLS certificate verification / handshake failure
};

struct HttpHvResult {
  int status;
  char *body;
  int bodyLen;
  // Response headers as parallel arrays of NUL-terminated strings. numHeaders
  // entries each. Owned by the result (HttpHvResultFree must free them).
  char **headerNames;
  char **headerValues;
  int numHeaders;
  // Failure info (all zero/null on success). errcode is the raw hv
  // http_client_send return value (negative socket errno or ERR_TASK_TIMEOUT);
  // errHost/errPort are the URL's host/port for .peerHost/.peerPort attrs.
  int errcode;
  int errClass;  // HttpErrClass
  char *errHost;
  int errPort;
};

// Free a HttpHvResult and its owned buffers (body + header arrays + error
// host). Safe to call with nullptr. The HttpOnResponse adapter steals
// result->body by nulling it; this helper still frees the header arrays in
// that case.
void HttpHvResultFree(HttpHvResult *result);

// Register the module-namespace __finalize that sweeps unconsumed worker
// result marshals at VM shutdown (ReleaseAll). Call once from module init.
void HttpHvRegisterShutdownSweep(LangModuleApi *api);

typedef void (*HttpHvCallback)(void *ctx, HttpHvResult *result);

struct HttpHvHeader {
  const char *name;
  const char *value;
};

// Canonical spelling of a method name the transport can put into the request
// line, or nullptr when the name is not supported. The lookup ignores case;
// the returned pointer is a static string owned by the method table.
const char *HttpHvCanonicalMethod(const char *method);

// Generic async HTTP request for any method.
// Callers must ensure method is a valid HTTP method string.
// timeoutSec is the overall/read timeout; connectTimeoutSec the connect phase
// timeout. Zero means the libhv default applies.
// verifyPeer controls certificate verification (default true, SPEC
// sec.12.3.2); caBundle optionally names a CA bundle file for this request.
void HttpHvDoAsync(const char *method, const char *url, const char *body, int bodyLen, HttpHvHeader *headers,
                   int numHeaders, double timeoutSec, double connectTimeoutSec, bool verifyPeer, const char *caBundle,
                   LangModuleApi *api, HttpHvCallback cb, void *ctx);

void HttpHvGetAsync(const char *url, double timeoutSec, double connectTimeoutSec, bool verifyPeer, const char *caBundle,
                    LangModuleApi *api, HttpHvCallback cb, void *ctx);

void HttpHvPostAsync(const char *url, const char *body, int bodyLen, HttpHvHeader *headers, int numHeaders,
                     double timeoutSec, double connectTimeoutSec, bool verifyPeer, const char *caBundle,
                     LangModuleApi *api, HttpHvCallback cb, void *ctx);

// ========== Streaming POST ==========

// Mutable state shared between the streaming worker thread, the coroutine
// resume path, and the event-loop wakeups. Lifecycle is managed via shared_ptr:
//  - the caller (HttpContext.streamShared) holds one copy,
//  - the detached worker thread holds one copy until it exits,
//  - each posted wakeup holds one copy until it fires.
// The state outlives the HttpContext if the coroutine is abandoned, so the
// worker never touches freed memory.
struct HttpStreamState {
  std::mutex mtx;
  std::deque<std::string> chunks;  // pending body chunks for the coroutine to drain
  std::string deliveredBody;       // body content handed to chunkCb across all resumes
  std::string errorMsg;            // non-empty if the request failed
  int errClass{kHttpErrNone};      // failure classification (typed exceptions)
  int errcode{0};                  // raw hv/socket error code
  std::string errHost;             // URL host (ConnectionRefusedError attrs)
  int errPort{0};
  bool streamDone{false};  // worker finished receiving
  bool abort{false};       // coroutine requested early stop
  bool active{false};      // coroutine is still interested in wakeups
  LangModuleApi *api{nullptr};
  void *langCoro{nullptr};
  void *httpCtx{nullptr};                                            // the HttpContext to pass as resumeContext
  LangSlot chunkCb;                                                  // ALang chunk callback (Retained ref)
  int responseStatus{0};                                             // HTTP status code captured by the worker
  std::vector<std::pair<std::string, std::string>> responseHeaders;  // response headers
  // Teardown latch captured at submit time: the detached stream worker must
  // not post wakeups once the VM began destruction. Plain fn pointer so the
  // check needs no api dereference.
  bool (*isShuttingDown)(LangModuleApi *) = nullptr;
};

// Streaming POST: sends the request in a detached worker thread and delivers
// each decoded body chunk to the coroutine via event-loop wakeups (one wakeup
// per chunk). The caller parks on the coroutine table's Park until the stream is
// done or aborted. state must have api/langCoro/httpCtx/active/chunkCb set.
void HttpHvPostStreamAsync(const char *url, const char *body, int bodyLen, HttpHvHeader *headers, int numHeaders,
                           double timeoutSec, double connectTimeoutSec, bool verifyPeer, const char *caBundle,
                           const std::shared_ptr<HttpStreamState> &state);

// VM-shutdown sweep for pending worker-result marshals (registered as the
// module __finalize hook). Exported so the module layer can chain the
// server-registry sweep into the same finalizer.
LangSlot HttpHvPendingMarshalSweep(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Queue-mode request handle (opaque). Shared ownership: the queue, the
// in-flight handler, and any per-request stream object the handler handed
// out hold references, so a stream object stays valid (and inert after
// end/respond) no matter which side finishes first.
typedef struct HttpQueueRequest HttpQueueRequest;
using HttpQueueRequestPtr = std::shared_ptr<HttpQueueRequest>;

// Queue-mode server: starts libhv with request queueing.
// Uses http_ctx_handler for SSE streaming support (HttpResponseWriter access).
// The wakeupCb is called from the libhv worker thread when a new request arrives.
// certFile/keyFile (both or neither) enable a TLS listener: the requested
// port then serves https only (server-side TLS).
void *HttpHvServeQueue(const char *host, int port, void (*wakeupCb)(void *ctx), void *wakeupCtx, const char *certFile,
                       const char *keyFile);

// Dequeue a pending request (returns NULL if queue empty).
HttpQueueRequestPtr HttpHvDequeueRequest(void *server);

// Blocking dequeue: waits until a request is queued or the server is stopped.
// Used by main-context handler-mode serve (no libhv wakeup -> no coroutine).
HttpQueueRequestPtr HttpHvDequeueRequestBlocking(void *server);

// Graceful stop step 1: reject NEW requests (503) while already accepted
// ones keep draining. The listener and loop still close in HttpHvClose.
void HttpHvStopAccept(void *server);

// Number of requests queued but not yet dequeued by the handler flow.
int HttpHvPendingCount(void *server);

// Get request info (caller should copy strings before responding).
const char *HttpHvRequestMethod(const HttpQueueRequestPtr &req);
const char *HttpHvRequestPath(const HttpQueueRequestPtr &req);
const char *HttpHvRequestBody(const HttpQueueRequestPtr &req);
// Exact request body length in bytes: the body may contain NUL bytes, so a
// strlen-based consumer truncates it silently.
int HttpHvRequestBodyLen(const HttpQueueRequestPtr &req);
int HttpHvRequestNumHeaders(const HttpQueueRequestPtr &req);
const char *HttpHvRequestHeaderName(const HttpQueueRequestPtr &req, int i);
const char *HttpHvRequestHeaderValue(const HttpQueueRequestPtr &req, int i);

// Release the raw payload copies (request body) once the request dict has
// been built: the dict holds its own strings, so a large body is not kept
// twice for as long as the request is referenced by a stream handle.
void HttpHvRequestReleasePayload(const HttpQueueRequestPtr &req);

// Set the response on a request and signal the waiting libhv thread.
// bodyLen is the exact body length in bytes (the body may contain NULs).
void HttpHvRespondRequest(const HttpQueueRequestPtr &req, int statusCode, const char *body, int bodyLen,
                          const char *contentType);

// Start a streaming (SSE) response: flushes any writes buffered before the
// start, marks the request started. The writer is stored in req for
// subsequent SSE writes.
void HttpHvStreamStart(const HttpQueueRequestPtr &req, int statusCode, const char *contentType);

// Write an SSE event to the streaming response via HttpResponseWriter (data
// is sent immediately to the client, not buffered). A write issued before
// HttpHvStreamStart is buffered in request order. Returns false when the
// request is already closed (responded or stream-ended); the caller maps
// that to the typed stream error.
bool HttpHvStreamWrite(const HttpQueueRequestPtr &req, const char *data, int dataLen);

// End the streaming response - closes the connection via HttpResponseWriter.
// The request object is released when the last shared reference drops.
void HttpHvStreamEnd(const HttpQueueRequestPtr &req);

void HttpHvClose(void *server);

#endif
