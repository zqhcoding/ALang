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
} HttpContext;

HttpContext *HttpContextNew(void);
void HttpContextFree(HttpContext *ctx);

#endif
