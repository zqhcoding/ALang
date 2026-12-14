// Windows backend for the fs file-change notification: ReadDirectoryChangesW
// driven by one detached watcher thread. WSAPoll cannot wait on non-socket
// handles, so the thread blocks in the OS wait (per-directory pending RDCW
// requests) and forwards change paths through BackendArrived onto the VM
// thread.
//
// ReadDirectoryChangesW with FILE_NOTIFY_CHANGE_DIR_NAME reports
// directory-tree changes natively when the watch root is the tree root, so
// one handle per fs.watch covers the whole subtree; a directory created
// inside the tree is reported by the same notification stream.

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

std::mutex gThreadMutex;
std::thread gWatcherThread;

std::mutex gBackendMutex;
WatchEntry *gActiveEntry = nullptr;
std::atomic<bool> gStopRequested{false};

// One watched root: the directory handle with a pending overlapped RDCW
// request plus the event object the completion signals.
struct WatchedRoot {
  HANDLE dirHandle{nullptr};
  HANDLE eventHandle{nullptr};
  OVERLAPPED overlapped{};
  std::vector<unsigned char> buffer;
  std::string rootPath;
};

std::vector<WatchedRoot *> gRoots;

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
void HandleBuffer(WatchEntry *entry, WatchedRoot *root, DWORD bytes) {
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
      internal::BackendArrived(entry->id, ChangePathOf(root->rootPath, info));
    }
    if (info->NextEntryOffset == 0) {
      break;
    }
    cursor += info->NextEntryOffset;
  }
}

void BackendThreadMain() {
  for (;;) {
    if (gStopRequested.load(std::memory_order_relaxed)) {
      break;
    }
    WatchEntry *entry = nullptr;
    std::vector<WatchedRoot *> roots;
    {
      std::lock_guard<std::mutex> lock(gBackendMutex);
      entry = gActiveEntry;
      roots = gRoots;
    }
    if (entry == nullptr || roots.empty()) {
      break;
    }
    std::vector<HANDLE> handles;
    for (auto *root : roots) {
      handles.push_back(root->eventHandle);
    }
    DWORD timeout = 200;  // bounded stop latency
    DWORD wait = WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE, timeout);
    if (gStopRequested.load(std::memory_order_relaxed)) {
      break;
    }
    if (wait >= WAIT_OBJECT_0 && wait < WAIT_OBJECT_0 + handles.size()) {
      WatchedRoot *root = roots[wait - WAIT_OBJECT_0];
      DWORD bytes = 0;
      if (GetOverlappedResult(root->dirHandle, &root->overlapped, &bytes, FALSE)) {
        HandleBuffer(entry, root, bytes);
      }
      ArmRoot(root);
    }
  }
}

void TeardownLocked() {
  gStopRequested.store(true, std::memory_order_relaxed);
  for (auto *root : gRoots) {
    if (root->dirHandle != nullptr) {
      CancelIo(root->dirHandle);
      CloseHandle(root->dirHandle);
    }
    if (root->eventHandle != nullptr) {
      CloseHandle(root->eventHandle);
    }
    delete root;
  }
  gRoots.clear();
}

}  // namespace

int BackendStart(WatchEntry *entry, std::string &errText) {
  std::lock_guard<std::mutex> threadLock(gThreadMutex);
  std::lock_guard<std::mutex> backendLock(gBackendMutex);
  if (gActiveEntry != nullptr) {
    errText = "a file watch is already active; call fs.unwatch before watching another path";
    return 1;
  }

  auto *root = new WatchedRoot();
  root->rootPath = AbsolutePath(entry->rootPath);
  root->dirHandle =
    CreateFileA(root->rootPath.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
  if (root->dirHandle == INVALID_HANDLE_VALUE || root->dirHandle == nullptr) {
    errText = "cannot open '" + entry->rootPath + "' for watching";
    delete root;
    return 1;
  }
  root->eventHandle = CreateEventA(nullptr, TRUE, FALSE, nullptr);
  if (root->eventHandle == nullptr) {
    errText = "CreateEvent failed";
    CloseHandle(root->dirHandle);
    delete root;
    return 1;
  }
  root->buffer.resize(64 * 1024);
  memset(&root->overlapped, 0, sizeof(root->overlapped));
  root->overlapped.hEvent = root->eventHandle;
  if (!ArmRoot(root)) {
    errText = "ReadDirectoryChangesW failed for '" + entry->rootPath + "'";
    CloseHandle(root->dirHandle);
    CloseHandle(root->eventHandle);
    delete root;
    return 1;
  }
  gRoots.push_back(root);

  gActiveEntry = entry;
  entry->backendState = reinterpret_cast<void *>(1);
  gStopRequested.store(false, std::memory_order_relaxed);
  gWatcherThread = std::thread(BackendThreadMain);
  gWatcherThread.detach();
  internal::ActiveWatchesAdd();
  if (entry->api->AddActivitySource != nullptr) {
    entry->api->AddActivitySource();
  }
  return 0;
}

void BackendStop(WatchEntry *entry) {
  if (entry == nullptr || entry->backendState == nullptr) {
    return;
  }
  {
    std::lock_guard<std::mutex> threadLock(gThreadMutex);
    std::lock_guard<std::mutex> backendLock(gBackendMutex);
    if (gActiveEntry == entry) {
      TeardownLocked();
      gActiveEntry = nullptr;
    }
  }
  entry->backendState = nullptr;
  internal::ActiveWatchesRemove();
  if (entry->api->RemoveActivitySource != nullptr) {
    entry->api->RemoveActivitySource();
  }
}

}  // namespace fswatch

#endif  // _WIN32
