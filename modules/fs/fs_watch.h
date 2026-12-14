// In-process file-change notification for the fs module
// (reviews/issues/issue_458_module_hot_reload_20261210.md): fs.watch
// registers a directory or file for OS-driven change notification (Linux
// inotify, macOS kqueue EVFILT_VNODE, Windows ReadDirectoryChangesW - never
// polling); fs.waitChange parks the calling coroutine and is resumed on the
// VM thread with the change path. The callback cannot be invoked from the
// event-loop drain directly (there is no coroutine frame there - calling
// into ALang from it crashes), so the deliverable form is the coroutine one
// the acceptance names: a parked waiter is resumed with the path.
//
// Every backend runs one detached watcher thread that blocks in the OS wait
// and forwards change paths onto the VM thread through
// PostEventLoopCallback (notify-then-drain, deduplicated per batch). Paths
// that arrive with no waiter parked accumulate on the watch and are handed
// to the next fs.waitChange immediately.
//
// The registry below is shared between the VM thread and the backend thread
// under one mutex.

#ifndef FS_WATCH_H_
#define FS_WATCH_H_

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "lang_module.h"

namespace fswatch {

// One registered watch. `id` is the handle fs.watch returned.
struct WatchEntry {
  int id{0};
  std::string rootPath;
  LangModuleApi *api{nullptr};
  // Backend bookkeeping (platform-defined).
  void *backendState{nullptr};
  // Paths that arrived with no waiter parked (consumed by the next
  // fs.waitChange). Guarded by mu.
  std::vector<std::string> pendingPaths;
};

// One parked fs.waitChange. Allocated per wait; the initial reference is the
// parked call's own ownership, transferred to the resume path or dropped by
// cleanup/abandon. A rejected wake is re-posted; each in-flight post holds
// its own reference (the signal waiter discipline).
struct FsWaitCtx {
  int watchId{0};
  LangModuleApi *api{nullptr};
  void *timerHandle{nullptr};  // null when no timeout was requested
  bool timedOut{false};        // set by the timeout timer before waking
  bool watchGone{false};       // set by unwatch before waking: wake with void
  std::atomic<int> refs{1};
  std::atomic<bool> dead{false};
  std::string path;  // staged change path (posted before unblock)
};

// Registry shared by the VM thread and the backend thread.
class WatchRegistry {
 public:
  static WatchRegistry &Instance();

  // Allocates the next id, stores a fresh entry and returns it (the
  // registry owns the entry; the caller passes its pointer to BackendStart
  // and reads id/rootPath from it). The backend state lands on THIS entry,
  // so fs.unwatch's Take returns the same object BackendStop cleared.
  WatchEntry *Add(const std::string &rootPath, LangModuleApi *api);
  // Removes and returns the entry; nullptr when unknown.
  std::unique_ptr<WatchEntry> Take(int id);
  // Looks up the entry (caller does not hold mu).
  WatchEntry *Get(int id);
  // Same lookup for callers already holding mu (the backend arrival and the
  // waiter staging paths run under this mutex).
  WatchEntry *GetLocked(int id);
  // Registry-wide mutex: the backend and the VM-side waiter staging share
  // the entry's pendingPaths under it.
  std::mutex mu;

 private:
  std::unordered_map<int, std::unique_ptr<WatchEntry>> watches_;
  int nextId_{1};
};

// ---- Backend interface (fs_watch_posix.cc / fs_watch_win.cc)

// Starts the recursive watch for the entry. Returns 0 on success; on failure
// returns non-zero and fills `errText` with a user-facing message.
int BackendStart(WatchEntry *entry, std::string &errText);

// Stops the backend state for the entry. Safe for an entry without backend
// state.
void BackendStop(WatchEntry *entry);

// True while at least one watch is registered. The idle-process pump checks
// this so a program only waiting for file changes is not declared wedged.
bool HasActiveWatches();

// ---- Shared plumbing (fs_watch.cc) ----

// One parked fs.waitChange in the per-watch FIFO. Registered by the park
// flow in fs_adapter.cc under the registry mutex; the backend arrival and
// the timeout/cleanup paths consume it under the same mutex.
struct ParkedWaiter {
  FsWaitCtx *ctx;
};

// Registers a parked waiter for `watchId` (the caller holds the first
// reference; the queue borrows it). Returns false when the watch is gone.
bool WaiterRegister(int watchId, FsWaitCtx *ctx);
// Removes a parked waiter (timeout cleanup, abandon). Returns false when it
// was already consumed by an arrival.
bool WaiterRemove(int watchId, FsWaitCtx *ctx);

// Drops one reference to a parked-wait context (the park hold; see the
// FsWaitChange flow in the adapter).
void WaitCtxRelease(FsWaitCtx *ctx);

namespace internal {

// Backend arrival: hands one change path to the watch (queued when no waiter
// is parked, staged onto the parked waiter otherwise) and posts the VM-thread
// wake. Runs on the backend thread.
void BackendArrived(int watchId, const std::string &changePath);

// Active-watch bookkeeping (the idle pump exemption).
void ActiveWatchesAdd();
void ActiveWatchesRemove();

}  // namespace internal

}  // namespace fswatch

#endif  // FS_WATCH_H_
