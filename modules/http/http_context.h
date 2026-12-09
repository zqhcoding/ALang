#ifndef __HTTP_CONTEXT_H__
#define __HTTP_CONTEXT_H__

#include <stddef.h>

typedef struct HttpContext {
  void *handle;
  void *langCoro;
  void *langApi;
  int resultType;
  long resultInt;
  const char *resultStr;
  // Response status code (0 if request failed before any HTTP response).
  int resultStatus;
  // Response headers as parallel arrays of NUL-terminated strings; owned by
  // the context and freed in HttpContextFree.
  char **resultHeaderNames;
  char **resultHeaderValues;
  int resultNumHeaders;
  // Request failure info (all zero/null on success). errClass is a
  // HttpErrClass value (see http_hv.h); errcode the raw hv return value;
  // errHost/errPort the URL host/port for the .peerHost/.peerPort attrs.
  // errHost is heap-allocated (strdup) and freed in HttpContextFree.
  int errcode;
  int errClass;
  char *errHost;
  int errPort;
  // Requested total timeout in seconds (for the TimeoutError .timeoutSec attr).
  double timeoutSec;
  // Streaming POST state. Points to a heap-allocated
  // std::shared_ptr<HttpStreamState> (see http_hv.h). Non-null only while an
  // http.post(url, body, headers, chunkCb) streaming call is in flight.
  void *streamShared;
  // Set when the calling coroutine abandoned this context without parking on
  // it (a nested-native park refusal throws past CoroBlockWithCleanup, and
  // the worker thread still holds the raw pointer for the completion
  // callback). HttpOnResponse frees such a context instead of resuming the
  // dead coroutine, so the abandoned wait neither leaks nor dereferences.
  int cancelled;
  // Overall-deadline timer (the event-loop handle) and the resolution marker:
  // the adapter arms a timer at the requested total timeout while the pool
  // worker runs the libhv sync request, and on Windows the transport's own
  // budgets do not preempt the connect phase (the stack's unreachable verdict
  // lands first). Whoever resolves first wins. When the timer wins it resumes
  // the coroutine with deferredFree=1 - the context stays alive for the
  // worker's late delivery, which frees it (the resolved marker makes that
  // delivery drop the result and reclaim the context).
  void *timerHandle;
  int resolved;
  int deferredFree;
} HttpContext;

HttpContext *HttpContextNew(void);
void HttpContextFree(HttpContext *ctx);

#endif
