#ifndef __HTTP_CONTEXT_H__
#define __HTTP_CONTEXT_H__

#include <stddef.h>

typedef struct HttpContext {
  void *handle;
  void *alangCoro;
  void *alangApi;
  int resultType;
  long resultInt;
  const char *resultStr;
} HttpContext;

HttpContext *HttpContextNew(void);
void HttpContextFree(HttpContext *ctx);

#endif
