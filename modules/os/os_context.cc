#include "os_context.h"

#include <cstdlib>

OsAsyncContext *OsAsyncContextNew(void) {
  OsAsyncContext *ctx = (OsAsyncContext *)calloc(1, sizeof(OsAsyncContext));
  return ctx;
}

void OsAsyncContextFree(OsAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  free(ctx->cmd);
  free(ctx->mode);
  free(ctx->resultStr);
  free(ctx->errorMsg);
  free(ctx->errorType);
  free(ctx);
}
