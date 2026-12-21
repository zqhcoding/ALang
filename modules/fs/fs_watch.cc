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

// Quiet gap separating one write's notification batch from the next. One
// fs.writeFile emits CREATE, MODIFY and CLOSE_WRITE on Linux (ADDED plus
// MODIFIED on Windows, EVFILT_VNODE notes on macOS) within microseconds; a
// second fs.writeFile call arrives after a real gap. A same-path arrival
// inside the gap of the path's last arrival belongs to the current write's
// fan-out and is absorbed (the batch's first notification already delivered);
// an arrival after the gap is a new write batch and reports normally. The
// criterion is arrival-to-arrival, so every genuine later write is reported
// no matter how close it lands to the previous one - the old report-anchored
// window dropped a second real write inside the window permanently.
constexpr int kBatchGapMs = 20;

// Caller holds the registry mutex. Returns true when this arrival belongs to
// the same write batch as the path's previous arrival (the caller absorbs the
// duplicate); otherwise records the arrival and returns false.
bool SameBatchArrivalLocked(WatchEntry *entry, const std::string &changePath) {
  auto now = std::chrono::steady_clock::now();
  auto found = entry->recentReports.find(changePath);
  if (found != entry->recentReports.end()) {
    auto ageMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - found->second).count();
    if (ageMs < kBatchGapMs) {
      // Extend the batch's trailing edge: the fan-out may span several
      // notifications and each one is part of the same write.
      found->second = now;
      return true;
    }
  }
  // Opportunistic prune: the map only needs anchors newer than the gap;
  // cap growth for long-lived watches over churning trees.
  if (entry->recentReports.size() > 256) {
    for (auto it = entry->recentReports.begin(); it != entry->recentReports.end();) {
      if (std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second).count() >= kBatchGapMs) {
        it = entry->recentReports.erase(it);
      } else {
        ++it;
      }
    }
  }
  entry->recentReports[changePath] = now;
  return false;
}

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
void WakePosted(LangModuleApi *api, void *rawCtx) {
  auto *ctx = static_cast<FsWaitCtx *>(rawCtx);
  LangWakeOpts wakeOpts{};
  wakeOpts.structSize = sizeof(LangWakeOpts);
  wakeOpts.frame = nullptr;
  wakeOpts.ioContext = ctx;
  int delivered = LANG_WAKE_REJECTED;
  api->Coro(api)->Wake(api, &wakeOpts, &delivered);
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
  ctx->api->Loop(ctx->api)->Post(ctx->api, WakePosted, ctx);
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

WatchEntry *WatchRegistry::Add(const std::vector<std::string> &rootPaths) {
  std::lock_guard<std::mutex> lock(mu);
  const int id = nextId_;
  auto entry = std::make_unique<WatchEntry>();
  entry->id = id;
  entry->rootPaths = rootPaths;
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
    // Same-path burst coalescing: one OS-visible write fans out into several
    // same-path notifications; arrivals inside the batch gap of the path's
    // last arrival are absorbed so they cannot shadow a different path's
    // event on the next fs.waitChange (see kBatchGapMs). A later real write
    // to the same path starts a new batch and reports normally.
    if (SameBatchArrivalLocked(entry, changePath)) {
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
      // No parked waiter: accumulate for the next fs.waitChange. Same-path
      // burst fan-out was already dropped above; the back() guard keeps the
      // queue at one entry per distinct path for anything else.
      if (entry->pendingPaths.empty() || entry->pendingPaths.back() != changePath) {
        entry->pendingPaths.push_back(changePath);
      }
    }
  }
}

}  // namespace internal

bool HasActiveWatches() { return gActiveWatches.load(std::memory_order_relaxed) > 0; }

}  // namespace fswatch
