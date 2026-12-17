// POSIX backend for the fs file-change notification: Linux uses inotify and
// macOS uses one kqueue with EVFILT_VNODE. Each watch runs its own detached
// watcher thread blocking in the OS wait; change paths are forwarded through
// BackendArrived onto the VM thread (notify-then-drain).
//
// Directory watches are recursive: the tree is expanded at registration and
// every subdirectory gets its own OS watch. A directory created inside a
// watched tree is reported by the parent's event and joined into the watch.
// On macOS a directory vnode only reports structural changes, so each
// regular file also gets its own vnode watch, and a directory event is
// resolved against a directory snapshot: only the children that actually
// appeared, disappeared or changed are reported; when the diff comes back
// empty (a transient change, e.g. a file created and renamed away inside one
// batch) the directory path itself is reported so the change is not lost.
//
// Lifecycle: BackendStart registers the backend state and starts the
// watch's thread (one thread per watch; any number of watches may run at
// the same time); BackendStop signals the stop and clears the entry's
// backend state, and the thread closes its OS resources and frees the state
// on exit - the stop latency is bounded by the wait timeout, and the thread
// never touches VM-owned state after the stop flag is observed.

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
#include <poll.h>
#include <sys/inotify.h>
#endif

namespace fswatch {

namespace {

// One observed tree entry: for a directory the path plus the content
// snapshot the diff runs against; for a regular file (macOS vnode watch)
// just the path.
struct FileStamp {
  uint64_t mtimeNs{0};
  uint64_t size{0};
  uint64_t ino{0};
  bool operator==(const FileStamp &other) const {
    return mtimeNs == other.mtimeNs && size == other.size && ino == other.ino;
  }
};

struct WatchedNode {
  std::string path;
  bool isDir{false};
  // Directory snapshot: child name -> content stamp. Populated for
  // directories on macOS; Linux identifies changes through inotify events.
  std::map<std::string, FileStamp> snapshot;
};

// Per-watch backend state, owned by the watch's thread. The thread only
// reads the id and the stop flag - every other contact goes through
// BackendArrived's registry lookup.
struct PosixWatchState {
  int watchId{0};
  std::atomic<bool> stop{false};
#if defined(__APPLE__)
  int kqFd{-1};
  std::map<int, WatchedNode> nodes;  // fd -> watched node
#else
  int inotifyFd{-1};
  std::map<int, std::string> dirByWd;  // wd -> directory path
#endif
};

#if defined(__APPLE__)

// Stamps one file for the snapshot: mtime (ns), size, inode so a name-only
// diff cannot miss a content write.
bool StampPath(const std::string &path, FileStamp &out) {
  struct stat st{};
  if (lstat(path.c_str(), &st) != 0) {
    return false;
  }
  out.mtimeNs =
    static_cast<uint64_t>(st.st_mtimespec.tv_sec) * 1000000000ull + static_cast<uint64_t>(st.st_mtimespec.tv_nsec);
  out.size = static_cast<uint64_t>(st.st_size);
  out.ino = static_cast<uint64_t>(st.st_ino);
  return true;
}

// Lists one directory into the snapshot map (names and stamps).
void SnapshotDir(const std::string &dir, std::map<std::string, FileStamp> &out) {
  DIR *d = opendir(dir.c_str());
  if (d == nullptr) {
    return;
  }
  struct dirent *de = nullptr;
  while ((de = readdir(d)) != nullptr) {
    if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
      continue;
    }
    FileStamp stamp;
    if (StampPath(dir + "/" + de->d_name, stamp)) {
      out[de->d_name] = stamp;
    }
  }
  closedir(d);
}

#endif  // __APPLE__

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

// Registers one node on the kqueue: vnode events for writes, deletes and
// renames (a create/delete/rename inside the directory fires NOTE_WRITE on
// macOS for directory vnodes).
bool KqAddNode(PosixWatchState *state, int fd, const WatchedNode &node, std::string &errText) {
  struct kevent ev;
  EV_SET(&ev, fd, EVFILT_VNODE, EV_ADD | EV_CLEAR, NOTE_WRITE | NOTE_DELETE | NOTE_RENAME | NOTE_REVOKE, 0, nullptr);
  if (kevent(state->kqFd, &ev, 1, nullptr, 0, nullptr) < 0) {
    errText = "kqueue registration failed for '" + node.path + "': " + strerror(errno);
    return false;
  }
  state->nodes.emplace(fd, node);
  return true;
}

// Reports the children a directory event actually changed, using the
// snapshot taken when the watch was registered (and refreshed after every
// diff). New subdirectories join the watch.
void ReportDirDiff(PosixWatchState *state, WatchedNode &node, int fd) {
  std::map<std::string, FileStamp> fresh;
  SnapshotDir(node.path, fresh);
  bool changed = false;
  for (const auto &kv : fresh) {
    auto old = node.snapshot.find(kv.first);
    if (old == node.snapshot.end() || !(old->second == kv.second)) {
      internal::BackendArrived(state->watchId, node.path + "/" + kv.first);
      changed = true;
      const std::string childPath = node.path + "/" + kv.first;
      struct stat st{};
      if (stat(childPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        // A new subdirectory joins the watch (recursive expansion).
        std::vector<std::string> dirs;
        std::vector<std::string> files;
        ExpandTree(childPath, dirs, files);
        for (const auto &dir : dirs) {
          WatchedNode sub;
          sub.path = dir;
          sub.isDir = true;
          SnapshotDir(dir, sub.snapshot);
          int subFd = open(dir.c_str(), O_EVTONLY | O_CLOEXEC);
          if (subFd >= 0) {
            std::string errText;
            if (!KqAddNode(state, subFd, sub, errText)) {
              close(subFd);
            }
          }
        }
      } else if (stat(childPath.c_str(), &st) == 0 && S_ISREG(st.st_mode) && old == node.snapshot.end()) {
        // A new regular file joins the watch: a directory vnode does not
        // report content writes, so without the file's own vnode watch a
        // later write to it would be invisible.
        WatchedNode sub;
        sub.path = childPath;
        sub.isDir = false;
        int subFd = open(childPath.c_str(), O_EVTONLY | O_CLOEXEC);
        if (subFd >= 0) {
          std::string errText;
          if (!KqAddNode(state, subFd, sub, errText)) {
            close(subFd);
          }
        }
      }
    }
  }
  for (const auto &kv : node.snapshot) {
    if (fresh.find(kv.first) == fresh.end()) {
      internal::BackendArrived(state->watchId, node.path + "/" + kv.first);
      changed = true;
    }
  }
  if (!changed) {
    // The snapshot did not move (a transient structural change inside one
    // batch): report the directory itself so the change is not lost.
    internal::BackendArrived(state->watchId, node.path);
  }
  node.snapshot = std::move(fresh);
}

void StateThreadMain(PosixWatchState *state) {
  while (!state->stop.load(std::memory_order_relaxed)) {
    struct kevent ev;
    struct timespec timeout{0, 200 * 1000 * 1000};  // bounded stop latency
    int n = kevent(state->kqFd, nullptr, 0, &ev, 1, &timeout);
    if (state->stop.load(std::memory_order_relaxed)) {
      break;
    }
    if (n <= 0) {
      continue;
    }
    int fd = static_cast<int>(ev.ident);
    auto found = state->nodes.find(fd);
    if (found == state->nodes.end()) {
      // Event for a node already deregistered (delete/rename chain):
      // nothing to report it against.
      continue;
    }
    WatchedNode &node = found->second;
    if ((ev.fflags & NOTE_DELETE) != 0 || (ev.fflags & NOTE_REVOKE) != 0) {
      // The watched node itself went away: report it and stop watching
      // this fd (the watch stays registered; a re-watch needs a new call).
      internal::BackendArrived(state->watchId, node.path);
      state->nodes.erase(fd);
      close(fd);
      continue;
    }
    if (!node.isDir) {
      // A file vnode: write/rename report the file itself.
      internal::BackendArrived(state->watchId, node.path);
      continue;
    }
    ReportDirDiff(state, node, fd);
  }
  // The thread owns the state: close the OS resources and free it.
  if (state->kqFd >= 0) {
    for (auto &pair : state->nodes) {
      close(pair.first);
    }
    state->nodes.clear();
    close(state->kqFd);
    state->kqFd = -1;
  }
  delete state;
}

#else  // Linux inotify

// Registers one directory on the inotify fd.
bool InAddDir(PosixWatchState *state, const std::string &path, std::string &errText) {
  int wd = inotify_add_watch(
    state->inotifyFd, path.c_str(),
    IN_CREATE | IN_DELETE | IN_MODIFY | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_DELETE_SELF | IN_MOVE_SELF);
  if (wd < 0) {
    errText = "inotify_add_watch failed for '" + path + "': " + strerror(errno);
    return false;
  }
  state->dirByWd.emplace(wd, path);
  return true;
}

void StateThreadMain(PosixWatchState *state) {
  std::vector<unsigned char> buf(64 * 1024);
  while (!state->stop.load(std::memory_order_relaxed)) {
    struct pollfd pfd;
    pfd.fd = state->inotifyFd;
    pfd.events = POLLIN;
    int ready = poll(&pfd, 1, 200);  // bounded stop latency
    if (state->stop.load(std::memory_order_relaxed)) {
      break;
    }
    if (ready <= 0) {
      continue;
    }
    ssize_t n = read(state->inotifyFd, buf.data(), buf.size());
    if (n <= 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    ssize_t off = 0;
    while (off + static_cast<ssize_t>(sizeof(struct inotify_event)) <= n) {
      struct inotify_event *ie = reinterpret_cast<struct inotify_event *>(buf.data() + off);
      off += static_cast<ssize_t>(sizeof(struct inotify_event)) + ie->len;
      auto found = state->dirByWd.find(ie->wd);
      if (found == state->dirByWd.end()) {
        continue;
      }
      std::string dirPath = found->second;
      std::string name = ie->len > 0 ? std::string(ie->name) : std::string();
      std::string changePath = name.empty() ? dirPath : dirPath + "/" + name;
      if ((ie->mask & IN_DELETE_SELF) != 0 || (ie->mask & IN_MOVE_SELF) != 0) {
        // The watched directory itself went away: report it and stop
        // watching this directory (the watch stays registered).
        internal::BackendArrived(state->watchId, changePath);
        inotify_rm_watch(state->inotifyFd, ie->wd);
        state->dirByWd.erase(ie->wd);
        continue;
      }
      internal::BackendArrived(state->watchId, changePath);
      // A new directory inside the tree joins the watch (recursive
      // expansion of the created subtree).
      if ((ie->mask & IN_ISDIR) != 0 && ((ie->mask & IN_CREATE) != 0 || (ie->mask & IN_MOVED_TO) != 0)) {
        struct stat st{};
        if (stat(changePath.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
          std::vector<std::string> dirs;
          std::vector<std::string> files;
          ExpandTree(changePath, dirs, files);
          for (const auto &dir : dirs) {
            std::string errText;
            if (!InAddDir(state, dir, errText)) {
              break;
            }
          }
        }
      }
      if ((ie->mask & IN_IGNORED) != 0) {
        state->dirByWd.erase(ie->wd);
      }
    }
  }
  // The thread owns the state: close the OS resources and free it.
  if (state->inotifyFd >= 0) {
    state->dirByWd.clear();
    close(state->inotifyFd);
    state->inotifyFd = -1;
  }
  delete state;
}

#endif

}  // namespace

int BackendStart(WatchEntry *entry, LangModuleApi *api, std::string &errText) {
  auto *state = new PosixWatchState();
  state->watchId = entry->id;

#if defined(__APPLE__)
  state->kqFd = kqueue();
  if (state->kqFd < 0) {
    errText = "kqueue() failed: " + std::string(strerror(errno));
    delete state;
    return errno != 0 ? errno : 1;
  }
#else
  state->inotifyFd = inotify_init1(IN_CLOEXEC);
  if (state->inotifyFd < 0) {
    errText = "inotify_init failed: " + std::string(strerror(errno));
    delete state;
    return errno != 0 ? errno : 1;
  }
#endif

  // Recursive expansion of every watched root.
  bool ok = true;
  for (const auto &root : entry->rootPaths) {
    std::vector<std::string> dirs;
    std::vector<std::string> files;
    ExpandTree(root, dirs, files);
    for (const auto &dir : dirs) {
#if defined(__APPLE__)
      int fd = open(dir.c_str(), O_EVTONLY | O_CLOEXEC);
      if (fd < 0) {
        errText = "open failed for '" + dir + "': " + strerror(errno);
        ok = false;
        break;
      }
      WatchedNode node;
      node.path = dir;
      node.isDir = true;
      SnapshotDir(dir, node.snapshot);
      if (!KqAddNode(state, fd, node, errText)) {
        close(fd);
        ok = false;
        break;
      }
#else
      if (!InAddDir(state, dir, errText)) {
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
        WatchedNode node;
        node.path = file;
        node.isDir = false;
        if (!KqAddNode(state, fd, node, errText)) {
          close(fd);
          ok = false;
          break;
        }
      }
    }
#endif
    if (!ok) {
      break;
    }
  }
  if (!ok) {
#if defined(__APPLE__)
    for (auto &pair : state->nodes) {
      close(pair.first);
    }
    state->nodes.clear();
    close(state->kqFd);
#else
    state->dirByWd.clear();
    close(state->inotifyFd);
#endif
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
  auto *state = static_cast<PosixWatchState *>(entry->backendState);
  // The thread observes the flag within the wait timeout, closes its OS
  // resources and frees the state; it never touches VM state afterwards
  // (BackendArrived checks the shutdown probe before staging a path).
  state->stop.store(true, std::memory_order_relaxed);
  entry->backendState = nullptr;
  internal::ActiveWatchesRemove();
  if (entry->activityHandle != nullptr && entry->loopApi != nullptr) {
    entry->loopApi->Close(nullptr, entry->activityHandle);
    entry->activityHandle = nullptr;
  }
}

}  // namespace fswatch

#endif  // !_WIN32
