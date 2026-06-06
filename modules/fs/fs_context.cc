#include "fs_context.h"
#include <cstdlib>
#include <cstring>

FsContext *FsContextNew(const char *path, const char *mode) {
  FsContext *ctx = (FsContext *)malloc(sizeof(FsContext));
  ctx->path = strdup(path);
  ctx->mode = strdup(mode);
  ctx->isOpen = 0;
  ctx->fileHandle = nullptr;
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