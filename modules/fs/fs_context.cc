#include "posix_compat.h"
#include "fs_context.h"
#include "fs_watch.h"
#include "lang_module.h"
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

// Live async-dispatch context registry. An FsAsyncContext is reference
// counted: one reference belongs to the coroutine side (released by the
// resume handler after the worker completes, or by the exit teardown when
// the coroutine is abandoned in WAITING), one to the in-flight work item
// while it is queued or running on BlockingWorkQueue. Two windows escape the
// normal resume path: the worker still in flight at process exit, and the
// span between the wake (which unwraps the frame's cleanup entry, handing
// the ctx back to the module) and the resume handler actually running. The
// registry tracks live contexts so the module-namespace __finalize sweep
// (FsAsyncShutdownSweep, registered by module init) can drop the
// coroutine-side reference of any context the exit cleanup entry did not
// reach. All decrements go through the registry mutex and remove the context
// from the registry, so no path can double-release a dropped reference, and
// a worker holding its work-item reference always sees a valid context even
// when the exit teardown runs mid-operation.
static std::mutex g_fsAsyncMutex;
static std::vector<FsAsyncContext *> g_liveFsAsync;

// Caller holds g_fsAsyncMutex. Unregister + drop one reference; true when
// the caller must destroy the context.
static bool FsAsyncReleaseLocked(FsAsyncContext *ctx) {
  for (auto it = g_liveFsAsync.begin(); it != g_liveFsAsync.end(); ++it) {
    if (*it == ctx) {
      g_liveFsAsync.erase(it);
      break;
    }
  }
  return --ctx->refs <= 0;
}

static void FsAsyncDestroy(FsAsyncContext *ctx) {
  free(ctx->path);
  free(ctx->mode);
  free(ctx->destPath);
  free(ctx->content);
  free(ctx->errorMsg);
  free(ctx->origPath);
  free(ctx);
}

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
    // One reference = coroutine side (resume handler or exit teardown); the
    // work item takes its own reference before the submit.
    ctx->refs = 1;
    ctx->abandoned = false;
    std::lock_guard<std::mutex> lock(g_fsAsyncMutex);
    g_liveFsAsync.push_back(ctx);
  }
  return ctx;
}

void FsAsyncContextFree(FsAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  bool dead = false;
  {
    std::lock_guard<std::mutex> lock(g_fsAsyncMutex);
    dead = FsAsyncReleaseLocked(ctx);
  }
  if (dead) {
    FsAsyncDestroy(ctx);
  }
}

void FsAsyncContextAcquire(FsAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(g_fsAsyncMutex);
  ++ctx->refs;
}

bool FsAsyncContextCoroAlive(FsAsyncContext *ctx) {
  if (ctx == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_fsAsyncMutex);
  return !ctx->abandoned;
}

void FsAsyncContextReleaseCoroRef(FsAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  bool dead = false;
  {
    std::lock_guard<std::mutex> lock(g_fsAsyncMutex);
    ctx->abandoned = true;
    dead = FsAsyncReleaseLocked(ctx);
  }
  if (dead) {
    FsAsyncDestroy(ctx);
  }
}

LangSlot FsAsyncShutdownSweep(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  // Stop every active file watch and wake its parked waiters: the watcher
  // threads are detached and observe the stop within their wait timeout,
  // closing their OS resources without touching VM state afterwards.
  fswatch::StopAllWatches();
  std::vector<FsAsyncContext *> leftovers;
  {
    std::lock_guard<std::mutex> lock(g_fsAsyncMutex);
    leftovers.swap(g_liveFsAsync);
  }
  for (auto *ctx : leftovers) {
    // The exit cleanup entry (FsCoroContextCleanup) ran first and already
    // dropped the coroutine-side reference of every context it found on a
    // frame, clearing the registry entry. A context still in the registry
    // here never had its coroutine side released (frame without an entry),
    // so drop it now. The worker keeps its own reference until completion.
    FsAsyncContextReleaseCoroRef(ctx);
  }
  return api->MakeVoid(api);
}
