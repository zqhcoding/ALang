#include "os_context.h"

OsAsyncContext *OsAsyncContextNew(void) { return new OsAsyncContext(); }

void OsAsyncContextFree(OsAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  free(ctx->cmd);
  free(ctx->mode);
  free(ctx->resultStr);
  free(ctx->errorMsg);
  free(ctx->errorType);
  delete ctx;
}
