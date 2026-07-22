#ifndef __HTTP_HV_H__
#define __HTTP_HV_H__

#include "http_context.h"
#include "lang_module.h"
#include <stdint.h>
#include <stddef.h>

#ifndef AL_API
#ifdef _WIN32
#define AL_API __declspec(dllexport)
#else
#define AL_API __attribute__((visibility("default")))
#endif
#endif

struct HttpHvResult {
  int status;
  char *body;
  int bodyLen;
};

typedef void (*HttpHvCallback)(void *ctx, HttpHvResult *result);

struct HttpHvHeader {
  const char *name;
  const char *value;
};

// Generic async HTTP request for any method.
// Callers must ensure method is a valid HTTP method string.
void HttpHvDoAsync(const char *method, const char *url, const char *body, int bodyLen, HttpHvHeader *headers,
                   int numHeaders, LangModuleApi *api, HttpHvCallback cb, void *ctx);

void HttpHvGetAsync(const char *url, LangModuleApi *api, HttpHvCallback cb, void *ctx);

void HttpHvPostAsync(const char *url, const char *body, int bodyLen, HttpHvHeader *headers, int numHeaders,
                     LangModuleApi *api, HttpHvCallback cb, void *ctx);

struct HttpHvRoute {
  const char *path;
  const char *body;
};

void *HttpHvServe(const char *host, int port, HttpHvRoute *routes, int numRoutes);

void *HttpHvServeDir(const char *host, int port, const char *dir);

// Queue-mode request info (opaque)
typedef struct HttpQueueRequest HttpQueueRequest;

// Queue-mode server: starts libhv with request queueing.
// Uses http_ctx_handler for SSE streaming support (HttpResponseWriter access).
// The wakeupCb is called from the libhv worker thread when a new request arrives.
void *HttpHvServeQueue(const char *host, int port, void (*wakeupCb)(void *ctx), void *wakeupCtx);

// Dequeue a pending request (returns NULL if queue empty).
HttpQueueRequest *HttpHvDequeueRequest(void *server);

// Get request info (caller should copy strings before responding).
const char *HttpHvRequestMethod(HttpQueueRequest *req);
const char *HttpHvRequestPath(HttpQueueRequest *req);
const char *HttpHvRequestBody(HttpQueueRequest *req);
int HttpHvRequestNumHeaders(HttpQueueRequest *req);
const char *HttpHvRequestHeaderName(HttpQueueRequest *req, int i);
const char *HttpHvRequestHeaderValue(HttpQueueRequest *req, int i);

// Set the response on a request and signal the waiting libhv thread.
void HttpHvRespondRequest(HttpQueueRequest *req, int statusCode, const char *body, const char *contentType);

// Start a streaming (SSE) response — sends headers via HttpResponseWriter,
// keeps connection open. The writer is stored in req for subsequent SSE writes.
void HttpHvStreamStart(HttpQueueRequest *req, int statusCode, const char *contentType);

// Write an SSE event to the streaming response via HttpResponseWriter.
// Data is sent immediately to the client (not buffered).
void HttpHvStreamWrite(HttpQueueRequest *req, const char *data, int dataLen);

// End the streaming response — closes the connection via HttpResponseWriter
// and frees the request object.
void HttpHvStreamEnd(HttpQueueRequest *req);

void HttpHvClose(void *server);

void HttpHvCleanupClient(void);

#endif
