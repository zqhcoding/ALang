// POSIX backend for the fs file-change notification: Linux uses inotify and
// macOS uses one kqueue with EVFILT_VNODE. Each process runs one detached
// watcher thread blocking in the OS wait; change paths are forwarded through
// BackendArrived onto the VM thread (notify-then-drain).
//
// Directory watches are recursive: the tree is expanded at registration and
// every subdirectory gets its own OS watch. A directory created inside a
// watched tree is reported by the parent's event and joined into the watch.
//
// Lifecycle: BackendStart registers the backend state and starts the thread
// (one watch per process; a second fs.watch while one is active fails with a
// guiding error); BackendStop tears it down. When the last watch goes away
// the thread exits; a later watch starts a new one.

#ifndef _WIN32

#include "fs_watch.h"

#include <atomic>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

#if defined(__APPLE__)
#include <sys/event.h>
#else
#include <sys/inotify.h>
#endif

namespace fswatch {

namespace {

std::mutex gThreadMutex;
std::thread gWatcherThread;

std::mutex gBackendMutex;
WatchEntry *gActiveEntry = nullptr;
std::atomic<bool> gStopRequested{false};

#if defined(__APPLE__)
int gKqFd = -1;
// watch fd -> directory path (kqueue identifies by fd).
std::map<int, std::string> gDirByFd;
#else
int gInotifyFd = -1;
// watch descriptor -> directory path (inotify identifies by wd).
std::map<int, std::string> gDirByWd;
#endif

// Expands `dir` recursively into the list of directories to register (and,
// on macOS, the list of regular files: a directory vnode only reports
// structural changes, so a content write to an existing file needs the
// file's own vnode watch). A directory that cannot be read is tolerated
// (watch what was asked).
bool ExpandTree(const std::string &dir, std::vector<std::string> &dirs, std::vector<std::string> &files) {
  dirs.push_back(dir);
  DIR *d = opendir(dir.c_str());
  if (d == nullptr) {
    return true;
  }
  struct dirent *de = nullptr;
  while ((de = readdir(d)) != nullptr) {
    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
      continue;
    }
    std::string child = dir + "/" + de->d_name;
    struct stat st{};
    if (lstat(child.c_str(), &st) != 0) {
      continue;
    }
    if (S_ISDIR(st.st_mode)) {
      ExpandTree(child, dirs, files);
    } else if (S_ISREG(st.st_mode)) {
#if defined(__APPLE__)
      files.push_back(child);
#endif
    }
  }
  closedir(d);
  return true;
}

#if defined(__APPLE__)

// Registers one directory on the kqueue: vnode events for writes, deletes
// and renames (a create/delete/rename inside the directory fires NOTE_WRITE
// on macOS for directory vnodes).
bool KqAddDir(int dirFd, const std::string &path, std::string &errText) {
  struct kevent ev;
  EV_SET(&ev, dirFd, EVFILT_VNODE, EV_ADD | EV_CLEAR, NOTE_WRITE | NOTE_DELETE | NOTE_RENAME | NOTE_REVOKE, 0, nullptr);
  if (kevent(gKqFd, &ev, 1, nullptr, 0, nullptr) < 0) {
    errText = "kqueue registration failed for '" + path + "': " + strerror(errno);
    return false;
  }
  gDirByFd.emplace(dirFd, path);
  return true;
}

void BackendThreadMain() {
  while (!gStopRequested.load(std::memory_order_relaxed)) {
    struct kevent ev;
    struct timespec timeout{0, 200 * 1000 * 1000};  // bounded stop latency
    int n = kevent(gKqFd, nullptr, 0, &ev, 1, &timeout);
    if (gStopRequested.load(std::memory_order_relaxed)) {
      break;
    }
    if (n <= 0) {
      continue;
    }
    WatchEntry *entry = nullptr;
    {
      std::lock_guard<std::mutex> lock(gBackendMutex);
      entry = gActiveEntry;
    }
    if (entry == nullptr) {
      break;
    }
    int fd = static_cast<int>(ev.ident);
    auto found = gDirByFd.find(fd);
    if (found == gDirByFd.end()) {
      // Event for a directory already deregistered (delete/rename chain):
      // nothing to report it against.
      continue;
    }
    const std::string dirPath = found->second;
    if ((ev.fflags & NOTE_DELETE) != 0 || (ev.fflags & NOTE_REVOKE) != 0) {
      // The watched directory itself went away: report it and stop watching
      // this fd (the entry stays registered; a re-watch needs a new call).
      internal::BackendArrived(entry->id, dirPath);
      gDirByFd.erase(fd);
      close(fd);
      continue;
    }
    // kqueue reports the directory changed but not which child: report the
    // directory path itself plus each direct child still present.
    internal::BackendArrived(entry->id, dirPath);
    DIR *d = opendir(dirPath.c_str());
    if (d != nullptr) {
      struct dirent *de = nullptr;
      while ((de = readdir(d)) != nullptr) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
          continue;
        }
        internal::BackendArrived(entry->id, dirPath + "/" + de->d_name);
      }
      closedir(d);
    }
  }
}

#else  // Linux inotify

// Registers one directory on the inotify fd.
bool InAddDir(const std::string &path, std::string &errText) {
  int wd = inotify_add_watch(
    gInotifyFd, path.c_str(),
    IN_CREATE | IN_DELETE | IN_MODIFY | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_DELETE_SELF | IN_MOVE_SELF);
  if (wd < 0) {
    errText = "inotify_add_watch failed for '" + path + "': " + strerror(errno);
    return false;
  }
  gDirByWd.emplace(wd, path);
  return true;
}

void BackendThreadMain() {
  std::vector<unsigned char> buf(64 * 1024);
  while (!gStopRequested.load(std::memory_order_relaxed)) {
    ssize_t n = read(gInotifyFd, buf.data(), buf.size());
    if (gStopRequested.load(std::memory_order_relaxed)) {
      break;
    }
    if (n <= 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    WatchEntry *entry = nullptr;
    {
      std::lock_guard<std::mutex> lock(gBackendMutex);
      entry = gActiveEntry;
    }
    if (entry == nullptr) {
      break;
    }
    ssize_t off = 0;
    while (off + static_cast<ssize_t>(sizeof(struct inotify_event)) <= n) {
      struct inotify_event *ie = reinterpret_cast<struct inotify_event *>(buf.data() + off);
      off += static_cast<ssize_t>(sizeof(struct inotify_event)) + ie->len;
      auto found = gDirByWd.find(ie->wd);
      if (found == gDirByWd.end()) {
        continue;
      }
      std::string dirPath = found->second;
      std::string name = ie->len > 0 ? std::string(ie->name) : std::string();
      std::string changePath = name.empty() ? dirPath : dirPath + "/" + name;
      if ((ie->mask & IN_DELETE_SELF) != 0 || (ie->mask & IN_MOVE_SELF) != 0) {
        // The watched directory itself went away: report it and stop
        // watching this directory (the entry stays registered).
        internal::BackendArrived(entry->id, changePath);
        inotify_rm_watch(gInotifyFd, ie->wd);
        gDirByWd.erase(ie->wd);
        continue;
      }
      internal::BackendArrived(entry->id, changePath);
      // A new directory inside the tree joins the watch (recursive
      // expansion of the created subtree).
      if ((ie->mask & IN_ISDIR) != 0 && ((ie->mask & IN_CREATE) != 0 || (ie->mask & IN_MOVED_TO) != 0)) {
        struct stat st{};
        if (stat(changePath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
          // Linux registers directories only (file vnodes are watched by
          // inotify through the parent directory), so the file list stays
          // empty here.
          std::vector<std::string> dirs;
          std::vector<std::string> files;
          ExpandTree(changePath, dirs, files);
          for (const auto &dir : dirs) {
            InAddDir(dir, dirPath);
          }
        }
      }
      if ((ie->mask & IN_IGNORED) != 0) {
        gDirByWd.erase(ie->wd);
      }
    }
  }
}

#endif

// Tears the backend down: closes OS resources, clears the active entry.
void TeardownLocked() {
  gStopRequested.store(true, std::memory_order_relaxed);
#if defined(__APPLE__)
  if (gKqFd >= 0) {
    for (auto &pair : gDirByFd) {
      close(pair.first);
    }
    gDirByFd.clear();
    close(gKqFd);
    gKqFd = -1;
  }
#else
  if (gInotifyFd >= 0) {
    gDirByWd.clear();
    close(gInotifyFd);
    gInotifyFd = -1;
  }
#endif
}

}  // namespace

int BackendStart(WatchEntry *entry, std::string &errText) {
  std::lock_guard<std::mutex> threadLock(gThreadMutex);
  std::lock_guard<std::mutex> backendLock(gBackendMutex);
  if (gActiveEntry != nullptr) {
    errText = "a file watch is already active; call fs.unwatch before watching another path";
    return 1;
  }

#if defined(__APPLE__)
  gKqFd = kqueue();
  if (gKqFd < 0) {
    errText = "kqueue() failed: " + std::string(strerror(errno));
    return errno != 0 ? errno : 1;
  }
#else
  gInotifyFd = inotify_init1(IN_CLOEXEC);
  if (gInotifyFd < 0) {
    errText = "inotify_init failed: " + std::string(strerror(errno));
    return errno != 0 ? errno : 1;
  }
#endif

  // Recursive expansion of the watched tree.
  std::vector<std::string> dirs;
  std::vector<std::string> files;
  ExpandTree(entry->rootPath, dirs, files);
  bool ok = true;
  for (const auto &dir : dirs) {
#if defined(__APPLE__)
    int fd = open(dir.c_str(), O_EVTONLY | O_CLOEXEC);
    if (fd < 0) {
      errText = "open failed for '" + dir + "': " + strerror(errno);
      ok = false;
      break;
    }
    if (!KqAddDir(fd, dir, errText)) {
      close(fd);
      ok = false;
      break;
    }
#else
    if (!InAddDir(dir, errText)) {
      ok = false;
      break;
    }
#endif
  }
#if defined(__APPLE__)
  if (ok) {
    for (const auto &file : files) {
      int fd = open(file.c_str(), O_EVTONLY | O_CLOEXEC);
      if (fd < 0) {
        continue;  // raced away: the directory event covers what remains
      }
      if (!KqAddDir(fd, file, errText)) {
        close(fd);
        ok = false;
        break;
      }
    }
  }
#endif
  if (!ok) {
    TeardownLocked();
    return 1;
  }

  gActiveEntry = entry;
  entry->backendState = reinterpret_cast<void *>(1);
  gStopRequested.store(false, std::memory_order_relaxed);
  gWatcherThread = std::thread(BackendThreadMain);
  gWatcherThread.detach();
  internal::ActiveWatchesAdd();
  // The watcher thread is a non-fd activity source: it keeps the idle pump
  // from declaring a program that only waits for file changes wedged.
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

#endif  // !_WIN32
