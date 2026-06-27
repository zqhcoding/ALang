#include "fs_context.h"
#include <cstdlib>
#include <cstring>

FsContext *FsContextNew(const char *path, const char *mode) {
  FsContext *ctx = (FsContext *)calloc(1, sizeof(FsContext));
  if (ctx == nullptr) {
    return nullptr;
  }
  ctx->path = strdup(path);
  ctx->mode = strdup(mode);
  ctx->isOpen = 0;
  ctx->fileHandle = nullptr;
  ctx->pendingAsync = 0;
  return ctx;
}

void FsContextFree(FsContext *ctx) {
  if (ctx != nullptr) {
    if (ctx->fileHandle != nullptr && ctx->isOpen) {
      fclose(ctx->fileHandle);
    }
    free(ctx->path);
    free(ctx->mode);
    free(ctx);
  }
}

FsAsyncContext *FsAsyncContextNew(void) {
  FsAsyncContext *ctx = (FsAsyncContext *)calloc(1, sizeof(FsAsyncContext));
  return ctx;
}

void FsAsyncContextFree(FsAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  free(ctx->path);
  free(ctx->mode);
  free(ctx->destPath);
  free(ctx->content);
  free(ctx->errorMsg);
  free(ctx);
}
