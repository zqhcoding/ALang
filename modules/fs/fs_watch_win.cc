// Windows backend for the fs file-change notification: ReadDirectoryChangesW
// driven by one watcher thread per watch. WSAPoll cannot wait on non-socket
// handles, so the thread blocks in the OS wait (per-root pending RDCW
// requests plus a stop event, bounded by a 200 ms timeout for stop latency)
// and forwards change paths through BackendArrived onto the VM thread.
//
// ReadDirectoryChangesW with FILE_NOTIFY_CHANGE_DIR_NAME reports
// directory-tree changes natively when the watch root is the tree root, so
// one handle per root covers the whole subtree; a directory created inside
// the tree is reported by the same notification stream. A watch may cover
// multiple roots (one fs.watch call with several paths); the wait bundles
// all roots' completion events plus the stop event, so one watch holds at
// most 63 roots (the WaitForMultipleObjects limit).
//
// Lifecycle: BackendStart registers the backend state and starts the
// watch's thread; BackendStop signals the stop and clears the entry's
// backend state, and the thread cancels the pending requests, closes its
// handles and frees the state on exit - the thread never touches VM-owned
// state after the stop flag is observed.

#ifdef _WIN32

#include "fs_watch.h"

#include <atomic>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <windows.h>

namespace fswatch {

namespace {

// One watched root: the directory handle with a pending overlapped RDCW
// request plus the event object the completion signals.
struct WatchedRoot {
  HANDLE dirHandle{nullptr};
  HANDLE eventHandle{nullptr};
  OVERLAPPED overlapped{};
  std::vector<unsigned char> buffer;
  std::string rootPath;
};

// Per-watch backend state, owned by the watch's thread. The thread only
// reads the id and the stop flag - every other contact goes through
// BackendArrived's registry lookup.
struct WinWatchState {
  int watchId{0};
  std::atomic<bool> stop{false};
  HANDLE stopEvent{nullptr};  // owned by the thread, never signaled from outside
  std::vector<WatchedRoot *> roots;
};

std::string AbsolutePath(const std::string &path) {
  char full[MAX_PATH];
  DWORD n = GetFullPathNameA(path.c_str(), MAX_PATH, full, nullptr);
  return n > 0 && n < MAX_PATH ? std::string(full, n) : path;
}

// Builds the change path for a notification entry: the watch root plus the
// reported relative name, with backslashes normalized to forward slashes so
// the path compares equal to ALang fs paths.
std::string ChangePathOf(const std::string &root, const FILE_NOTIFY_INFORMATION *info) {
  std::string rel;
  int chars = info->FileNameLength / sizeof(WCHAR);
  int need = WideCharToMultiByte(CP_UTF8, 0, info->FileName, chars, nullptr, 0, nullptr, nullptr);
  if (need > 0) {
    std::string utf8(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, info->FileName, chars, utf8.data(), need, nullptr, nullptr);
    rel = utf8;
  }
  for (auto &ch : rel) {
    if (ch == '\\') {
      ch = '/';
    }
  }
  std::string full = root;
  if (!full.empty() && full.back() == '/') {
    full.pop_back();
  }
  if (!rel.empty()) {
    full += "/" + rel;
  }
  return full;
}

// Arms one overlapped RDCW request on the root's directory handle.
bool ArmRoot(WatchedRoot *root) {
  ResetEvent(root->eventHandle);
  DWORD bytes = 0;
  const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE |
                       FILE_NOTIFY_CHANGE_SIZE;
  return ReadDirectoryChangesW(root->dirHandle, root->buffer.data(), static_cast<DWORD>(root->buffer.size()),
                               TRUE,  // recursive
                               filter, &bytes, &root->overlapped, nullptr) != FALSE;
}

// Drains one completed notification buffer.
void HandleBuffer(WinWatchState *state, WatchedRoot *root, DWORD bytes) {
  if (bytes == 0) {
    return;
  }
  const unsigned char *cursor = root->buffer.data();
  const unsigned char *end = cursor + bytes;
  while (cursor + sizeof(FILE_NOTIFY_INFORMATION) <= end) {
    const auto *info = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(cursor);
    if (info->Action == FILE_ACTION_ADDED || info->Action == FILE_ACTION_REMOVED ||
        info->Action == FILE_ACTION_MODIFIED || info->Action == FILE_ACTION_RENAMED_OLD_NAME ||
        info->Action == FILE_ACTION_RENAMED_NEW_NAME) {
      internal::BackendArrived(state->watchId, ChangePathOf(root->rootPath, info));
    }
    if (info->NextEntryOffset == 0) {
      break;
    }
    cursor += info->NextEntryOffset;
  }
}

void StateThreadMain(WinWatchState *state) {
  while (!state->stop.load(std::memory_order_relaxed)) {
    std::vector<HANDLE> handles;
    handles.reserve(state->roots.size() + 1);
    for (auto *root : state->roots) {
      handles.push_back(root->eventHandle);
    }
    handles.push_back(state->stopEvent);
    DWORD wait = WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE, 200);
    if (state->stop.load(std::memory_order_relaxed)) {
      break;
    }
    if (wait >= WAIT_OBJECT_0 && wait < WAIT_OBJECT_0 + static_cast<DWORD>(state->roots.size())) {
      WatchedRoot *root = state->roots[wait - WAIT_OBJECT_0];
      DWORD bytes = 0;
      if (GetOverlappedResult(root->dirHandle, &root->overlapped, &bytes, FALSE)) {
        HandleBuffer(state, root, bytes);
      }
      ArmRoot(root);
    }
  }
  // The thread owns the state: cancel the pending requests, close the
  // handles and free it.
  for (auto *root : state->roots) {
    if (root->dirHandle != nullptr) {
      CancelIo(root->dirHandle);
      CloseHandle(root->dirHandle);
    }
    if (root->eventHandle != nullptr) {
      CloseHandle(root->eventHandle);
    }
    delete root;
  }
  state->roots.clear();
  if (state->stopEvent != nullptr) {
    CloseHandle(state->stopEvent);
    state->stopEvent = nullptr;
  }
  delete state;
}

}  // namespace

int BackendStart(WatchEntry *entry, LangModuleApi *api, std::string &errText) {
  if (entry->rootPaths.size() > 62) {
    errText = "watch supports up to 62 paths per watch";
    return 1;
  }
  auto *state = new WinWatchState();
  state->watchId = entry->id;
  state->stopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
  if (state->stopEvent == nullptr) {
    errText = "CreateEvent failed";
    delete state;
    return 1;
  }
  bool ok = true;
  for (const auto &rootPath : entry->rootPaths) {
    auto *root = new WatchedRoot();
    root->rootPath = AbsolutePath(rootPath);
    root->dirHandle =
      CreateFileA(root->rootPath.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                  nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (root->dirHandle == INVALID_HANDLE_VALUE || root->dirHandle == nullptr) {
      errText = "cannot open '" + rootPath + "' for watching";
      delete root;
      ok = false;
      break;
    }
    root->eventHandle = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (root->eventHandle == nullptr) {
      errText = "CreateEvent failed";
      CloseHandle(root->dirHandle);
      delete root;
      ok = false;
      break;
    }
    root->buffer.resize(64 * 1024);
    memset(&root->overlapped, 0, sizeof(root->overlapped));
    root->overlapped.hEvent = root->eventHandle;
    if (!ArmRoot(root)) {
      errText = "ReadDirectoryChangesW failed for '" + rootPath + "'";
      CloseHandle(root->dirHandle);
      CloseHandle(root->eventHandle);
      delete root;
      ok = false;
      break;
    }
    state->roots.push_back(root);
  }
  if (!ok) {
    for (auto *root : state->roots) {
      if (root->dirHandle != nullptr) {
        CancelIo(root->dirHandle);
        CloseHandle(root->dirHandle);
      }
      if (root->eventHandle != nullptr) {
        CloseHandle(root->eventHandle);
      }
      delete root;
    }
    state->roots.clear();
    CloseHandle(state->stopEvent);
    delete state;
    return 1;
  }

  entry->backendState = state;
  std::thread(StateThreadMain, state).detach();
  internal::ActiveWatchesAdd();
  // The watcher thread is a non-fd activity source: it keeps the idle pump
  // from declaring a program that only waits for file changes wedged. The
  // handle is opened through the loop table captured here (a static shared
  // table) and closed by BackendStop; the per-call api pointer is not kept.
  const LangLoopApi *loopApi = api->Loop(api);
  if (loopApi != nullptr) {
    LangLoopActivityOpts ao;
    ao.structSize = sizeof(LangLoopActivityOpts);
    entry->loopApi = loopApi;
    entry->activityHandle = loopApi->Open(api, LANG_LOOP_ACTIVITY, &ao);
  }
  return 0;
}

void BackendStop(WatchEntry *entry) {
  if (entry == nullptr || entry->backendState == nullptr) {
    return;
  }
  auto *state = static_cast<WinWatchState *>(entry->backendState);
  // The thread observes the flag within the wait timeout, closes its
  // handles and frees the state; it never touches VM state afterwards
  // (BackendArrived checks the shutdown probe before staging a path). The
  // stop event is never signaled from outside: the thread may already have
  // closed it, and a signal racing a close could land on a reused handle.
  state->stop.store(true, std::memory_order_relaxed);
  entry->backendState = nullptr;
  internal::ActiveWatchesRemove();
  if (entry->activityHandle != nullptr && entry->loopApi != nullptr) {
    entry->loopApi->Close(nullptr, entry->activityHandle);
    entry->activityHandle = nullptr;
  }
}

}  // namespace fswatch

#endif  // _WIN32
