/**
 * Copyright 2024 ZQH
 *
 * LangEventLoop implementation — Linux epoll + timerfd + eventfd.
 *
 * Design notes:
 * - Uses level-triggered epoll (not edge-triggered) for simplicity
 * - Timer fds and user fds are distinguished by checking the timers list first
 * - data.fd is used in epoll_event (not data.ptr) to avoid pointer invalidation
 *   when vectors resize
 * - Callbacks are looked up from the watchers/timers lists by fd number
 */

#include "lang_event_loop.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>

#include <atomic>
#include <vector>
#include <mutex>
#include <algorithm>

// --- Internal structures ---

struct WatchEntry {
  int fd;
  uint32_t events;
  LangEventCallback callback;
  void *ctx;
};

struct PostedCallbackEntry {
  LangPostedCallback callback;
  void *ctx;
};

struct TimerEntry {
  int timerFd;
  LangEventCallback callback;
  void *ctx;
};

struct LangEventLoop {
  int epollFd{-1};
  int stopFd{-1};       // eventfd for stop notification
  int postFd{-1};       // eventfd for posted callback notification
  std::atomic<bool> running{false};
  std::atomic<bool> stopped{false};

  std::vector<WatchEntry> watchers;
  std::vector<PostedCallbackEntry> postedQueue;
  std::mutex postedMutex;
  std::vector<TimerEntry> timers;

  static LangEventLoop *defaultInstance;
  static std::mutex defaultMutex;
};

LangEventLoop *LangEventLoop::defaultInstance = nullptr;
std::mutex LangEventLoop::defaultMutex;

// --- Internal helpers ---

static WatchEntry *FindWatcher(LangEventLoop *loop, int fd) {
  for (auto &w : loop->watchers) {
    if (w.fd == fd) {
      return &w;
    }
  }
  return nullptr;
}

static TimerEntry *FindTimer(LangEventLoop *loop, int timerFd) {
  for (auto &t : loop->timers) {
    if (t.timerFd == timerFd) {
      return &t;
    }
  }
  return nullptr;
}

static void ProcessPostedCallbacks(LangEventLoop *loop) {
  uint64_t val;
  read(loop->postFd, &val, sizeof(val));

  std::vector<PostedCallbackEntry> localQueue;
  {
    std::lock_guard<std::mutex> lock(loop->postedMutex);
    localQueue.swap(loop->postedQueue);
  }
  for (auto &entry : localQueue) {
    if (entry.callback != nullptr) {
      entry.callback(entry.ctx);
    }
  }
}

// --- Lifecycle ---
LangEventLoop *LangEventLoopNew(void) {
  LangEventLoop *loop = new LangEventLoop();

  loop->epollFd = epoll_create1(EPOLL_CLOEXEC);
  if (loop->epollFd < 0) {
    delete loop;
    return nullptr;
  }

  loop->stopFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  if (loop->stopFd < 0) {
    close(loop->epollFd);
    delete loop;
    return nullptr;
  }

  loop->postFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  if (loop->postFd < 0) {
    close(loop->stopFd);
    close(loop->epollFd);
    delete loop;
    return nullptr;
  }

  // Register stopFd in epoll — use data.fd for internal fds
  struct epoll_event ev;
  ev.events = EPOLLIN;
  ev.data.fd = loop->stopFd;
  epoll_ctl(loop->epollFd, EPOLL_CTL_ADD, loop->stopFd, &ev);

  // Register postFd in epoll
  ev.events = EPOLLIN;
  ev.data.fd = loop->postFd;
  epoll_ctl(loop->epollFd, EPOLL_CTL_ADD, loop->postFd, &ev);

  return loop;
}

void LangEventLoopFree(LangEventLoop *loop) {
  if (loop == nullptr) {
    return;
  }

  for (auto &t : loop->timers) {
    epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, t.timerFd, nullptr);
    close(t.timerFd);
  }
  for (auto &w : loop->watchers) {
    epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, w.fd, nullptr);
  }

  close(loop->stopFd);
  close(loop->postFd);
  close(loop->epollFd);
  delete loop;
}

// --- Run/Stop ---
void LangEventLoopRun(LangEventLoop *loop) {
  if (loop == nullptr) {
    return;
  }
  loop->running.store(true);
  loop->stopped.store(false);

  while (!loop->stopped.load()) {
    struct epoll_event events[64];
    int nfds = epoll_wait(loop->epollFd, events, 64, -1);
    if (nfds < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }

    for (int i = 0; i < nfds; i++) {
      int eventFd = events[i].data.fd;

      // Check for stop signal
      if (eventFd == loop->stopFd) {
        uint64_t val;
        read(loop->stopFd, &val, sizeof(val));
        loop->stopped.store(true);
        break;
      }

      // Check for posted callback signal
      if (eventFd == loop->postFd) {
        ProcessPostedCallbacks(loop);
        continue;
      }

      // Check if this fd is a timer
      TimerEntry *timer = FindTimer(loop, eventFd);
      if (timer != nullptr) {
        uint64_t expirations;
        read(timer->timerFd, &expirations, sizeof(expirations));
        if (timer->callback != nullptr) {
          timer->callback(timer->ctx, timer->timerFd, 0);
        }
        // One-shot timer: auto-remove after firing
        epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, timer->timerFd, nullptr);
        close(timer->timerFd);
        loop->timers.erase(
            std::remove_if(loop->timers.begin(), loop->timers.end(),
                           [eventFd](const TimerEntry &t) { return t.timerFd == eventFd; }),
            loop->timers.end());
        loop->watchers.erase(
            std::remove_if(loop->watchers.begin(), loop->watchers.end(),
                           [eventFd](const WatchEntry &w) { return w.fd == eventFd; }),
            loop->watchers.end());
        continue;
      }

      // Regular fd watcher callback
      WatchEntry *watcher = FindWatcher(loop, eventFd);
      if (watcher != nullptr && watcher->callback != nullptr) {
        watcher->callback(watcher->ctx, eventFd, events[i].events);
      }
    }
  }
  loop->running.store(false);
}

void LangEventLoopStop(LangEventLoop *loop) {
  if (loop == nullptr) {
    return;
  }
  loop->stopped.store(true);
  uint64_t val = 1;
  write(loop->stopFd, &val, sizeof(val));
}

// --- FD Watching ---
int LangEventLoopWatchFd(LangEventLoop *loop, int fd, uint32_t events,
                          LangEventCallback cb, void *ctx) {
  if (loop == nullptr) {
    return -1;
  }

  // If fd is already watched, update it
  WatchEntry *existing = FindWatcher(loop, fd);
  if (existing != nullptr) {
    existing->events = events;
    existing->callback = cb;
    existing->ctx = ctx;
    struct epoll_event ev;
    ev.events = events;
    ev.data.fd = fd;
    epoll_ctl(loop->epollFd, EPOLL_CTL_MOD, fd, &ev);
    return 0;
  }

  WatchEntry entry;
  entry.fd = fd;
  entry.events = events;
  entry.callback = cb;
  entry.ctx = ctx;
  loop->watchers.push_back(entry);

  struct epoll_event ev;
  ev.events = events;
  ev.data.fd = fd;
  if (epoll_ctl(loop->epollFd, EPOLL_CTL_ADD, fd, &ev) < 0) {
    loop->watchers.pop_back();
    return -1;
  }
  return 0;
}

void LangEventLoopUnwatchFd(LangEventLoop *loop, int fd) {
  if (loop == nullptr) {
    return;
  }
  epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, fd, nullptr);
  loop->watchers.erase(
      std::remove_if(loop->watchers.begin(), loop->watchers.end(),
                     [fd](const WatchEntry &w) { return w.fd == fd; }),
      loop->watchers.end());
}

// --- Timer ---
void *LangEventLoopAddTimer(LangEventLoop *loop, uint32_t delayMs,
                             LangEventCallback cb, void *ctx) {
  if (loop == nullptr) {
    return nullptr;
  }

  int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
  if (tfd < 0) {
    return nullptr;
  }

  struct itimerspec spec;
  spec.it_value.tv_sec = delayMs / 1000;
  spec.it_value.tv_nsec = (delayMs % 1000) * 1000000L;
  spec.it_interval.tv_sec = 0;
  spec.it_interval.tv_nsec = 0;  // One-shot
  if (timerfd_settime(tfd, 0, &spec, nullptr) < 0) {
    close(tfd);
    return nullptr;
  }

  // Add timer entry
  TimerEntry timer;
  timer.timerFd = tfd;
  timer.callback = cb;
  timer.ctx = ctx;
  loop->timers.push_back(timer);

  // Register timer fd in epoll — use a WatchEntry so dispatch finds it
  WatchEntry watcher;
  watcher.fd = tfd;
  watcher.events = EPOLLIN;
  watcher.callback = cb;
  watcher.ctx = ctx;
  loop->watchers.push_back(watcher);

  struct epoll_event ev;
  ev.events = EPOLLIN;
  ev.data.fd = tfd;
  if (epoll_ctl(loop->epollFd, EPOLL_CTL_ADD, tfd, &ev) < 0) {
    loop->timers.pop_back();
    loop->watchers.pop_back();
    close(tfd);
    return nullptr;
  }

  return reinterpret_cast<void *>(static_cast<intptr_t>(tfd));
}

void LangEventLoopDelTimer(LangEventLoop *loop, void *timerHandle) {
  if (loop == nullptr || timerHandle == nullptr) {
    return;
  }
  int tfd = static_cast<int>(reinterpret_cast<intptr_t>(timerHandle));
  epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, tfd, nullptr);
  close(tfd);
  loop->timers.erase(
      std::remove_if(loop->timers.begin(), loop->timers.end(),
                     [tfd](const TimerEntry &t) { return t.timerFd == tfd; }),
      loop->timers.end());
  loop->watchers.erase(
      std::remove_if(loop->watchers.begin(), loop->watchers.end(),
                     [tfd](const WatchEntry &w) { return w.fd == tfd; }),
      loop->watchers.end());
}

// --- Query ---
bool LangEventLoopHasWatchers(LangEventLoop *loop) {
  if (loop == nullptr) {
    return false;
  }
  return !loop->watchers.empty() || !loop->timers.empty();
}

// --- Thread-safe Callback Posting ---
void LangEventLoopPostCallback(LangEventLoop *loop,
                                LangPostedCallback callback, void *ctx) {
  if (loop == nullptr) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(loop->postedMutex);
    loop->postedQueue.push_back({callback, ctx});
  }
  uint64_t val = 1;
  write(loop->postFd, &val, sizeof(val));
}

// --- Default singleton ---
LangEventLoop *LangEventLoopGetDefault(void) {
  std::lock_guard<std::mutex> lock(LangEventLoop::defaultMutex);
  if (LangEventLoop::defaultInstance == nullptr) {
    LangEventLoop::defaultInstance = LangEventLoopNew();
  }
  return LangEventLoop::defaultInstance;
}
