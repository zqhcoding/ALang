// In-process file-change notification for the fs module
// (reviews/issues/issue_458_module_hot_reload_20261210.md): fs.watch
// registers one or more directory or file roots for OS-driven change
// notification (Linux inotify, macOS kqueue EVFILT_VNODE, Windows
// ReadDirectoryChangesW - never polling); fs.waitChange parks the calling
// coroutine and is resumed on the VM thread with the change path. The
// callback cannot be invoked from the event-loop drain directly (there is
// no coroutine frame there - calling into ALang from it crashes), so the
// deliverable form is the coroutine one the acceptance names: a parked
// waiter is resumed with the path.
//
// Every watch runs its own detached watcher thread that blocks in the OS
// wait and forwards change paths onto the VM thread through
// PostEventLoopCallback (notify-then-drain). One OS-visible write fans out
// into several same-path notifications on Linux and Windows; only the first
// notification of such a write batch is reported - same-path repeats inside
// the batch gap are absorbed, so a path never shadows a different path's
// event on the next fs.waitChange, while any later real write to the same
// path starts a new batch and reports normally. Paths that arrive with no
// waiter parked accumulate on the watch and are handed to the next
// fs.waitChange immediately. Any number of watches may be active at the same
// time; each carries its own id.
//
// The thread owns its backend state and never dereferences the registry's
// WatchEntry: it copies the watch id and the api pointer value it needs at
// start, and the registry lookup (under the registry mutex) is the
// only contact with the entry afterwards. A stopped thread closes its OS
// resources and frees the state on exit.
//
// The registry below is shared between the VM thread and the backend
// threads under one mutex.

#ifndef FS_WATCH_H_
#define FS_WATCH_H_

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "lang_module.h"

struct LangLoopApi;

namespace fswatch {

// One registered watch. `id` is the handle fs.watch returned; the roots are
// the deduplicated paths passed to one fs.watch call.
struct WatchEntry {
  int id{0};
  std::vector<std::string> rootPaths;
  // The loop table captured at BackendStart (the VM's shared static table,
  // valid for the whole process) and the activity-source handle it opened
  // for the watcher thread; the per-call api pointer is deliberately not
  // stored. BackendStop closes the handle through the captured table.
  const LangLoopApi *loopApi{nullptr};
  void *activityHandle{nullptr};
  // Backend bookkeeping (platform-defined). Points at the watcher thread's
  // state; BackendStop signals the stop and clears the field, the thread
  // frees the state itself on exit.
  void *backendState{nullptr};
  // Paths that arrived with no waiter parked (consumed by the next
  // fs.waitChange). Guarded by mu.
  std::vector<std::string> pendingPaths;
  // Same-path burst coalescing: one OS-visible write fans out into several
  // notifications (Linux reports CREATE, MODIFY and CLOSE_WRITE for a single
  // fs.writeFile; Windows reports ADDED plus MODIFIED). Arrivals inside the
  // batch gap of a path's previous arrival belong to the same write's
  // fan-out and are absorbed after the first one delivered; an arrival after
  // the gap is a new write batch and reports normally, so every genuine later
  // write is reported no matter how close it lands. Maps each change path to
  // the time of its most recent arrival (the batch's trailing edge). Guarded
  // by mu.
  std::unordered_map<std::string, std::chrono::steady_clock::time_point> recentReports;
};

// One parked fs.waitChange. Allocated per wait; the initial reference is the
// parked call's own ownership, transferred to the resume path or dropped by
// cleanup/abandon. A rejected wake is re-posted; each in-flight post holds
// its own reference (the signal waiter discipline). A waiter may park on
// several watches at once (fs.waitChange accepts a list of ids); the first
// arrival or stop wins and the wait ends.
struct FsWaitCtx {
  std::vector<int> watchIds;
  LangModuleApi *api{nullptr};
  std::atomic<void *> timerHandle{nullptr};  // null when no timeout was requested; exchanged on release
  bool timedOut{false};                      // set by the timeout timer before waking
  bool watchGone{false};                     // set by unwatch before waking: wake with void
  bool published{false};                     // guarded by the registry mutex
  std::atomic<int> refs{1};
  std::atomic<bool> dead{false};
  std::string path;  // staged change path (posted before unblock)
};

// Registry shared by the VM thread and the backend threads.
class WatchRegistry {
 public:
  static WatchRegistry &Instance();

  // Allocates the next id, stores a fresh entry and returns it (the
  // registry owns the entry; the caller passes its pointer to BackendStart
  // and reads id/rootPaths from it). The backend state lands on THIS entry,
  // so fs.unwatch's Take returns the same object BackendStop cleared.
  WatchEntry *Add(const std::vector<std::string> &rootPaths);
  // Removes and returns the entry; nullptr when unknown.
  std::unique_ptr<WatchEntry> Take(int id);
  // Looks up the entry (caller does not hold mu).
  WatchEntry *Get(int id);
  // Same lookup for callers already holding mu (the backend arrival and the
  // waiter staging paths run under this mutex).
  WatchEntry *GetLocked(int id);
  // Every entry, unordered (the shutdown sweep).
  std::vector<WatchEntry *> All();
  // Registry-wide mutex: the backend and the VM-side waiter staging share
  // the entry's pendingPaths under it.
  std::mutex mu;

 private:
  std::unordered_map<int, std::unique_ptr<WatchEntry>> watches_;
  int nextId_{1};
};

// ---- Backend interface (fs_watch_posix.cc / fs_watch_win.cc)

// Starts the watch for the entry (one watcher thread per watch). Returns 0
// on success; on failure returns non-zero and fills `errText` with a
// user-facing message.
int BackendStart(WatchEntry *entry, LangModuleApi *api, std::string &errText);

// Signals the watch's thread to stop and clears the entry's backend state.
// The thread closes its OS resources and frees its state on exit. Safe for
// an entry without backend state.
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

enum class WaitStart { UnknownWatch, Ready, Registered };

// Consumes a queued path or registers the waiter under the same lock.
// Each waiter queue borrows the reference held by the caller.
WaitStart WaiterStart(FsWaitCtx *ctx);
void WaiterPublish(FsWaitCtx *ctx);
void WaiterTimeout(FsWaitCtx *ctx);
// Removes a parked waiter from every queue it is registered under (timeout
// cleanup, abandon, and the wake path's post-handoff bookkeeping). Returns
// false when it was already consumed by an arrival.
bool WaiterRemove(FsWaitCtx *ctx);

// Drops one reference to a parked-wait context (the park hold; see the
// FsWaitChange flow in the adapter).
void WaitCtxRelease(FsWaitCtx *ctx);

// Installs the shutdown probe (the module API's IsVmShuttingDown function
// pointer and its api argument, captured once at module init). The watcher
// threads and the arrival path check it before touching VM state during
// teardown.
void SetShutdownProbe(bool (*fn)(LangModuleApi *), LangModuleApi *api);
// True when the probe reports shutdown; false when no probe is installed.
bool VmShuttingDown();

// Stops every active watch and wakes its parked waiters with void (the fs
// module's shutdown sweep). Runs on the VM thread.
void StopAllWatches();

namespace internal {

// Backend arrival: hands one change path to the watch (queued when no
// waiter is parked, staged onto the parked waiter otherwise) and posts the
// VM-thread wake. Runs on the backend thread.
void BackendArrived(int watchId, const std::string &changePath);

// Active-watch bookkeeping (the idle pump exemption).
void ActiveWatchesAdd();
void ActiveWatchesRemove();

}  // namespace internal

}  // namespace fswatch

#endif  // FS_WATCH_H_
