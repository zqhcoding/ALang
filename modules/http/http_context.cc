#include "http_context.h"
#include <cstdlib>

HttpContext *HttpContextNew(void) { return (HttpContext *)calloc(1, sizeof(HttpContext)); }

void HttpContextFree(HttpContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  if (ctx->resultStr != nullptr) {
    free((void *)ctx->resultStr);
  }
  free(ctx);
}
