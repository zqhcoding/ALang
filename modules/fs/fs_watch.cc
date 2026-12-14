// Registry, per-watch waiter FIFOs and the VM-thread wake plumbing for the
// fs file-change notification (see fs_watch.h). The platform backends live
// in fs_watch_posix.cc and fs_watch_win.cc.

#include "fs_watch.h"

#include <atomic>
#include <deque>
#include <map>

namespace fswatch {

namespace {

std::atomic<int> gActiveWatches{0};

// Per-watch FIFO of parked fs.waitChange contexts. Guarded by the registry
// mutex (the backend arrival, the park registration and the timeout/cleanup
// paths all touch it).
std::map<int, std::deque<FsWaitCtx *>> gWaitersByWatch;

// ---- Cross-thread context reference discipline (signal waiter pattern) ----

void CtxRetain(FsWaitCtx *ctx) { ctx->refs.fetch_add(1, std::memory_order_acq_rel); }

void CtxRelease(FsWaitCtx *ctx) {
  if (ctx->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
    delete ctx;
  }
}

// The VM-thread post: unblocks the parked coroutine. The poster has already
// staged the path or the timeout marker on the context.
void WakePosted(void *rawCtx) {
  auto *ctx = static_cast<FsWaitCtx *>(rawCtx);
  LangModuleApi *api = ctx->api;
  api->CoroUnblockByContext(api, ctx);
  CtxRelease(ctx);
}

// Posts the wake from a non-VM thread: retain for the in-flight post, then
// post; a dead context (resumed, abandoned, or shut down) skips the unblock.
void PostWake(FsWaitCtx *ctx) {
  CtxRetain(ctx);
  if (ctx->dead.load(std::memory_order_acquire)) {
    CtxRelease(ctx);
    return;
  }
  ctx->api->PostEventLoopCallback(WakePosted, ctx);
}

}  // namespace

WatchRegistry &WatchRegistry::Instance() {
  static WatchRegistry registry;
  return registry;
}

WatchEntry *WatchRegistry::Add(const std::string &rootPath, LangModuleApi *api) {
  std::lock_guard<std::mutex> lock(mu);
  const int id = nextId_;
  auto entry = std::make_unique<WatchEntry>();
  entry->id = id;
  entry->rootPath = rootPath;
  entry->api = api;
  WatchEntry *raw = entry.get();
  watches_.emplace(id, std::move(entry));
  nextId_ += 1;
  return raw;
}

std::unique_ptr<WatchEntry> WatchRegistry::Take(int id) {
  std::lock_guard<std::mutex> lock(mu);
  auto found = watches_.find(id);
  if (found == watches_.end()) {
    return nullptr;
  }
  auto entry = std::move(found->second);
  watches_.erase(found);
  // Waiters parked on this watch wake with an empty result (void): the
  // watch went away, so a further wait on it cannot be satisfied. Staged
  // here under the same mutex the timeout path uses.
  auto queueIt = gWaitersByWatch.find(id);
  if (queueIt != gWaitersByWatch.end()) {
    for (FsWaitCtx *ctx : queueIt->second) {
      // The queue borrows the park reference: stage the marker, wake; the
      // resumed FsWaitChange releases the park reference.
      ctx->watchGone = true;
      PostWake(ctx);
    }
    gWaitersByWatch.erase(queueIt);
  }
  return entry;
}

WatchEntry *WatchRegistry::Get(int id) {
  std::lock_guard<std::mutex> lock(mu);
  return GetLocked(id);
}

WatchEntry *WatchRegistry::GetLocked(int id) {
  auto found = watches_.find(id);
  return found == watches_.end() ? nullptr : found->second.get();
}

bool WaiterRegister(int watchId, FsWaitCtx *ctx) {
  WatchRegistry &reg = WatchRegistry::Instance();
  std::lock_guard<std::mutex> lock(reg.mu);
  if (reg.GetLocked(watchId) == nullptr) {
    return false;
  }
  gWaitersByWatch[watchId].push_back(ctx);
  return true;
}

bool WaiterRemove(int watchId, FsWaitCtx *ctx) {
  WatchRegistry &reg = WatchRegistry::Instance();
  std::lock_guard<std::mutex> lock(reg.mu);
  auto queueIt = gWaitersByWatch.find(watchId);
  if (queueIt == gWaitersByWatch.end()) {
    return false;
  }
  auto &queue = queueIt->second;
  for (auto it = queue.begin(); it != queue.end(); ++it) {
    if (*it == ctx) {
      queue.erase(it);
      if (queue.empty()) {
        gWaitersByWatch.erase(queueIt);
      }
      return true;
    }
  }
  return false;
}

void WaitCtxRelease(FsWaitCtx *ctx) {
  if (ctx->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
    delete ctx;
  }
}

namespace internal {

void ActiveWatchesAdd() { gActiveWatches.fetch_add(1, std::memory_order_relaxed); }

void ActiveWatchesRemove() { gActiveWatches.fetch_sub(1, std::memory_order_relaxed); }

void BackendArrived(int watchId, const std::string &changePath) {
  WatchRegistry &reg = WatchRegistry::Instance();
  FsWaitCtx *wakeCtx = nullptr;
  {
    std::lock_guard<std::mutex> lock(reg.mu);
    WatchEntry *entry = reg.GetLocked(watchId);
    if (entry == nullptr) {
      return;
    }
    auto queueIt = gWaitersByWatch.find(watchId);
    bool handed = false;
    if (queueIt != gWaitersByWatch.end()) {
      auto &queue = queueIt->second;
      while (!queue.empty()) {
        FsWaitCtx *ctx = queue.front();
        queue.pop_front();
        // The queue borrows the park reference (no own hold): timeout and
        // abandon remove themselves from the queue, so an entry here is a
        // live park. Hand the borrow to the wake path.
        ctx->path = changePath;
        wakeCtx = ctx;
        handed = true;
        break;
      }
      if (queue.empty()) {
        gWaitersByWatch.erase(queueIt);
      }
      if (handed) {
        // The queue's borrow transferred to the wake path: the post carries
        // the release.
      }
    }
    if (!handed) {
      // No parked waiter: accumulate for the next fs.waitChange.
      entry->pendingPaths.push_back(changePath);
    }
  }
  if (wakeCtx != nullptr) {
    PostWake(wakeCtx);
  }
}

}  // namespace internal

bool HasActiveWatches() { return gActiveWatches.load(std::memory_order_relaxed) > 0; }

}  // namespace fswatch
