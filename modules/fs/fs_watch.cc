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

// The module API's shutdown probe, captured at module init so the backend
// threads can check teardown without dereferencing a VM-owned api struct.
bool (*gShutdownProbe)(LangModuleApi *) = nullptr;
LangModuleApi *gShutdownProbeApi = nullptr;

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

// Removes the context from every per-watch queue it sits in. Caller holds
// the registry mutex. Returns true when at least one queue held it.
bool WaiterRemoveAllLocked(FsWaitCtx *ctx) {
  bool removed = false;
  for (auto it = gWaitersByWatch.begin(); it != gWaitersByWatch.end();) {
    auto &queue = it->second;
    for (auto qit = queue.begin(); qit != queue.end(); ++qit) {
      if (*qit == ctx) {
        queue.erase(qit);
        removed = true;
        break;
      }
    }
    if (queue.empty()) {
      it = gWaitersByWatch.erase(it);
    } else {
      ++it;
    }
  }
  return removed;
}

}  // namespace

WatchRegistry &WatchRegistry::Instance() {
  static WatchRegistry registry;
  return registry;
}

WatchEntry *WatchRegistry::Add(const std::vector<std::string> &rootPaths, LangModuleApi *api) {
  std::lock_guard<std::mutex> lock(mu);
  const int id = nextId_;
  auto entry = std::make_unique<WatchEntry>();
  entry->id = id;
  entry->rootPaths = rootPaths;
  entry->api = api;
  WatchEntry *raw = entry.get();
  watches_.emplace(id, std::move(entry));
  nextId_ += 1;
  return raw;
}

std::vector<WatchEntry *> WatchRegistry::All() {
  std::lock_guard<std::mutex> lock(mu);
  std::vector<WatchEntry *> out;
  out.reserve(watches_.size());
  for (auto &kv : watches_) {
    out.push_back(kv.second.get());
  }
  return out;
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
  // here under the same mutex the timeout path uses. A waiter parked on
  // several watches ends its wait on the first stop; its other queue
  // entries are dropped here so no later arrival stages onto a dead park.
  auto queueIt = gWaitersByWatch.find(id);
  if (queueIt != gWaitersByWatch.end()) {
    std::vector<FsWaitCtx *> toWake(queueIt->second.begin(), queueIt->second.end());
    gWaitersByWatch.erase(queueIt);
    for (FsWaitCtx *ctx : toWake) {
      // The queue borrows the park reference: stage the marker, drop the
      // other queue entries, wake; the resumed FsWaitChange releases the
      // park reference.
      ctx->watchGone = true;
      WaiterRemoveAllLocked(ctx);
      if (ctx->published) {
        PostWake(ctx);
      }
    }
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

WaitStart WaiterStart(FsWaitCtx *ctx) {
  WatchRegistry &reg = WatchRegistry::Instance();
  std::lock_guard<std::mutex> lock(reg.mu);
  for (int id : ctx->watchIds) {
    if (reg.GetLocked(id) == nullptr) {
      return WaitStart::UnknownWatch;
    }
  }
  for (int id : ctx->watchIds) {
    auto &paths = reg.GetLocked(id)->pendingPaths;
    if (!paths.empty()) {
      ctx->path = std::move(paths.front());
      paths.erase(paths.begin());
      return WaitStart::Ready;
    }
  }
  for (int id : ctx->watchIds) {
    gWaitersByWatch[id].push_back(ctx);
  }
  return WaitStart::Registered;
}

void WaiterPublish(FsWaitCtx *ctx) {
  std::lock_guard<std::mutex> lock(WatchRegistry::Instance().mu);
  ctx->published = true;
  if (ctx->timedOut || ctx->watchGone || !ctx->path.empty()) {
    PostWake(ctx);
  }
}

void WaiterTimeout(FsWaitCtx *ctx) {
  std::lock_guard<std::mutex> lock(WatchRegistry::Instance().mu);
  if (WaiterRemoveAllLocked(ctx) && !ctx->dead.load(std::memory_order_acquire)) {
    ctx->timedOut = true;
    if (ctx->published) {
      PostWake(ctx);
    }
  }
}

bool WaiterRemove(FsWaitCtx *ctx) {
  WatchRegistry &reg = WatchRegistry::Instance();
  std::lock_guard<std::mutex> lock(reg.mu);
  return WaiterRemoveAllLocked(ctx);
}

void WaitCtxRelease(FsWaitCtx *ctx) {
  if (ctx->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
    delete ctx;
  }
}

void SetShutdownProbe(bool (*fn)(LangModuleApi *), LangModuleApi *api) {
  gShutdownProbe = fn;
  gShutdownProbeApi = api;
}

bool VmShuttingDown() { return gShutdownProbe != nullptr && gShutdownProbe(gShutdownProbeApi); }

void StopAllWatches() {
  WatchRegistry &reg = WatchRegistry::Instance();
  // Take every entry, wake its waiters and stop its backend. The registry
  // mutex guards the waiter staging; BackendStop signals the watcher
  // threads, which close their OS resources and free their states on exit.
  for (;;) {
    std::vector<WatchEntry *> entries = reg.All();
    if (entries.empty()) {
      break;
    }
    for (WatchEntry *entry : entries) {
      auto taken = reg.Take(entry->id);
      if (taken != nullptr) {
        BackendStop(taken.get());
      }
    }
  }
}

namespace internal {

void ActiveWatchesAdd() { gActiveWatches.fetch_add(1, std::memory_order_relaxed); }

void ActiveWatchesRemove() { gActiveWatches.fetch_sub(1, std::memory_order_relaxed); }

void BackendArrived(int watchId, const std::string &changePath) {
  if (VmShuttingDown()) {
    return;
  }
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
        if (ctx->dead.load(std::memory_order_acquire)) {
          continue;
        }
        ctx->path = changePath;
        wakeCtx = ctx;
        handed = true;
        break;
      }
      if (queue.empty()) {
        gWaitersByWatch.erase(queueIt);
      }
      if (handed) {
        WaiterRemoveAllLocked(wakeCtx);
        if (wakeCtx->published) {
          PostWake(wakeCtx);
        }
      }
    }
    if (!handed) {
      // No parked waiter: accumulate for the next fs.waitChange. A burst of
      // notifications for the same path (one save can produce several OS
      // events) coalesces: the queue keeps one entry per distinct path.
      if (entry->pendingPaths.empty() || entry->pendingPaths.back() != changePath) {
        entry->pendingPaths.push_back(changePath);
      }
    }
  }
}

}  // namespace internal

bool HasActiveWatches() { return gActiveWatches.load(std::memory_order_relaxed) > 0; }

}  // namespace fswatch
