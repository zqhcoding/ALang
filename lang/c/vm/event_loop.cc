#include "event_loop.h"
#include "event_loop_debug.h"

#include <stdio.h>
#include <errno.h>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

#ifdef __linux__
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/timerfd.h>
#elif defined(__APPLE__)
#include <sys/event.h>
#include <sys/time.h>
#elif defined(_WIN32)
#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#include <io.h>
#pragma comment(lib, "ws2_32.lib")
#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#endif
#endif

#include <atomic>
#include <vector>
#include <list>
#include <mutex>
#include <thread>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <cstdlib>

#include <stdarg.h>
#include <cstdio>
#include <cstring>

#ifdef _WIN32
static int g_wsaRefCount = 0;
static std::mutex g_wsaMutex;
#endif

namespace lang {

struct WatchEntry {
  int fd;
  uint32_t events;
  EventCallback callback;
  void *ctx;
};

struct PostedCallbackEntry {
  PostedCallback callback;
  void *ctx;
};

struct TimerEntry {
#ifdef __linux__
  int timerFd;
#elif defined(__APPLE__)
  uintptr_t timerId;
#elif defined(_WIN32)
  uint64_t expireTimeMs{0};
  bool active{false};
  uint64_t timerId{0};
#endif
  EventCallback callback;
  void *ctx;
};

struct EventLoop {
#ifdef __linux__
  int epollFd{-1};
  int stopFd{-1};
  int postFd{-1};
#elif defined(__APPLE__)
  int kqFd{-1};
  int stopPipe[2]{-1, -1};
  int postPipe[2]{-1, -1};
  uintptr_t nextTimerId{256};
#elif defined(_WIN32)
  SOCKET wakeupFd{INVALID_SOCKET};
  struct sockaddr_in wakeupAddr;
  uint64_t nextTimerId{256};
#endif
  std::atomic<bool> running{false};
  std::atomic<bool> stopped{false};
  std::atomic<bool> hasPendingPosts{false};

  std::vector<WatchEntry> watchers;
  std::vector<PostedCallbackEntry> postedQueue;
  std::mutex postedMutex;
  std::list<TimerEntry> timers;

  static EventLoop *defaultInstance;
  static std::mutex defaultMutex;
};

EventLoop *EventLoop::defaultInstance = nullptr;
std::mutex EventLoop::defaultMutex;

#if DEBUG_EVENT_LOOP
static int ELDLoopedPostedCount(EventLoop *loop) {
  std::lock_guard<std::mutex> lock(loop->postedMutex);
  return (int)loop->postedQueue.size();
}

void EventLoopDebugLog(const char *fmt, ...) {
  // Gated by the AL_EV_LOOP_DBG environment variable ("1" enables, anything
  // else disables). Default OFF so the debug instrumentation does not add
  // overhead or alter timing/heap layout in normal runs. Read once per process.
  static const bool sEnabled = [] {
    const char *v = std::getenv("AL_EV_LOOP_DBG");
    return v != nullptr && v[0] != '\0' && v[0] != '0';
  }();
  if (!sEnabled) {
    return;
  }

  static std::mutex sLogMutex;
  static FILE *sLogFile = nullptr;
  static bool sInitDone = false;

  std::lock_guard<std::mutex> lock(sLogMutex);
  if (!sInitDone) {
    sInitDone = true;
    // Lazily open the working-directory log file. Uses append mode so the file
    // survives across multiple runs and the earliest posted callbacks (which
    // may arrive before VM init) are still captured.
    sLogFile = fopen("event_loop_debug.log", "ab");
    if (sLogFile != nullptr) {
      // Line-buffered so each entry is flushed in full. Provide an explicit
      // buffer (MSVC rejects setvbuf with a NULL buffer + size 0).
      static char sLogBuf[256];
      setvbuf(sLogFile, sLogBuf, _IOLBF, sizeof(sLogBuf));
    }
  }

  char body[512];
  va_list args;
  va_start(args, fmt);
  vsnprintf(body, sizeof(body), fmt, args);
  va_end(args);
  body[sizeof(body) - 1] = '\0';

  // Build a wall-clock timestamp "[HH:MM:SS.mmm] " and prefixes the body. A
  // thread tag is baked into the stamp so worker vs VM vs mouse/event threads
  // can be told apart in a single log stream without touching call sites.
  char stamp[96];
  {
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmv;
#if defined(_WIN32)
    localtime_s(&tmv, &tt);
#else
    localtime_r(&tt, &tmv);
#endif
    const unsigned long long tid = static_cast<unsigned long long>(
        std::hash<std::thread::id>{}(std::this_thread::get_id()));
    std::snprintf(stamp, sizeof(stamp), "[T%llx %02d:%02d:%02d.%03lld] ", tid, tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
                  (long long)ms.count());
  }

  if (sLogFile != nullptr) {
    fputs(stamp, sLogFile);
    fputs(body, sLogFile);
    fflush(sLogFile);
  }
  fputs(stamp, stderr);
  fputs(body, stderr);
}
#else
void EventLoopDebugLog(const char *fmt, ...) { (void)fmt; }
#endif

// --- Internal helpers ---

static WatchEntry *FindWatcher(EventLoop *loop, int fd) {
  for (auto &w : loop->watchers) {
    if (w.fd == fd) {
      return &w;
    }
  }
  return nullptr;
}

#ifdef __linux__
static TimerEntry *FindTimer(EventLoop *loop, int timerFd) {
  for (auto &t : loop->timers) {
    if (t.timerFd == timerFd) {
      return &t;
    }
  }
  return nullptr;
}
#elif defined(__APPLE__)
static TimerEntry *FindTimerById(EventLoop *loop, uintptr_t timerId) {
  for (auto &t : loop->timers) {
    if (t.timerId == timerId) {
      return &t;
    }
  }
  return nullptr;
}
#endif

static void ProcessPostedCallbacks(EventLoop *loop) {
#ifdef __linux__
  uint64_t val;
  ssize_t n = read(loop->postFd, &val, sizeof(val));
  if (n != (ssize_t)sizeof(val)) {
    if (errno != EAGAIN) {
      fprintf(stderr, "[EventLoop] ProcessPostedCallbacks: read(postFd=%d) expected %zu bytes, got %zd (errno=%d)\n",
              loop->postFd, sizeof(val), n, errno);
    }
  }
#elif defined(__APPLE__)
  char buf[64];
  ssize_t n = read(loop->postPipe[0], buf, sizeof(buf));
  if (n < 0 && errno != EAGAIN) {
    fprintf(stderr, "[EventLoop] ProcessPostedCallbacks: read(postPipe) error (errno=%d)\n", errno);
  }
#elif defined(_WIN32)
  char buf[64];
  sockaddr_storage fromAddr;
  socklen_t fromLen = sizeof(fromAddr);
  int rr = recvfrom(loop->wakeupFd, buf, sizeof(buf), 0, (sockaddr *)&fromAddr, &fromLen);
  ELOOP_DEBUG("ProcessPostedCallbacks: recvfrom wakeupFd returned %d err=%d", rr,
              (rr < 0) ? (int)WSAGetLastError() : 0);
#endif

  std::vector<PostedCallbackEntry> localQueue;
  {
    std::lock_guard<std::mutex> lock(loop->postedMutex);
    localQueue.swap(loop->postedQueue);
  }
  loop->hasPendingPosts = false;
  ELOOP_DEBUG("ProcessPostedCallbacks: draining %d posted callback(s); pending=%d", (int)localQueue.size(),
              ELDLoopedPostedCount(loop));
  for (auto &entry : localQueue) {
    if (entry.callback != nullptr) {
      ELOOP_DEBUG("  -> invoke cb=%p ctx=%p", (void *)entry.callback, entry.ctx);
      entry.callback(entry.ctx);
    }
  }
}

#ifdef _WIN32
static uint64_t GetNowMs(void) {
#ifdef _WIN32
  static LARGE_INTEGER freq = {0};
  if (freq.QuadPart == 0) {
    QueryPerformanceFrequency(&freq);
  }
  LARGE_INTEGER cnt;
  QueryPerformanceCounter(&cnt);
  return (uint64_t)(cnt.QuadPart * 1000ULL / freq.QuadPart);
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
#endif
}
#endif

#ifdef __APPLE__
static int SetNonblockCloexec(int fd) {
  int flags = fcntl(fd, F_GETFL);
  if (flags < 0) {
    return -1;
  }
  if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
    return -1;
  }
  flags = fcntl(fd, F_GETFD);
  if (flags < 0) {
    return -1;
  }
  if (fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0) {
    return -1;
  }
  return 0;
}
#endif

// --- Wakeup: write one byte to wake up the event loop ---

#if defined(_WIN32)
static void WakeupEventLoop(EventLoop *loop) {
  int sr = sendto(loop->wakeupFd, "", 1, 0, (struct sockaddr *)&loop->wakeupAddr, sizeof(loop->wakeupAddr));
  ELOOP_DEBUG_VERBOSE("WakeupEventLoop: sendto wakeupFd returned %d err=%d", sr, (sr < 0) ? (int)WSAGetLastError() : 0);
}
#endif

// --- Lifecycle ---

EventLoop *NewEventLoop(void) {
  EventLoop *loop = new EventLoop();

#ifdef __linux__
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

  struct epoll_event ev;
  ev.events = EPOLLIN;
  ev.data.fd = loop->stopFd;
  epoll_ctl(loop->epollFd, EPOLL_CTL_ADD, loop->stopFd, &ev);

  ev.events = EPOLLIN;
  ev.data.fd = loop->postFd;
  epoll_ctl(loop->epollFd, EPOLL_CTL_ADD, loop->postFd, &ev);

#elif defined(__APPLE__)
  loop->kqFd = kqueue();
  if (loop->kqFd < 0) {
    delete loop;
    return nullptr;
  }

  if (pipe(loop->stopPipe) < 0) {
    close(loop->kqFd);
    delete loop;
    return nullptr;
  }
  if (SetNonblockCloexec(loop->stopPipe[0]) < 0 || SetNonblockCloexec(loop->stopPipe[1]) < 0) {
    close(loop->stopPipe[0]);
    close(loop->stopPipe[1]);
    close(loop->kqFd);
    delete loop;
    return nullptr;
  }

  if (pipe(loop->postPipe) < 0) {
    close(loop->stopPipe[0]);
    close(loop->stopPipe[1]);
    close(loop->kqFd);
    delete loop;
    return nullptr;
  }
  if (SetNonblockCloexec(loop->postPipe[0]) < 0 || SetNonblockCloexec(loop->postPipe[1]) < 0) {
    close(loop->postPipe[0]);
    close(loop->postPipe[1]);
    close(loop->stopPipe[0]);
    close(loop->stopPipe[1]);
    close(loop->kqFd);
    delete loop;
    return nullptr;
  }

  struct kevent changes[2];
  EV_SET(&changes[0], loop->stopPipe[0], EVFILT_READ, EV_ADD, 0, 0, nullptr);
  EV_SET(&changes[1], loop->postPipe[0], EVFILT_READ, EV_ADD, 0, 0, nullptr);
  if (kevent(loop->kqFd, changes, 2, nullptr, 0, nullptr) < 0) {
    close(loop->postPipe[0]);
    close(loop->postPipe[1]);
    close(loop->stopPipe[0]);
    close(loop->stopPipe[1]);
    close(loop->kqFd);
    delete loop;
    return nullptr;
  }

#elif defined(_WIN32)
  {
    std::lock_guard<std::mutex> lock(g_wsaMutex);
    if (g_wsaRefCount == 0) {
      WSADATA wsaData;
      WSAStartup(MAKEWORD(2, 2), &wsaData);
    }
    ++g_wsaRefCount;
  }

  loop->wakeupFd = socket(AF_INET, SOCK_DGRAM, 0);
  if (loop->wakeupFd == INVALID_SOCKET) {
    delete loop;
    return nullptr;
  }

  struct sockaddr_in bindAddr;
  memset(&bindAddr, 0, sizeof(bindAddr));
  bindAddr.sin_family = AF_INET;
  bindAddr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  bindAddr.sin_port = 0;
  if (bind(loop->wakeupFd, (struct sockaddr *)&bindAddr, sizeof(bindAddr)) < 0) {
    closesocket(loop->wakeupFd);
    delete loop;
    return nullptr;
  }

  int addrLen = sizeof(loop->wakeupAddr);
  getsockname(loop->wakeupFd, (struct sockaddr *)&loop->wakeupAddr, &addrLen);

  u_long nonblock = 1;
  ioctlsocket(loop->wakeupFd, FIONBIO, &nonblock);
#endif

  return loop;
}

void FreeEventLoop(EventLoop *loop) {
  if (loop == nullptr) {
    return;
  }

#ifdef __linux__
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
#elif defined(__APPLE__)
  for (auto &t : loop->timers) {
    struct kevent ev;
    EV_SET(&ev, t.timerId, EVFILT_TIMER, EV_DELETE, 0, 0, nullptr);
    kevent(loop->kqFd, &ev, 1, nullptr, 0, nullptr);
  }
  close(loop->kqFd);
  close(loop->stopPipe[0]);
  close(loop->stopPipe[1]);
  close(loop->postPipe[0]);
  close(loop->postPipe[1]);
#elif defined(_WIN32)
  if (loop->wakeupFd != INVALID_SOCKET) {
    closesocket(loop->wakeupFd);
  }
  {
    std::lock_guard<std::mutex> lock(g_wsaMutex);
    g_wsaRefCount--;
    if (g_wsaRefCount == 0) {
      WSACleanup();
    }
  }
#endif

  delete loop;
}

// --- Run/Stop ---

void PollStdinOnce(EventLoop *loop, bool allowEof);

void RunEventLoop(EventLoop *loop) {
  if (loop == nullptr) {
    return;
  }
  loop->running.store(true);
  loop->stopped.store(false);
  ELOOP_DEBUG("RunEventLoop: enter (stopped reset, watchers=%d timers=%d pending=%d)", (int)loop->watchers.size(),
              (int)loop->timers.size(), ELDLoopedPostedCount(loop));

#ifdef __linux__
  uint64_t stale;
  ssize_t sr = read(loop->stopFd, &stale, sizeof(stale));
  if (sr < 0 && errno != EAGAIN) {
    perror("[EventLoop] RunEventLoop: drain(stopFd)");
  }

  while (!loop->stopped.load()) {
    struct epoll_event events[64];
    int nfds = epoll_wait(loop->epollFd, events, 64, -1);
    if (nfds < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }

    for (int i = 0; i < nfds; ++i) {
      int eventFd = events[i].data.fd;
      if (eventFd == loop->stopFd) {
        uint64_t val;
        ssize_t n = read(loop->stopFd, &val, sizeof(val));
        if (n != (ssize_t)sizeof(val)) {
          fprintf(stderr, "[EventLoop] RunEventLoop: read(stopFd=%d) expected %d bytes, got %d (errno=%d)\n",
                  loop->stopFd, (int)sizeof(val), (int)n, errno);
        }
        loop->stopped.store(true);
        break;
      }
      if (eventFd == loop->postFd) {
        ProcessPostedCallbacks(loop);
        // Delivered wakeups may have made coroutines READY (possibly on an
        // outer scheduler queue during nested RunCoroUntilDone). Return to
        // the scheduler instead of waiting for the next hardware event,
        // which may never come during silent I/O waits.
        loop->stopped.store(true);
        break;
      }
      TimerEntry *timer = FindTimer(loop, eventFd);
      if (timer != nullptr) {
        uint64_t expirations;
        ssize_t n = read(timer->timerFd, &expirations, sizeof(expirations));
        if (n != (ssize_t)sizeof(expirations) && errno != EAGAIN) {
          fprintf(stderr, "[EventLoop] RunEventLoop: read(timerFd=%d) expected %d bytes, got %d\n", timer->timerFd,
                  (int)sizeof(expirations), (int)n);
        }
        if (timer->callback != nullptr) {
          timer->callback(timer->ctx, timer->timerFd, 0);
        }
        epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, timer->timerFd, nullptr);
        close(timer->timerFd);
        loop->timers.remove_if([eventFd](const TimerEntry &t) { return t.timerFd == eventFd; });
        loop->watchers.erase(std::remove_if(loop->watchers.begin(), loop->watchers.end(),
                                            [eventFd](const WatchEntry &w) { return w.fd == eventFd; }),
                             loop->watchers.end());
        // Timer fired -> its callback typically CoroUnblock'ed a sleeper and
        // called StopEventLoop (which sets stopped=true).  Mark the loop as
        // stopped so the while() exits after draining the current event batch,
        // but do NOT break — other timers may have fired in the same
        // epoll_wait batch and their callbacks must run, otherwise the
        // corresponding coroutines deadlock (especially on kqueue where
        // EVFILT_TIMER events are one-shot and discarded if not processed).
        loop->stopped.store(true);
      }
      WatchEntry *watcher = FindWatcher(loop, eventFd);
      if (watcher != nullptr && watcher->callback != nullptr) {
        watcher->callback(watcher->ctx, eventFd, events[i].events);
      }
    }
  }

#elif defined(__APPLE__)
  char drainBuf[64];
  ssize_t sr = read(loop->stopPipe[0], drainBuf, sizeof(drainBuf));
  if (sr < 0 && errno != EAGAIN) {
    perror("[EventLoop] RunEventLoop: drain(stopPipe)");
  }

  while (!loop->stopped.load()) {
    struct kevent events[64];
    int n = kevent(loop->kqFd, nullptr, 0, events, 64, nullptr);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }

    for (int i = 0; i < n; ++i) {
      uintptr_t ident = events[i].ident;

      if (ident == (uintptr_t)loop->stopPipe[0]) {
        read(loop->stopPipe[0], drainBuf, sizeof(drainBuf));
        loop->stopped.store(true);
        break;
      }

      if (ident == (uintptr_t)loop->postPipe[0]) {
        ProcessPostedCallbacks(loop);
        // See epoll branch: deliver wakeups back to the scheduler promptly.
        loop->stopped.store(true);
        break;
      }

      if (events[i].filter == EVFILT_TIMER) {
        if (std::getenv("AL_SCHED_DBG")) {
          fprintf(stderr, "[LOOP] kqueue timer fired ident=%llu\n", (unsigned long long)ident);
        }
        TimerEntry *timer = FindTimerById(loop, ident);
        if (timer != nullptr) {
          if (timer->callback != nullptr) {
            timer->callback(timer->ctx, (int)ident, 0);
          }
          loop->timers.remove_if([ident](const TimerEntry &t) { return t.timerId == ident; });
        }
        // Timer fired -> callback typically CoroUnblock'ed a sleeper and
        // called StopEventLoop.  Mark stopped so the while() exits after
        // draining the current kevent batch, but do NOT break — kqueue
        // EVFILT_TIMER events are one-shot; if multiple timers expire
        // simultaneously, breaking here discards the remaining events and
        // deadlocks the corresponding coroutines.
        loop->stopped.store(true);
      }

      int fd = (int)ident;
      uint32_t evFlags = 0;
      if (events[i].filter == EVFILT_READ) {
        evFlags |= kEventRead;
      }
      if (events[i].filter == EVFILT_WRITE) {
        evFlags |= kEventWrite;
      }
      if (events[i].flags & EV_EOF) {
        evFlags |= kEventError;
      }

      WatchEntry *watcher = FindWatcher(loop, fd);
      if (watcher != nullptr && watcher->callback != nullptr) {
        watcher->callback(watcher->ctx, fd, evFlags);
      }
    }
  }

#elif defined(_WIN32)
  while (!loop->stopped.load()) {
    ELOOP_DEBUG("RunEventLoop: WSAPoll iteration (stopped=%d pending=%d watchers=%d)", (int)loop->stopped.load(),
                ELDLoopedPostedCount(loop), (int)loop->watchers.size());
    int timeoutMs = -1;
    uint64_t now = GetNowMs();
    for (auto &t : loop->timers) {
      if (t.active && t.expireTimeMs <= now) {
        timeoutMs = 0;
        break;
      }
    }
    if (timeoutMs != 0) {
      for (auto &t : loop->timers) {
        if (!t.active) {
          continue;
        }
        int64_t remaining = (int64_t)(t.expireTimeMs - now);
        if (remaining < 0) {
          remaining = 0;
        }
        if (timeoutMs < 0 || (int)remaining < timeoutMs) {
          timeoutMs = (int)remaining;
        }
      }
    }

    // Build WSAPoll array — skip STDIN_FILENO (WSAPoll can't poll console/pipe)
    size_t pollCount = 1 + loop->watchers.size();
    std::vector<WSAPOLLFD> pollfds(pollCount);
    int nfds = 0;
    bool watchingStdin = false;
    if (loop->wakeupFd != INVALID_SOCKET) {
      pollfds[nfds].fd = loop->wakeupFd;
      pollfds[nfds].events = POLLIN;
      pollfds[nfds].revents = 0;
      ++nfds;
    }
    for (auto &w : loop->watchers) {
      if (w.fd == STDIN_FILENO) {
        watchingStdin = true;
        continue;
      }
      pollfds[nfds].fd = (SOCKET)(intptr_t)w.fd;
      pollfds[nfds].events = 0;
      if (w.events & kEventRead) {
        pollfds[nfds].events |= POLLIN;
      }
      if (w.events & kEventWrite) {
        pollfds[nfds].events |= POLLOUT;
      }
      pollfds[nfds].revents = 0;
      ++nfds;
    }

    // Cap timeout so we periodically check stdin when watching it
    if (watchingStdin && (timeoutMs < 0 || timeoutMs > 50)) {
      timeoutMs = 50;
    }

    ELOOP_DEBUG_VERBOSE("RunEventLoop: WSAPoll calling timeoutMs=%d nfds=%d", timeoutMs, nfds);
    int n = WSAPoll(pollfds.data(), (ULONG)nfds, timeoutMs);
    ELOOP_DEBUG_VERBOSE("RunEventLoop: WSAPoll returned %d err=%d", n, (n < 0) ? (int)WSAGetLastError() : 0);
    if (n < 0) {
      int err = WSAGetLastError();
      if (err == WSAEINTR) {
        continue;
      }
      break;
    }

    now = GetNowMs();
    bool timerFired = false;
    for (auto it = loop->timers.begin(); it != loop->timers.end();) {
      if (!it->active) {
        it = loop->timers.erase(it);
        continue;
      }
      if (it->expireTimeMs <= now) {
        if (it->callback != nullptr) {
          it->callback(it->ctx, 0, 0);
        }
        it = loop->timers.erase(it);
        timerFired = true;
        continue;
      }
      ++it;
    }
    if (timerFired) {
      // Timer fired -> return to the scheduler so newly READY coroutines run
      // (parity with the epoll/kqueue branches; prevents starvation when no
      // further socket/console events arrive during silent I/O waits).
      loop->stopped.store(true);
    }

    if (n > 0) {
      ELOOP_DEBUG("RunEventLoop: WSAPoll returned %d ready fd(s)", n);
      for (int i = 0; i < nfds; ++i) {
        if (pollfds[i].revents == 0) {
          continue;
        }

        if (pollfds[i].fd == loop->wakeupFd) {
          ELOOP_DEBUG("RunEventLoop: wakeupFd fired -> ProcessPostedCallbacks (pending=%d)",
                      ELDLoopedPostedCount(loop));
          ProcessPostedCallbacks(loop);
          // Delivered wakeups may have made coroutines READY elsewhere;
          // hand control back to the scheduler (parity with epoll/kqueue).
          loop->stopped.store(true);
          break;
        }

        int fd = (int)(intptr_t)pollfds[i].fd;
        uint32_t evFlags = 0;
        if (pollfds[i].revents & POLLIN) {
          evFlags |= kEventRead;
        }
        if (pollfds[i].revents & POLLOUT) {
          evFlags |= kEventWrite;
        }
        if (pollfds[i].revents & (POLLERR | POLLHUP)) {
          evFlags |= kEventError;
        }

        WatchEntry *watcher = FindWatcher(loop, fd);
        if (watcher != nullptr && watcher->callback != nullptr) {
          watcher->callback(watcher->ctx, fd, evFlags);
        }
        if (loop->stopped.load()) {
          break;
        }
      }
    }

    // Check stdin watcher separately — WSAPoll cannot poll non-socket handles.
    // Console handles are signaled by ANY pending record (key-up, focus, mouse
    // events); the callback drains records via ReadConsoleInput and never calls
    // read() on consoles, so spurious signals are harmless there. Pipes are
    // checked for actual readable bytes to avoid waking on zero-length data.
    PollStdinOnce(loop);
  }
#endif

  ELOOP_DEBUG("RunEventLoop: exit (stopped=%d pending=%d left)", (int)loop->stopped.load(), ELDLoopedPostedCount(loop));
  loop->running.store(false);
}

// Non-blocking single-shot stdin check (Windows): fires the stdin watcher
// callback when readable bytes are in the pipe or console records are pending.
// Called both from the event loop's own cycle and from the VM's coroutine
// pump when other coroutines keep executing (RunEventLoop would block there).
// allowEof=false (pump context): closed pipes and non-pipe handles do NOT
// fire — an eager EOF sentinel would wake feedInput-driven coroutines with
// void before the feeder runs. EOF is delivered only when the VM fully stalls
// (RunEventLoop context, allowEof=true).
void PollStdinOnce(EventLoop *loop, bool allowEof) {
#ifdef _WIN32
  if (loop == nullptr) {
    return;
  }
  bool watchingStdin = false;
  for (auto &w : loop->watchers) {
    if (w.fd == STDIN_FILENO) {
      watchingStdin = true;
      break;
    }
  }
  if (!watchingStdin || loop->stopped.load()) {
    return;
  }
  HANDLE hStdin = (HANDLE)_get_osfhandle(STDIN_FILENO);
  if (hStdin != INVALID_HANDLE_VALUE) {
    bool inputAvailable = false;
    bool recordsOnly = false;
    DWORD consoleMode = 0;
    if (GetConsoleMode(hStdin, &consoleMode)) {
      inputAvailable = (WaitForSingleObject(hStdin, 0) == WAIT_OBJECT_0);
    } else {
      // Piped stdin (redirect or ConPTY): fire only on actual data.
      //
      // IMPORTANT under a pseudo-console: PeekNamedPipe/ReadFile on the input
      // pipe BLOCK while the parser is mid-conversion (an Enter/CR batch in
      // particular leaves it waiting for the next input byte), and the parser
      // converts unread pipe bytes into console records with a delay. So:
      //  * the pipe is PEEKED first — a peek-only call never blocks, and any
      //    pipe bytes (handed through immediately) are seen here;
      //  * console records (only reachable via CONIN$) are queried second;
      //  * when records are pending, the callback is told (via kEventWrite)
      //    to skip its own pipe peek — a peek right after a console API ran
      //    blocks — and drain the records instead.
      // The callback pushes drained records before piped bytes, preserving
      // input order (pipe bytes seen by a poll always precede the records
      // generated from later-written characters).
      DWORD avail = 0;
      if (PeekNamedPipe(hStdin, nullptr, 0, nullptr, &avail, nullptr)) {
        if (avail > 0) {
          inputAvailable = true;
        } else {
          HANDLE conin = static_cast<HANDLE>(LangEventLoopGetConIn());
          DWORD pending = 0;
          if (conin != INVALID_HANDLE_VALUE && GetNumberOfConsoleInputEvents(conin, &pending) && pending > 0) {
            inputAvailable = true;
            recordsOnly = true;
          }
        }
      } else {
        // Not a pipe, not a console: a regular file or similar handle.
        // WaitForSingleObject is unreliable here (a prior failed I/O such as
        // PeekNamedPipe above can leave the file object non-signalled). Reads
        // on regular files never block, so in the pump context (allowEof=false)
        // fire only for FILE_TYPE_DISK so stdin data flows while other
        // coroutines run. NUL / invalid / unknown handles (the bash tool's
        // closed stdin is one of these) are EOF-like and must not fire — an
        // eager "" sentinel would wake feedInput-driven coroutines with void
        // before the feeder runs. EOF delivery stays with the fully-stalled
        // RunEventLoop path (allowEof=true), which fires unconditionally so a
        // closed pipe / exhausted file can deliver its EOF sentinel.
        if (allowEof) {
          inputAvailable = true;
        } else if (GetFileType(hStdin) == FILE_TYPE_DISK) {
          inputAvailable = true;
        }
      }
    }
    if (inputAvailable) {
      uint32_t evFlags = kEventRead;
      if (recordsOnly) {
        evFlags |= kEventWrite;
      }
      for (auto &w : loop->watchers) {
        if (w.fd == STDIN_FILENO && w.callback != nullptr) {
          w.callback(w.ctx, w.fd, evFlags);
          break;
        }
      }
    }
  }
#endif
}

void StopEventLoop(EventLoop *loop) {
  if (loop == nullptr) {
    return;
  }
  loop->stopped.store(true);
#ifdef __linux__
  uint64_t val = 1;
  ssize_t n = write(loop->stopFd, &val, sizeof(val));
  if (n != (ssize_t)sizeof(val)) {
    fprintf(stderr, "[EventLoop] StopEventLoop: write(stopFd=%d) expected %d bytes, got %d\n", loop->stopFd,
            (int)sizeof(val), (int)n);
  }
#elif defined(__APPLE__)
  char c = 0;
  ssize_t n = write(loop->stopPipe[1], &c, 1);
  if (n != 1) {
    fprintf(stderr, "[EventLoop] StopEventLoop: write(stopPipe) error (errno=%d)\n", errno);
  }
#elif defined(_WIN32)
  WakeupEventLoop(loop);
#endif
}

void ResetEventLoopStop(EventLoop *loop) {
  if (loop != nullptr) {
    loop->stopped.store(false);
  }
}

// --- FD Watching ---

int WatchFd(EventLoop *loop, int fd, uint32_t events, EventCallback cb, void *ctx) {
  if (loop == nullptr) {
    return -1;
  }

  WatchEntry *existing = FindWatcher(loop, fd);
  if (existing != nullptr) {
    existing->events = events;
    existing->callback = cb;
    existing->ctx = ctx;
  } else {
    loop->watchers.push_back({fd, events, cb, ctx});
  }

#ifdef __linux__
  struct epoll_event ev;
  ev.events = events;
  ev.data.fd = fd;
  int op = (existing != nullptr) ? EPOLL_CTL_MOD : EPOLL_CTL_ADD;
  if (epoll_ctl(loop->epollFd, op, fd, &ev) < 0) {
    if (existing == nullptr) {
      loop->watchers.pop_back();
    }
    return -1;
  }
#elif defined(__APPLE__)
  struct kevent changes[2];
  int nch = 0;
  if (events & kEventRead) {
    EV_SET(&changes[nch++], fd, EVFILT_READ, EV_ADD, 0, 0, nullptr);
  }
  if (events & kEventWrite) {
    EV_SET(&changes[nch++], fd, EVFILT_WRITE, EV_ADD, 0, 0, nullptr);
  }
  if (nch > 0 && kevent(loop->kqFd, changes, nch, nullptr, 0, nullptr) < 0) {
    if (existing == nullptr) {
      loop->watchers.pop_back();
    }
    return -1;
  }
#elif defined(_WIN32)
  (void)existing;
  // WSAPoll works directly on the fd; no registration needed
#endif

  return 0;
}

void UnwatchFd(EventLoop *loop, int fd) {
  if (loop == nullptr) {
    return;
  }

#ifdef __linux__
  epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, fd, nullptr);
#elif defined(__APPLE__)
  struct kevent changes[2];
  EV_SET(&changes[0], fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
  EV_SET(&changes[1], fd, EVFILT_WRITE, EV_DELETE, 0, 0, nullptr);
  kevent(loop->kqFd, changes, 2, nullptr, 0, nullptr);
#elif defined(_WIN32)
  // WSAPoll: no unregister needed, just remove from watchers below
#endif

  loop->watchers.erase(
    std::remove_if(loop->watchers.begin(), loop->watchers.end(), [fd](const WatchEntry &w) { return w.fd == fd; }),
    loop->watchers.end());
}

// --- Timer ---

void *AddTimer(EventLoop *loop, uint32_t delayMs, EventCallback cb, void *ctx) {
  if (loop == nullptr) {
    return nullptr;
  }

#ifdef __linux__
  int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
  if (tfd < 0) {
    return nullptr;
  }

  struct itimerspec spec;
  spec.it_value.tv_sec = delayMs / 1000;
  spec.it_value.tv_nsec = (delayMs % 1000) * 1000000L;
  spec.it_interval.tv_sec = 0;
  spec.it_interval.tv_nsec = 0;
  if (timerfd_settime(tfd, 0, &spec, nullptr) < 0) {
    close(tfd);
    return nullptr;
  }

  loop->timers.push_back({tfd, cb, ctx});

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

#elif defined(__APPLE__)
  uintptr_t timerId = loop->nextTimerId++;
  loop->timers.push_back({timerId, cb, ctx});

  struct kevent ev;
  uint64_t timeoutNs = (uint64_t)delayMs * 1000000ULL;
  EV_SET(&ev, timerId, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_NSECONDS, timeoutNs, nullptr);
  if (kevent(loop->kqFd, &ev, 1, nullptr, 0, nullptr) < 0) {
    loop->timers.pop_back();
    return nullptr;
  }

  return reinterpret_cast<void *>(static_cast<uintptr_t>(timerId));

#elif defined(_WIN32)
  uint64_t timerId = loop->nextTimerId++;
  uint64_t expireTime = GetNowMs() + delayMs;
  loop->timers.push_back({expireTime, true, timerId, cb, ctx});
  return reinterpret_cast<void *>(static_cast<uintptr_t>(timerId));
#endif
}

void DelTimer(EventLoop *loop, void *timerHandle) {
  if (loop == nullptr || timerHandle == nullptr) {
    return;
  }

#ifdef __linux__
  int tfd = static_cast<int>(reinterpret_cast<intptr_t>(timerHandle));
  epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, tfd, nullptr);
  close(tfd);
  loop->timers.remove_if([tfd](const TimerEntry &t) { return t.timerFd == tfd; });
  loop->watchers.erase(
    std::remove_if(loop->watchers.begin(), loop->watchers.end(), [tfd](const WatchEntry &w) { return w.fd == tfd; }),
    loop->watchers.end());
#elif defined(__APPLE__)
  uintptr_t timerId = reinterpret_cast<uintptr_t>(timerHandle);
  struct kevent ev;
  EV_SET(&ev, timerId, EVFILT_TIMER, EV_DELETE, 0, 0, nullptr);
  kevent(loop->kqFd, &ev, 1, nullptr, 0, nullptr);
  loop->timers.remove_if([timerId](const TimerEntry &t) { return t.timerId == timerId; });
#elif defined(_WIN32)
  uint64_t timerId = reinterpret_cast<uintptr_t>(timerHandle);
  for (auto &t : loop->timers) {
    if (t.timerId == timerId) {
      t.active = false;
      break;
    }
  }
#endif
}

// --- Query ---

bool HasWatchers(EventLoop *loop) {
  if (loop == nullptr) {
    return false;
  }
  bool result = !loop->watchers.empty() || !loop->timers.empty() || loop->hasPendingPosts;
  ELOOP_DEBUG("HasWatchers: watchers=%d timers=%d hasPendingPosts=%d -> %d", (int)loop->watchers.size(),
              (int)loop->timers.size(), (int)loop->hasPendingPosts.load(), (int)result);
  return result;
}

// --- Thread-safe Callback Posting ---

void PostCallback(EventLoop *loop, PostedCallback callback, void *ctx) {
  if (loop == nullptr) {
    return;
  }
#if DEBUG_EVENT_LOOP
  int queuedAfter = 0;
#endif
  {
    std::lock_guard<std::mutex> lock(loop->postedMutex);
    loop->postedQueue.push_back({callback, ctx});
#if DEBUG_EVENT_LOOP
    queuedAfter = (int)loop->postedQueue.size();
#endif
  }
  loop->hasPendingPosts = true;
#if DEBUG_EVENT_LOOP
#ifdef _WIN32
  ELOOP_DEBUG("PostCallback: queued cb=%p ctx=%p (queue now=%d, by tid=%lu)", (void *)callback, ctx, queuedAfter,
              (unsigned long)GetCurrentThreadId());
#else
  ELOOP_DEBUG("PostCallback: queued cb=%p ctx=%p (queue now=%d)", (void *)callback, ctx, queuedAfter);
#endif
#endif
#ifdef __linux__
  uint64_t val = 1;
  ssize_t n = write(loop->postFd, &val, sizeof(val));
  if (n != (ssize_t)sizeof(val)) {
    fprintf(stderr, "[EventLoop] PostCallback: write(postFd=%d) expected %d bytes, got %d\n", loop->postFd,
            (int)sizeof(val), (int)n);
  }
#elif defined(__APPLE__)
  char c = 0;
  ssize_t n = write(loop->postPipe[1], &c, 1);
  if (n != 1) {
    fprintf(stderr, "[EventLoop] PostCallback: write(postPipe) error (errno=%d)\n", errno);
  }
#elif defined(_WIN32)
  WakeupEventLoop(loop);
#endif
}

// --- Default singleton ---

EventLoop *GetDefaultEventLoop(void) {
  std::lock_guard<std::mutex> lock(EventLoop::defaultMutex);
  if (EventLoop::defaultInstance == nullptr) {
    EventLoop::defaultInstance = NewEventLoop();
  }
  return EventLoop::defaultInstance;
}

void SetDefaultEventLoop(EventLoop *loop) {
  std::lock_guard<std::mutex> lock(EventLoop::defaultMutex);
  EventLoop::defaultInstance = loop;
}

}  // namespace lang

// --- C API wrappers ---

lang::EventLoop *LangEventLoopNew(void) { return lang::NewEventLoop(); }

void LangEventLoopFree(lang::EventLoop *loop) { lang::FreeEventLoop(loop); }

bool LangEventLoopHasWatchers(lang::EventLoop *loop) { return lang::HasWatchers(loop); }

void LangEventLoopRun(lang::EventLoop *loop) { lang::RunEventLoop(loop); }

void LangEventLoopStop(lang::EventLoop *loop) { lang::StopEventLoop(loop); }
void LangEventLoopResetStop(lang::EventLoop *loop) { lang::ResetEventLoopStop(loop); }
void LangEventLoopPollStdin(lang::EventLoop *loop, bool allowEof) { lang::PollStdinOnce(loop, allowEof); }

// Shared CONIN$ handle so every console-input path opens the pseudo-console
// exactly once.
void *LangEventLoopGetConIn() {
#ifdef _WIN32
  static HANDLE conin = INVALID_HANDLE_VALUE;
  if (conin == INVALID_HANDLE_VALUE) {
    conin = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_EXISTING, 0, nullptr);
  }
  return conin;
#else
  return nullptr;
#endif
}

int LangEventLoopWatchFd(lang::EventLoop *loop, int fd, uint32_t events, lang::EventCallback cb, void *ctx) {
  return lang::WatchFd(loop, fd, events, cb, ctx);
}

void LangEventLoopUnwatchFd(lang::EventLoop *loop, int fd) { lang::UnwatchFd(loop, fd); }

void *LangEventLoopAddTimer(lang::EventLoop *loop, uint32_t delayMs, lang::EventCallback cb, void *ctx) {
  return lang::AddTimer(loop, delayMs, cb, ctx);
}

void LangEventLoopDelTimer(lang::EventLoop *loop, void *timerHandle) { lang::DelTimer(loop, timerHandle); }

void LangEventLoopPostCallback(lang::EventLoop *loop, lang::PostedCallback callback, void *ctx) {
  lang::PostCallback(loop, callback, ctx);
}

lang::EventLoop *LangEventLoopGetDefault(void) { return lang::GetDefaultEventLoop(); }

void LangEventLoopSetDefault(lang::EventLoop *loop) { lang::SetDefaultEventLoop(loop); }

void LangEventLoopProcessPosts(lang::EventLoop *loop) {
  if (loop == nullptr) {
    return;
  }
  lang::ProcessPostedCallbacks(loop);
}

void LangEventLoopFireExpiredTimers(lang::EventLoop *loop) {
  if (loop == nullptr) {
    return;
  }
#ifdef __linux__
  for (auto it = loop->timers.begin(); it != loop->timers.end();) {
    uint64_t expirations = 0;
    ssize_t n = read(it->timerFd, &expirations, sizeof(expirations));
    if (n == sizeof(expirations) && expirations > 0) {
      if (it->callback != nullptr) {
        it->callback(it->ctx, it->timerFd, 0);
      }
      epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, it->timerFd, nullptr);
      close(it->timerFd);
      int fd = it->timerFd;
      loop->watchers.erase(std::remove_if(loop->watchers.begin(), loop->watchers.end(),
                                          [fd](const lang::WatchEntry &w) { return w.fd == fd; }),
                           loop->watchers.end());
      it = loop->timers.erase(it);
    } else {
      ++it;
    }
  }
#elif defined(__APPLE__)
  struct kevent events[64];
  struct timespec zero = {0, 0};
  int n = kevent(loop->kqFd, nullptr, 0, events, 64, &zero);
  for (int i = 0; i < n; ++i) {
    if (events[i].filter == EVFILT_TIMER) {
      uintptr_t ident = events[i].ident;
      lang::TimerEntry *timer = lang::FindTimerById(loop, ident);
      if (timer != nullptr) {
        if (timer->callback != nullptr) {
          timer->callback(timer->ctx, (int)ident, 0);
        }
        loop->timers.remove_if([ident](const lang::TimerEntry &t) { return t.timerId == ident; });
      }
    }
  }
#elif defined(_WIN32)
  LARGE_INTEGER freq, cnt;
  QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&cnt);
  uint64_t now = (uint64_t)(cnt.QuadPart * 1000ULL / freq.QuadPart);
  for (auto it = loop->timers.begin(); it != loop->timers.end();) {
    if (!it->active) {
      it = loop->timers.erase(it);
      continue;
    }
    if (it->expireTimeMs <= now) {
      if (it->callback != nullptr) {
        it->callback(it->ctx, 0, 0);
      }
      it = loop->timers.erase(it);
      continue;
    }
    ++it;
  }
#endif
}

std::string lang::DumpEventLoopState(lang::EventLoop *loop) {
  if (loop == nullptr) {
    return "  (no event loop)\n";
  }
  std::string out;
  out += "  Watchers: " + std::to_string(loop->watchers.size()) + "\n";
  for (size_t i = 0; i < loop->watchers.size(); ++i) {
    const auto &w = loop->watchers[i];
    char buf[128];
    std::snprintf(buf, sizeof(buf), "    [%zu] fd=%d events=0x%x\n", i, w.fd, w.events);
    out += buf;
  }
  size_t postedCount = 0;
  {
    std::lock_guard<std::mutex> lock(loop->postedMutex);
    postedCount = loop->postedQueue.size();
  }
  out += "  Timers: " + std::to_string(loop->timers.size()) + "\n";
  out += "  Posted callbacks pending: " + std::to_string(postedCount) + "\n";
  return out;
}

