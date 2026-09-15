#include "fs_context.h"
#include "lang_module.h"
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

// Live async-dispatch context registry. An FsAsyncContext is normally freed by
// the coroutine resume handler after the worker completes. Two windows escape
// that: the worker still in flight at process exit, and the span between
// CoroUnblock (which unwraps the frame's cleanup entry, handing the ctx back
// to the module) and the resume handler actually running - if the VM exits in
// that span, nobody owns the ctx. The registry tracks live contexts so the
// module-namespace __finalize sweep (FsAsyncShutdownSweep, registered by
// module init) can free the leftovers during ReleaseAll. All frees go through
// FsAsyncContextFree, which unregisters first, so the sweep cannot double-free.
// A worker completing after the sweep still leaks its ctx (the blocking work
// queue is non-joinable by design - a worker may wait on a FIFO forever).
static std::mutex g_fsAsyncMutex;
static std::vector<FsAsyncContext *> g_liveFsAsync;

FsContext *FsContextNew(const char *path, const char *mode) {
  FsContext *ctx = (FsContext *)calloc(1, sizeof(FsContext));
  if (ctx == nullptr) {
    return nullptr;
  }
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

FsAsyncContext *FsAsyncContextNew(void) {
  FsAsyncContext *ctx = (FsAsyncContext *)calloc(1, sizeof(FsAsyncContext));
  if (ctx != nullptr) {
    std::lock_guard<std::mutex> lock(g_fsAsyncMutex);
    g_liveFsAsync.push_back(ctx);
  }
  return ctx;
}

void FsAsyncContextFree(FsAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(g_fsAsyncMutex);
    for (auto it = g_liveFsAsync.begin(); it != g_liveFsAsync.end(); ++it) {
      if (*it == ctx) {
        g_liveFsAsync.erase(it);
        break;
      }
    }
  }
  free(ctx->path);
  free(ctx->mode);
  free(ctx->destPath);
  free(ctx->content);
  free(ctx->errorMsg);
  free(ctx->origPath);
  free(ctx);
}

LangSlot FsAsyncShutdownSweep(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  std::vector<FsAsyncContext *> leftovers;
  {
    std::lock_guard<std::mutex> lock(g_fsAsyncMutex);
    leftovers.swap(g_liveFsAsync);
  }
  for (auto *ctx : leftovers) {
    FsAsyncContextFree(ctx);
  }
  return api->MakeVoid();
}
