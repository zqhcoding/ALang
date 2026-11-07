/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// The three platform backends behind WorkspaceWatcher. Each runs one
// background thread that appends changed .al paths (absolute, UTF-8) to
// the shared pending set; Drain() swaps it out under the mutex. Every
// backend must exit promptly on Stop() (macOS: stop the thread's own run
// loop; Linux: a wake pipe poked into the poll; Windows: CancelIoEx
// aborts the blocking read). Backend failures degrade to a silent no-op:
// the index simply stops refreshing until the next rebuild trigger.

#include "lsp/watcher.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <climits>
#include <cstdint>
#include <mutex>
#include <thread>
#ifndef _WIN32
#include <cstdlib>
#endif
// Platform includes live at global scope, above the namespaces: pulling
// std headers in inside lang::lsp would nest the standard library into
// lang::lsp::std and break every later declaration in this TU.
#if defined(__APPLE__)
#include <CoreServices/CoreServices.h>
#elif defined(__linux__)
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/inotify.h>
#include <unistd.h>

#include <map>
#include <vector>
#elif defined(_WIN32)
#include <windows.h>
#endif

namespace lang {
namespace lsp {

namespace {

bool IsAlPath(const std::string &path) {
  if (path.size() < 3) {
    return false;
  }
  std::string tail = path.substr(path.size() - 3);
  std::transform(tail.begin(), tail.end(), tail.begin(), [](unsigned char c) { return std::tolower(c); });
  return tail == ".al";
}

}  // namespace

struct WorkspaceWatcher::Impl {
  std::thread thread;
  std::mutex mutex;
  std::set<std::string> pending;
  std::string root;
  bool running = false;
  void *osHandle = nullptr;  // macOS: the thread's CFRunLoopRef; Windows: the root HANDLE
  int wakeFd = -1;           // Linux: the wake pipe's write end

  // Coalesce one changed path (non-.al paths drop; duplicates collapse).
  void Post(const std::string &path) {
    if (!IsAlPath(path)) {
      return;
    }
    std::lock_guard<std::mutex> lock(mutex);
    pending.insert(path);
  }
};

#if defined(__APPLE__)

namespace {

void FsEventsCallback(ConstFSEventStreamRef stream, void *clientInfo, size_t numEvents, void *eventPaths,
                      const FSEventStreamEventFlags *flags, const FSEventStreamEventId *ids) {
  (void)stream;
  (void)flags;
  (void)ids;
  auto *paths = static_cast<char **>(eventPaths);
  auto *impl = static_cast<WorkspaceWatcher::Impl *>(clientInfo);
  for (size_t i = 0; i < numEvents; ++i) {
    impl->Post(paths[i]);
  }
}

void *FsEventsMain(void *arg) {
  auto *impl = static_cast<WorkspaceWatcher::Impl *>(arg);
  impl->osHandle = static_cast<void *>(CFRunLoopGetCurrent());
  FSEventStreamContext ctx = {};
  ctx.info = impl;
  const CFStringRef rootRef = CFStringCreateWithCString(kCFAllocatorDefault, impl->root.c_str(), kCFStringEncodingUTF8);
  const void *rootVals[1] = {rootRef};
  CFArrayRef roots = CFArrayCreate(kCFAllocatorDefault, rootVals, 1, nullptr);
  // file-level granularity: the callback sees per-file paths, not
  // directory-level aggregates, so the server rebuild stays precise
  FSEventStreamRef stream =
    FSEventStreamCreate(kCFAllocatorDefault, FsEventsCallback, &ctx, roots, kFSEventStreamEventIdSinceNow, 0.2,
                        kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer);
  CFRelease(roots);
  CFRelease(rootRef);
  if (stream == nullptr) {
    impl->running = false;
    return nullptr;
  }
  const dispatch_queue_t queue = dispatch_queue_create("als.watcher", nullptr);
  FSEventStreamSetDispatchQueue(stream, queue);
  if (!FSEventStreamStart(stream)) {
    FSEventStreamInvalidate(stream);
    FSEventStreamRelease(stream);
    impl->running = false;
    return nullptr;
  }
  // the stream delivers on its dispatch queue; the thread only parks on
  // the running latch (a CFRunLoop here stalled delivery -- measured)
  while (impl->running) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
  FSEventStreamStop(stream);
  FSEventStreamInvalidate(stream);
  FSEventStreamRelease(stream);
  impl->running = false;
  return nullptr;
}

}  // namespace

WorkspaceWatcher::WorkspaceWatcher() : impl_(new Impl()) {}

WorkspaceWatcher::~WorkspaceWatcher() {
  Stop();
  delete impl_;
}

void WorkspaceWatcher::Start(const std::string &root) {
  Stop();
  impl_->pending.clear();
  // the watch APIs do not follow symlinks (FSEvents silently delivers
  // nothing through them, e.g. the /tmp -> /private/tmp alias): the root
  // canonicalizes before scheduling
  std::string watched = root;
  char resolved[PATH_MAX];
  if (realpath(root.c_str(), resolved) != nullptr) {
    watched = resolved;
  }
  impl_->root = watched;
  impl_->osHandle = nullptr;
  impl_->running = true;
  impl_->thread = std::thread(FsEventsMain, impl_);
  // the run loop reference is published by the thread itself; wait for it
  // so Stop() always has a valid handle to stop
  while (impl_->running && impl_->osHandle == nullptr) {
    std::this_thread::yield();
  }
}

void WorkspaceWatcher::Stop() {
  if (!impl_->running) {
    return;
  }
  impl_->running = false;
  if (impl_->thread.joinable()) {
    impl_->thread.join();
  }
  impl_->osHandle = nullptr;
}

bool WorkspaceWatcher::Drain(std::set<std::string> *out) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  if (impl_->pending.empty()) {
    return false;
  }
  out->swap(impl_->pending);
  return true;
}

bool WorkspaceWatcher::Running() const { return impl_->running; }

#elif defined(__linux__)

namespace {

// Watch every directory under the root (bounded like the index walk) and
// translate events to absolute .al paths.
void *InotifyMain(void *arg) {
  auto *impl = static_cast<WorkspaceWatcher::Impl *>(arg);
  const int fd = inotify_init1(0);
  if (fd < 0) {
    impl->running = false;
    return nullptr;
  }
  std::map<int, std::string> dirOf;
  auto addDir = [&](const std::string &dir) {
    const int wd = inotify_add_watch(fd, dir.c_str(), IN_CREATE | IN_DELETE | IN_MODIFY | IN_MOVED_TO | IN_MOVED_FROM);
    if (wd >= 0) {
      dirOf[wd] = dir;
    }
  };
  std::vector<std::string> stack{impl->root};
  int dirs = 0;
  while (!stack.empty() && dirs < 500 && impl->running) {
    const std::string dir = stack.back();
    stack.pop_back();
    addDir(dir);
    dirs += 1;
    DIR *d = opendir(dir.c_str());
    if (d == nullptr) {
      continue;
    }
    struct dirent *ent = nullptr;
    while ((ent = readdir(d)) != nullptr) {
      if (ent->d_name[0] == '.') {
        continue;
      }
      if (ent->d_type == DT_DIR) {
        stack.push_back(dir + "/" + ent->d_name);
      }
    }
    closedir(d);
  }
  std::vector<char> buf(64 * 1024);
  while (impl->running) {
    struct pollfd fds[2];
    fds[0].fd = fd;
    fds[0].events = POLLIN;
    fds[1].fd = impl->wakeFd;
    fds[1].events = POLLIN;
    const int rc = poll(fds, 2, 500);
    if (rc <= 0) {
      continue;  // timeout or EINTR: re-check the running latch
    }
    if (fds[1].revents & POLLIN) {
      break;  // Stop() woke the loop
    }
    const ssize_t n = read(fd, buf.data(), buf.size());
    if (n <= 0) {
      break;
    }
    size_t off = 0;
    while (off < static_cast<size_t>(n)) {
      const struct inotify_event *ev = reinterpret_cast<const struct inotify_event *>(buf.data() + off);
      off += sizeof(struct inotify_event) + ev->len;
      const auto it = dirOf.find(ev->wd);
      if (it == dirOf.end() || ev->len == 0) {
        continue;
      }
      const std::string name = it->second + "/" + ev->name;
      if (ev->mask & (IN_CREATE | IN_MODIFY | IN_MOVED_TO | IN_DELETE | IN_MOVED_FROM)) {
        impl->Post(name);
      }
    }
  }
  close(fd);
  if (impl->wakeFd >= 0) {
    close(impl->wakeFd);
    impl->wakeFd = -1;
  }
  impl->running = false;
  return nullptr;
}

}  // namespace

WorkspaceWatcher::WorkspaceWatcher() : impl_(new Impl()) {}

WorkspaceWatcher::~WorkspaceWatcher() {
  Stop();
  delete impl_;
}

void WorkspaceWatcher::Start(const std::string &root) {
  Stop();
  impl_->pending.clear();
  impl_->root = root;
  int pipeFds[2];
  if (pipe(pipeFds) == 0) {
    fcntl(pipeFds[0], F_SETFL, O_NONBLOCK);
    fcntl(pipeFds[1], F_SETFL, O_NONBLOCK);
    impl_->wakeFd = pipeFds[1];
    // the read end stays open for the whole session; closed in the thread
    // after the loop exits
    impl_->osHandle = reinterpret_cast<void *>(static_cast<intptr_t>(pipeFds[0]));
  }
  impl_->running = true;
  impl_->thread = std::thread(InotifyMain, impl_);
}

void WorkspaceWatcher::Stop() {
  if (!impl_->running) {
    return;
  }
  impl_->running = false;
  if (impl_->wakeFd >= 0) {
    const char wake = 'w';
    // The wake byte is best-effort: a failed write leaves the thread to
    // notice the running flag on its next poll timeout. glibc marks write
    // warn_unused_result, so route through a variable to compile clean.
    const ssize_t written = write(impl_->wakeFd, &wake, 1);
    (void)written;
  }
  if (impl_->thread.joinable()) {
    impl_->thread.join();
  }
  if (impl_->osHandle != nullptr) {
    close(static_cast<int>(reinterpret_cast<intptr_t>(impl_->osHandle)));
    impl_->osHandle = nullptr;
  }
  impl_->wakeFd = -1;
}

bool WorkspaceWatcher::Drain(std::set<std::string> *out) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  if (impl_->pending.empty()) {
    return false;
  }
  out->swap(impl_->pending);
  return true;
}

bool WorkspaceWatcher::Running() const { return impl_->running; }

#elif defined(_WIN32)

namespace {

std::string WideToUtf8(const wchar_t *w, int len) {
  if (len <= 0) {
    return "";
  }
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
  std::string out(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, len, out.data(), n, nullptr, nullptr);
  return out;
}

std::wstring Utf8ToWide(const std::string &s) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring out(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
  out.resize(out.size() - 1);
  return out;
}

// Recursive ReadDirectoryChangesW loop; the read blocks until events or
// CancelIoEx from Stop().
void *RdcwMain(void *arg) {
  auto *impl = static_cast<WorkspaceWatcher::Impl *>(arg);
  const std::wstring wroot = Utf8ToWide(impl->root);
  HANDLE h = CreateFileW(wroot.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    impl->running = false;
    return nullptr;
  }
  impl->osHandle = static_cast<void *>(h);
  OVERLAPPED ov = {};
  ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  std::vector<char> buf(64 * 1024);
  while (impl->running) {
    ResetEvent(ov.hEvent);
    DWORD bytes = 0;
    if (!ReadDirectoryChangesW(h, buf.data(), static_cast<DWORD>(buf.size()), TRUE,
                               FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE, &bytes, &ov, nullptr)) {
      break;
    }
    if (WaitForSingleObject(ov.hEvent, 500) != WAIT_OBJECT_0) {
      continue;  // timeout or aborted: re-check the running latch
    }
    if (!GetOverlappedResult(h, &ov, &bytes, FALSE) || bytes == 0) {
      continue;
    }
    size_t off = 0;
    while (off < bytes) {
      const FILE_NOTIFY_INFORMATION *info = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(buf.data() + off);
      const int len = static_cast<int>(info->FileNameLength / sizeof(wchar_t));
      const std::string rel = WideToUtf8(info->FileName, len);
      if (!rel.empty()) {
        impl->Post(impl->root + "/" + rel);
      }
      if (info->NextEntryOffset == 0) {
        break;
      }
      off += info->NextEntryOffset;
    }
  }
  CloseHandle(ov.hEvent);
  CloseHandle(h);
  impl->osHandle = nullptr;
  impl->running = false;
  return nullptr;
}

}  // namespace

WorkspaceWatcher::WorkspaceWatcher() : impl_(new Impl()) {}

WorkspaceWatcher::~WorkspaceWatcher() {
  Stop();
  delete impl_;
}

void WorkspaceWatcher::Start(const std::string &root) {
  Stop();
  impl_->pending.clear();
  impl_->root = root;
  impl_->osHandle = nullptr;
  impl_->running = true;
  impl_->thread = std::thread(RdcwMain, impl_);
  while (impl_->running && impl_->osHandle == nullptr) {
    std::this_thread::yield();
  }
}

void WorkspaceWatcher::Stop() {
  if (!impl_->running) {
    return;
  }
  impl_->running = false;
  if (impl_->osHandle != nullptr) {
    CancelIoEx(static_cast<HANDLE>(impl_->osHandle), nullptr);
  }
  if (impl_->thread.joinable()) {
    impl_->thread.join();
  }
  impl_->osHandle = nullptr;
}

bool WorkspaceWatcher::Drain(std::set<std::string> *out) {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  if (impl_->pending.empty()) {
    return false;
  }
  out->swap(impl_->pending);
  return true;
}

bool WorkspaceWatcher::Running() const { return impl_->running; }

#else

// Unknown platform: the watcher compiles to a no-op (the index refreshes
// through its other triggers; no fake events are invented).
WorkspaceWatcher::WorkspaceWatcher() : impl_(new Impl()) {}

WorkspaceWatcher::~WorkspaceWatcher() {
  Stop();
  delete impl_;
}

void WorkspaceWatcher::Start(const std::string &root) {
  (void)root;
  impl_->running = false;
}

void WorkspaceWatcher::Stop() { impl_->running = false; }

bool WorkspaceWatcher::Drain(std::set<std::string> *out) {
  (void)out;
  return false;
}

bool WorkspaceWatcher::Running() const { return false; }

#endif

}  // namespace lsp
}  // namespace lang
