#ifndef __HTTP_CONTEXT_H__
#define __HTTP_CONTEXT_H__

#include <stddef.h>

#include <atomic>

typedef struct HttpContext {
  void *handle{nullptr};
  void *langCoro{nullptr};
  void *langApi{nullptr};
  int resultType{0};
  long resultInt{0};
  const char *resultStr{nullptr};
  // Response status code (0 if request failed before any HTTP response).
  int resultStatus{0};
  // Response headers as parallel arrays of NUL-terminated strings; owned by
  // the context and freed in HttpContextFree.
  char **resultHeaderNames{nullptr};
  char **resultHeaderValues{nullptr};
  int resultNumHeaders{0};
  // Request failure info (all zero/null on success). errClass is a
  // HttpErrClass value (see http_hv.h); errcode the raw hv return value;
  // errHost/errPort the URL host/port for the .peerHost/.peerPort attrs.
  // errHost is heap-allocated (strdup) and freed in HttpContextFree.
  int errcode{0};
  int errClass{0};
  char *errHost{nullptr};
  int errPort{0};
  // Requested total timeout in seconds (for the TimeoutError .timeoutSec attr).
  double timeoutSec{0.0};
  // Streaming POST state. Points to a heap-allocated
  // std::shared_ptr<HttpStreamState> (see http_hv.h). Non-null only while an
  // http.post(url, body, headers, chunkCb) streaming call is in flight.
  void *streamShared{nullptr};
  // Set when the calling coroutine abandoned this context without parking on
  // it (a nested-native park refusal reports through the status channel, and
  // the worker thread still holds the raw pointer for the completion
  // callback). HttpOnResponse frees such a context instead of resuming the
  // dead coroutine, so the abandoned wait neither leaks nor dereferences.
  // Atomic: the abandoning thread and the completion side read it without a
  // common lock.
  std::atomic<int> cancelled{0};
  // Overall-deadline timer (the event-loop handle) and the resolution marker:
  // the adapter arms a timer at the requested total timeout while the pool
  // worker runs the libhv sync request, and on Windows the transport's own
  // budgets do not preempt the connect phase (the stack's unreachable verdict
  // lands first). Whoever resolves first wins. When the timer wins it resumes
  // the coroutine with deferredFree=1 - the context stays alive for the
  // worker's late delivery, which frees it (the resolved marker makes that
  // delivery drop the result and reclaim the context). resolved and
  // deferredFree are atomic for the same cross-thread visibility reason as
  // cancelled; freed makes HttpContextFree itself reclaim-once so a repeated
  // or racing release can never double-free the owned pointers.
  std::atomic<void *> timerHandle{nullptr};  // exchanged on release so a racing closer frees the handle exactly once
  std::atomic<int> resolved{0};
  std::atomic<int> deferredFree{0};
  std::atomic<int> freed{0};
} HttpContext;

HttpContext *HttpContextNew(void);
void HttpContextFree(HttpContext *ctx);

#endif
