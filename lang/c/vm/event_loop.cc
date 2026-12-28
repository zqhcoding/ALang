#include "event_loop.h"
#include "common/logger.h"
#include "crash_dump.h"

#include <stdio.h>
#include <errno.h>
#ifndef _WIN32
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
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
#include <timeapi.h>
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winmm.lib")
#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#endif

// The Windows scheduler's default tick is ~15.6ms and every blocking wait
// (WSAPoll timeouts included) rounds to it, so sub-16ms event-loop timers
// fire one to two ticks late. Raise the resolution to 1ms for the loop's
// lifetime - the same trade Chrome and ffmpeg make - and let the OS restore
// it when the guard unwinds (timeBeginPeriod nests by process-wide count).
struct TimerResolutionGuard {
  TimerResolutionGuard() { timeBeginPeriod(1); }
  ~TimerResolutionGuard() { timeEndPeriod(1); }
  TimerResolutionGuard(const TimerResolutionGuard &) = delete;
  TimerResolutionGuard &operator=(const TimerResolutionGuard &) = delete;
};
#ifndef STDERR_FILENO
#define STDERR_FILENO 2
#endif
#endif
#include <atomic>
#include <vector>
#include <list>
#include <mutex>
#include <unordered_set>
#include <condition_variable>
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

// Atomic count of non-fd activity sources registered on the loop (native
// watcher threads, e.g. the fs file notification). File-scope so the
// extern "C" API below and lang::HasWatchers share one counter.
static std::atomic<int> gActivitySources{0};

namespace lang {

// Window-resize poll bridge (Windows), set via SetWindowResizePollBridge when
// a module registers a resize hook. Null in event_loop-only builds (C++ unit
// tests): the loop then never polls for resize records, matching the no-VM
// context those tests run in.
static bool (*gWindowResizePollQuery)() = nullptr;
static void (*gWindowResizePollFn)() = nullptr;

void SetWindowResizePollBridge(bool (*query)(), void (*poll)()) {
  gWindowResizePollQuery = query;
  gWindowResizePollFn = poll;
}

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
  // Monotonic identity of this timer. timerfds are closed on teardown and
  // their fd numbers are handed out again by later AddTimer calls, so the
  // raw fd number cannot identify an entry across generations: a late or
  // racing DelTimer holding a recycled number would otherwise match - and
  // destroy - an unrelated newer timer (its waiter then parks forever).
  // Every handle comparison and epoll event binding goes through timerId.
  uint64_t timerId{0};
#elif defined(__APPLE__)
  uintptr_t timerId;
#elif defined(_WIN32)
  uint64_t expireTimeMs{0};
  bool active{false};
  uint64_t timerId{0};
#endif
  // Wall offset (steady clock ms) when this timer is due. One-shot timers
  // fire once; if the deadline is long past and the event was never
  // dispatched, the wakeup is lost. Read by the watchdog thread via
  // HasStaleTimer, hence guarded by EventLoop::timersMutex.
  uint64_t deadlineMs{0};
  EventCallback callback;
  void *ctx;
  // Set under timersMutex by DelTimer when the entry already moved to
  // `firing` (drained for dispatch, not yet invoked): the dispatcher skips
  // it. An entry popped from `firing` is mid-invoke and covered by the
  // dispatch guard instead.
  bool cancelled{false};
};

struct VirtualTimerEntry {
  uint64_t timerId{0};
  uint64_t deadlineMs{0};
  uint64_t seq{0};
  EventCallback callback{nullptr};
  void *ctx{nullptr};
  bool cancelled{false};
};

struct EventLoop {
  std::atomic<bool> virtualMode{false};
  std::atomic<uint64_t> virtualNowMs{0};
  uint64_t virtualSeq{0};
  uint64_t virtualRequestSeq{0};
  uint64_t virtualDoneSeq{0};
  std::vector<VirtualTimerEntry> virtualTimers;
  std::list<VirtualTimerEntry> virtualFiring;
  std::mutex virtualCvMutex;
  std::condition_variable virtualCv;
#ifdef __linux__
  int epollFd{-1};
  int stopFd{-1};
  int postFd{-1};
  // Atomic: AddTimer runs on worker threads (channelSelect poll timers),
  // and a lost increment would hand two timers the same identity - the
  // second registration would then be indistinguishable from the first.
  std::atomic<uint64_t> nextTimerId{256};
#elif defined(__APPLE__)
  int kqFd{-1};
  int stopPipe[2]{-1, -1};
  int postPipe[2]{-1, -1};
  // Atomic: AddTimer runs on worker threads (coroutine sleep timers), and a
  // lost increment produces a duplicate kqueue ident - the second EV_ADD
  // replaces the first timer's registration, so one sleeper never wakes.
  std::atomic<uintptr_t> nextTimerId{256};
  // Cancel-versus-delivery registry for one-shot timers (guarded by
  // timersMutex). A one-shot EVFILT_TIMER deletes its kernel filter when it
  // fires, so a DelTimer that erases a still-listed entry whose EV_DELETE
  // answered ENOENT has an already-queued event that kqueue can never
  // retract. The ident is recorded here at the erase site and consumed by
  // whichever harvest site next finds a timer event with no entry: the
  // expected orphan is dropped with a debug line, while an unrecorded
  // orphan keeps the loud error (that shape means the entry vanished with
  // no cancel path owning the race - a real bookkeeping failure).
  std::unordered_set<uintptr_t> expectedOrphans;
#elif defined(_WIN32)
  SOCKET wakeupFd{INVALID_SOCKET};
  struct sockaddr_in wakeupAddr;
  std::atomic<uint64_t> nextTimerId{256};
#endif
  std::atomic<bool> running{false};
  std::atomic<bool> stopped{false};
  std::atomic<bool> hasPendingPosts{false};
  // (Windows) Set by the VM when its dedicated pipe-reader thread takes over
  // fd 0 (SetStdinPipeExternal): PollStdinOnce must then not PeekNamedPipe the
  // pipe - a pseudo-console input pipe blocks the call while the conhost
  // parser is mid-conversion - and only reports pending CONIN$ records.
  // Bare-loop consumers (no reader thread) keep the direct pipe poll.
  std::atomic<bool> stdinPipeExternal{false};

  std::vector<WatchEntry> watchers;
  std::vector<PostedCallbackEntry> postedQueue;
  std::mutex postedMutex;
  // Guards the timers list and the `firing` staging list: mutated on the VM
  // thread and by worker threads (AddTimer/DelTimer from native calls), read
  // by the watchdog thread (HasStaleTimer / DumpEventLoopState). Uncontended
  // on the hot path. Never held while invoking a timer callback (callbacks
  // re-enter timer APIs); DispatchFiringTimers pops under the lock and
  // invokes outside it.
  std::mutex timersMutex;
  std::list<TimerEntry> timers;
  // Due entries drained out of `timers` and awaiting (or mid-) invocation.
  // Entries live here between the drain and their callback: DelTimer cannot
  // remove them anymore (the kernel event already fired), so it marks them
  // cancelled instead; the dispatcher skips cancelled entries.
  std::list<TimerEntry> firing;
  // Guards `watchers`: mutated by the loop thread (WatchFd, dispatch
  // lookups) AND by worker threads (UnwatchFd from native closes - the
  // vector itself would tear otherwise).
  std::mutex watchersMutex;
  // Cross-thread callback lifetime: a callback may run on a dispatching
  // thread with its ctx while another thread cancels the registration and
  // frees that ctx (UnwatchFd / DelTimer + module-side free). Every dispatch
  // registers its thread here (nesting counted); the cancel side waits until
  // no OTHER thread is mid-dispatch before returning. Dispatching is NOT
  // single-threaded: besides the main loop, worker threads run nested
  // event-loop pumps (RunCoroUntilDone assist paths), so independent
  // concurrent dispatches must all be tracked - a single depth counter would
  // misattribute one thread's dispatch to another and let a same-thread
  // fast path skip the wait entirely (observed as a freed-ctx invoke).
  //
  // `waitingInCancel` breaks the ABBA cycle two concurrent dispatches of the
  // SAME level-triggered entry otherwise hit (both dispatched callbacks call
  // UnwatchFd on their own registration and each would wait for the other's
  // dispatch to end): a dispatch that is itself blocked in WaitForDispatchIdle
  // is ignored by other waiters' predicates. The exclusivity this trades away
  // is only sound for cancellers that do not touch the cancelled ctx again -
  // in-loop callbacks cancel their own watcher (ctx is the immortal VM) or
  // hold a reference (module contexts are refcounted); plain-thread
  // cancellers (the socket close path) still wait out every real in-flight
  // invoke.
  struct DispatchThreadEntry {
    std::thread::id id;
    int depth;
    bool waitingInCancel;
  };
  std::mutex dispatchMutex;
  std::condition_variable dispatchCv;
  std::vector<DispatchThreadEntry> dispatchThreads;

  static EventLoop *defaultInstance;
  static std::mutex defaultMutex;
};

EventLoop *EventLoop::defaultInstance = nullptr;
std::mutex EventLoop::defaultMutex;

static int ELDLoopedPostedCount(EventLoop *loop) {
  std::lock_guard<std::mutex> lock(loop->postedMutex);
  return (int)loop->postedQueue.size();
}

// Steady-clock milliseconds, shared by timer deadline bookkeeping and the
// watchdog's staleness math (single clock source so comparisons are exact).
static uint64_t NowMsSteady(void) {
  return static_cast<uint64_t>(
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// --- Internal helpers ---

static WatchEntry *FindWatcher(EventLoop *loop, int fd) {
  for (auto &w : loop->watchers) {
    if (w.fd == fd) {
      return &w;
    }
  }
  return nullptr;
}
// (Callers must hold watchersMutex. Timer lookups are inlined at their
// locked call sites - the drains splice by identity while iterating.)

// --- Cross-thread callback lifetime (see EventLoop::dispatchMutex) ---

// Crash forensics: the timer entry currently mid-invoke in
// DispatchFiringTimers (ctx + callback), published before the call and
// cleared after. Only read by the crash dump path; the pair of stores is
// negligible on the dispatch path and the data is stale-but-diagnostic if a
// crash happens elsewhere.
static std::atomic<void *> gDispatchingTimerCtx{nullptr};
static std::atomic<void *> gDispatchingTimerCb{nullptr};
static std::atomic<uint64_t> gDispatchingTimerId{0};
static std::atomic<uint64_t> gDispatchingTimerDeadline{0};

// Event ring for the same crash path: last N timer/watcher lifecycle events
// (unconditional stores, no locks - diagnostic only).
struct EvRingRec {
  uint64_t tag;  // 1=AddTimer 2=DelTimer 3=Pop 4=WatchFd 5=UnwatchFd
  uint64_t a;    // id / fd
  uint64_t b;    // delayMs / 0 / ctx
  uint64_t c;    // ctx / 0 / cancelled
};
static EvRingRec gEvRing[1024];
static std::atomic<uint64_t> gEvRingIdx{0};
static void EvRingPush(uint64_t tag, uint64_t a, uint64_t b, uint64_t c) {
  uint64_t i = gEvRingIdx.fetch_add(1, std::memory_order_relaxed) & 1023;
  gEvRing[i].tag = tag;
  gEvRing[i].a = a;
  gEvRing[i].b = b;
  gEvRing[i].c = c;
}

// RAII dispatch tracker: registers the dispatching thread for the duration
// of a callback invocation. Nested invocations on the same thread (a
// callback pumping the loop) deepen that thread's count; independent
// dispatches on other threads register separately.
class LoopDispatchGuard {
 public:
  explicit LoopDispatchGuard(EventLoop *loop) : loop_(loop) {
    const auto self = std::this_thread::get_id();
    std::lock_guard<std::mutex> lock(loop_->dispatchMutex);
    for (auto &e : loop_->dispatchThreads) {
      if (e.id == self) {
        ++e.depth;
        return;
      }
    }
    loop_->dispatchThreads.push_back({self, 1, false});
  }
  ~LoopDispatchGuard() {
    {
      const auto self = std::this_thread::get_id();
      std::lock_guard<std::mutex> lock(loop_->dispatchMutex);
      for (size_t i = 0; i < loop_->dispatchThreads.size(); ++i) {
        if (loop_->dispatchThreads[i].id == self) {
          if (--loop_->dispatchThreads[i].depth == 0) {
            loop_->dispatchThreads[i] = loop_->dispatchThreads.back();
            loop_->dispatchThreads.pop_back();
          }
          break;
        }
      }
    }
    loop_->dispatchCv.notify_all();
  }
  LoopDispatchGuard(const LoopDispatchGuard &) = delete;
  LoopDispatchGuard &operator=(const LoopDispatchGuard &) = delete;

 private:
  EventLoop *loop_;
};

// Called by the cancel side (UnwatchFd / DelTimer) after removing its
// registration: waits until no OTHER thread is mid-dispatch, so an in-flight
// callback that already resolved the now-removed entry has returned and the
// caller may free the callback context. The calling thread's own dispatch
// (a re-entrant cancel from inside a callback) does not block it - a thread
// cannot race its own sequential dispatch.
//
// Other dispatches that are THEMSELVES blocked in WaitForDispatchIdle are
// ignored: two threads that dispatched the same level-triggered entry
// concurrently both end up here from inside their callbacks, and each
// waiting for the other would deadlock. Marking this thread's dispatch entry
// before waiting (and re-notifying) lets the counterpart's predicate pass so
// both callbacks complete. See EventLoop::dispatchThreads for the safety
// argument of ignoring waiting cancellers.
static void WaitForDispatchIdle(EventLoop *loop) {
  const auto self = std::this_thread::get_id();
  std::unique_lock<std::mutex> lock(loop->dispatchMutex);
  bool marked = false;
  for (auto &e : loop->dispatchThreads) {
    if (e.id == self) {
      e.waitingInCancel = true;
      marked = true;
      break;
    }
  }
  if (marked) {
    // Counterparts may already be parked on the old predicate state.
    loop->dispatchCv.notify_all();
  }
  loop->dispatchCv.wait(lock, [loop, &self] {
    for (auto &e : loop->dispatchThreads) {
      if (e.id != self && !e.waitingInCancel) {
        return false;
      }
    }
    return true;
  });
  if (marked) {
    for (auto &e : loop->dispatchThreads) {
      if (e.id == self) {
        e.waitingInCancel = false;
        break;
      }
    }
    // A counterpart blocked on this entry's in-dispatch state may now pass.
    loop->dispatchCv.notify_all();
  }
}

// Invoke the drained entries in `firing`, one at a time, each under the
// dispatch guard. Entries marked cancelled by a concurrent DelTimer are
// skipped (the kernel event already fired, but the callback must not touch a
// context its owner is freeing). Linux timerfds (and their epoll
// registrations) are released here, after the invoke-or-skip decision.
//
// The guard is raised BEFORE the pop: between leaving `firing` and entering
// the invoke, an entry is in no list, so a concurrent DelTimer finds nothing
// to cancel and relies entirely on the dispatch wait - without the guard
// already held, that wait would observe depth==0 and let the caller free the
// context while the invoke is about to start.
static void DispatchFiringTimers(EventLoop *loop) {
  for (;;) {
    TimerEntry entry;
    bool invoke = false;
    {
      // Guard first (covers the pop window), timersMutex only for the pop
      // itself - the callback below re-enters timer APIs and must not run
      // under the list lock.
      LoopDispatchGuard guard(loop);
      {
        std::lock_guard<std::mutex> lock(loop->timersMutex);
        if (loop->firing.empty()) {
          return;
        }
        entry = std::move(loop->firing.front());
        loop->firing.pop_front();
        invoke = !entry.cancelled && entry.callback != nullptr;
      }
      if (invoke) {
        gDispatchingTimerCtx.store(entry.ctx, std::memory_order_relaxed);
        gDispatchingTimerCb.store((void *)entry.callback, std::memory_order_relaxed);
        gDispatchingTimerId.store(static_cast<uint64_t>(entry.timerId), std::memory_order_relaxed);
        gDispatchingTimerDeadline.store(entry.deadlineMs, std::memory_order_relaxed);
        EvRingPush(3, static_cast<uint64_t>(entry.timerId), reinterpret_cast<uint64_t>(entry.ctx),
                   entry.cancelled ? 1 : 0);
#ifdef __linux__
        entry.callback(entry.ctx, entry.timerFd, 0);
#else
        entry.callback(entry.ctx, static_cast<int>(entry.timerId), 0);
#endif
        gDispatchingTimerCb.store(nullptr, std::memory_order_relaxed);
        gDispatchingTimerCtx.store(nullptr, std::memory_order_relaxed);
      }
    }
#ifdef __linux__
    // Single release point for the drained timerfd: the entry left `timers`
    // at drain time and DelTimer never saw it, so the fd is still registered
    // in epoll and open. Closed identically for skipped entries. Timer fds
    // are never WatchEntry members (AddTimer registers them only with epoll),
    // so no watchers bookkeeping is needed here - the watcher path can never
    // double-dispatch a timer callback behind this drain.
    epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, entry.timerFd, nullptr);
    close(entry.timerFd);
#endif
  }
}

// Drains the posted-callback queue after consuming the wake token (platform
// channel above). Returns the number of callbacks invoked: on Windows the
// poll-loop caller must distinguish a wakeup that actually delivered posted
// callbacks (hand control back to the scheduler) from an empty-queue
// registration wake (WatchFd/UnwatchFd send their datagram with nothing
// posted; stopping there would end the single pass before the newly
// registered fd's own event ever arrives). The stale token from a pre-entry
// registration wake is harmless with this distinction: the first poll
// returns on it, the empty drain does not stop the pass, and the next
// iteration's rebuilt poll array carries the new watcher. The token must
// NOT be drained at loop entry instead - the wake socket carries post tokens
// too (PostCallback sends one), and a pre-entry post must survive to the
// first poll so the pass delivers it together with the due timers.
static size_t ProcessPostedCallbacks(EventLoop *loop) {
#ifdef __linux__
  uint64_t val;
  ssize_t n = read(loop->postFd, &val, sizeof(val));
  if (n != (ssize_t)sizeof(val)) {
    if (errno != EAGAIN) {
      LOG_E << "ProcessPostedCallbacks: read(postFd=" << loop->postFd << ") expected " << sizeof(val) << " bytes, got "
            << n << " (errno=" << errno << ")";
    }
  }
#elif defined(__APPLE__)
  char buf[64];
  ssize_t n = read(loop->postPipe[0], buf, sizeof(buf));
  if (n < 0 && errno != EAGAIN) {
    LOG_E << "ProcessPostedCallbacks: read(postPipe) error (errno=" << errno << ")";
  }
#elif defined(_WIN32)
  char buf[64];
  sockaddr_storage fromAddr;
  socklen_t fromLen = sizeof(fromAddr);
  int rr = recvfrom(loop->wakeupFd, buf, sizeof(buf), 0, (sockaddr *)&fromAddr, &fromLen);
  LOG_D << "ProcessPostedCallbacks: recvfrom wakeupFd returned " << rr
        << " err=" << ((rr < 0) ? (int)WSAGetLastError() : 0);
#endif

  std::vector<PostedCallbackEntry> localQueue;
  {
    std::lock_guard<std::mutex> lock(loop->postedMutex);
    localQueue.swap(loop->postedQueue);
  }
  loop->hasPendingPosts = false;
  LOG_D << "ProcessPostedCallbacks: draining " << (int)localQueue.size()
        << " posted callback(s); pending=" << ELDLoopedPostedCount(loop);
  for (auto &entry : localQueue) {
    if (entry.callback != nullptr) {
      LOG_D << "  -> invoke cb=" << (void *)entry.callback << " ctx=" << entry.ctx;
      LoopDispatchGuard guard(loop);
      entry.callback(entry.ctx);
    }
  }
  return localQueue.size();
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
  LOG_V << "WakeupEventLoop: sendto wakeupFd returned " << sr << " err=" << ((sr < 0) ? (int)WSAGetLastError() : 0);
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

  struct epoll_event ev{};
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

  // Detach the loop from the default slot before it dies: a VM installs its
  // loop as the default and frees it at teardown, so a dangling default
  // pointer would hand freed memory to GetDefaultEventLoop (lazy-create
  // skips a non-null slot) and to the crash forensics' PeekDefaultEventLoop -
  // the dump that names a memory bug then crashes on the freed loop itself
  // and masks the original signal.
  {
    std::lock_guard<std::mutex> lock(EventLoop::defaultMutex);
    if (EventLoop::defaultInstance == loop) {
      EventLoop::defaultInstance = nullptr;
    }
  }

#ifdef __linux__
  {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    for (auto &t : loop->timers) {
      epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, t.timerFd, nullptr);
      close(t.timerFd);
    }
    // Drained-but-undispatched entries still own their timerfds.
    for (auto &t : loop->firing) {
      epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, t.timerFd, nullptr);
      close(t.timerFd);
    }
  }
  {
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    for (auto &w : loop->watchers) {
      epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, w.fd, nullptr);
    }
  }
  close(loop->stopFd);
  close(loop->postFd);
  close(loop->epollFd);
#elif defined(__APPLE__)
  {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    for (auto &t : loop->timers) {
      struct kevent ev;
      EV_SET(&ev, t.timerId, EVFILT_TIMER, EV_DELETE, 0, 0, nullptr);
      kevent(loop->kqFd, &ev, 1, nullptr, 0, nullptr);
    }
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

#ifdef __APPLE__
// Insurance cap for the expected-orphan registry: records pair 1:1 with
// queued one-shot events and stay tiny under any real churn, so reaching
// this size means the pairing broke and later harvests must keep failing
// loudly instead of silently absorbing the accumulation.
static constexpr size_t kExpectedOrphanCap = 4096;
#endif

// Fire timers whose deadline has passed, from inside a RunEventLoop pass.
// Returns the number of callbacks delivered. Called when a bounded poll
// returns zero events: the scheduler's own recovery sweep only runs AFTER
// this loop returns, so a pass that never exits (lost scheduler kick, one-shot
// delivery dropped) would otherwise spin forever with overdue entries while
// every waiter stays parked. Linux/macOS bodies drain already-fired events and
// additionally fire list entries past their deadline whose kernel delivery was
// lost; the deadline path cancels the kernel filter first so a late event
// cannot double-dispatch after the entry is gone.
//
// Drained entries move timers -> firing under timersMutex and are invoked by
// DispatchFiringTimers outside it (callbacks may re-enter timer APIs). An
// entry sitting in `firing` can no longer be removed by DelTimer - it marks
// it cancelled instead, and the dispatcher skips it.
static int FireExpiredTimersInLoop(EventLoop *loop) {
  if (loop == nullptr) {
    return 0;
  }
  size_t fired = 0;
  uint64_t now = NowMsSteady();
#ifdef __linux__
  {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    for (auto it = loop->timers.begin(); it != loop->timers.end();) {
      uint64_t expirations = 0;
      ssize_t n = read(it->timerFd, &expirations, sizeof(expirations));
      if ((n == sizeof(expirations) && expirations > 0) || it->deadlineMs <= now) {
        loop->firing.splice(loop->firing.end(), loop->timers, it++);
        ++fired;
      } else {
        ++it;
      }
    }
  }
#elif defined(__APPLE__)
  struct kevent events[64];
  struct timespec zero = {0, 0};
  int n = kevent(loop->kqFd, nullptr, 0, events, 64, &zero);
  {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    for (int i = 0; i < n; ++i) {
      if (events[i].filter != EVFILT_TIMER) {
        continue;
      }
      uintptr_t ident = events[i].ident;
      bool found = false;
      for (auto it = loop->timers.begin(); it != loop->timers.end(); ++it) {
        if (it->timerId == ident) {
          loop->firing.splice(loop->firing.end(), loop->timers, it);
          ++fired;
          found = true;
          break;
        }
      }
      if (!found) {
        // A fired one-shot whose entry was cancelled before this harvest
        // (EV_DELETE answered ENOENT at the cancel site, event already
        // queued): expected, the waiter was woken by its completion path.
        // Never silently consume the pairing record - it is one event.
        if (loop->expectedOrphans.erase(ident) > 0) {
          LOG_D << "FireExpiredTimers: EVFILT_TIMER ident=" << (unsigned long long)ident
                << " was a cancelled one-shot - orphan event dropped";
        } else {
          // No entry and no cancel record: the waiter can never be resumed
          // (one-shot timers do not re-fire); never silent.
          LOG_E << "FireExpiredTimers: EVFILT_TIMER ident=" << (unsigned long long)ident
                << " has no TimerEntry: one-shot wakeup LOST (timer bookkeeping bug)";
        }
      }
    }
    // Deadline fallback: entries overdue with no retrievable kernel event
    // (delivery dropped). Cancel the filter first -- a queued event behind
    // the deletion would otherwise report "no TimerEntry" after the wake.
    // The deletion cannot retract an event the kernel already enqueued
    // (ENOENT: the one-shot auto-deleted at delivery), and this dispatch
    // removes the entry, so that queued event is recorded as an expected
    // orphan for whichever harvest site meets it next.
    for (auto it = loop->timers.begin(); it != loop->timers.end();) {
      if (it->deadlineMs <= now) {
        struct kevent del;
        EV_SET(&del, it->timerId, EVFILT_TIMER, EV_DELETE, 0, 0, nullptr);
        if (kevent(loop->kqFd, &del, 1, nullptr, 0, nullptr) < 0 && errno == ENOENT &&
            loop->expectedOrphans.size() < kExpectedOrphanCap) {
          loop->expectedOrphans.insert(it->timerId);
        }
        loop->firing.splice(loop->firing.end(), loop->timers, it++);
        ++fired;
      } else {
        ++it;
      }
    }
  }
#elif defined(_WIN32)
  {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    for (auto it = loop->timers.begin(); it != loop->timers.end();) {
      if (!it->active) {
        it = loop->timers.erase(it);
        continue;
      }
      if (it->expireTimeMs <= now) {
        loop->firing.splice(loop->firing.end(), loop->timers, it++);
        ++fired;
        continue;
      }
      ++it;
    }
  }
#endif
  DispatchFiringTimers(loop);
  return static_cast<int>(fired);
}

// --- Virtual-clock timer support (verification mode) ---

static constexpr uint64_t kVirtualTimerTag = 1ULL << 62;

static bool IsVirtualTimerHandle(void *handle) { return (reinterpret_cast<uintptr_t>(handle) & kVirtualTimerTag) != 0; }

void SetEventLoopVirtual(EventLoop *loop, bool enabled) {
  if (loop == nullptr) {
    return;
  }
  loop->virtualMode.store(enabled, std::memory_order_release);
}

static void WaitVirtualPump(EventLoop *loop, uint64_t target, bool wait) {
  if (loop == nullptr || !wait) {
    return;
  }
  std::unique_lock<std::mutex> lock(loop->virtualCvMutex);
  loop->virtualCv.wait_for(lock, std::chrono::milliseconds(2000),
                           [loop, target] { return loop->virtualDoneSeq >= target; });
}

void AdvanceEventLoopVirtualTime(EventLoop *loop, uint64_t deltaMs) {
  if (loop == nullptr) {
    return;
  }
  loop->virtualNowMs.fetch_add(deltaMs, std::memory_order_acq_rel);
  uint64_t target = 0;
  bool running = loop->running.load(std::memory_order_acquire);
  {
    std::lock_guard<std::mutex> lock(loop->virtualCvMutex);
    if (running) {
      target = ++loop->virtualRequestSeq;
    }
  }
  loop->virtualCv.notify_all();
  WaitVirtualPump(loop, target, running);
}

void PumpEventLoopVirtual(EventLoop *loop) {
  if (loop == nullptr) {
    return;
  }
  uint64_t target = 0;
  bool running = loop->running.load(std::memory_order_acquire);
  {
    std::lock_guard<std::mutex> lock(loop->virtualCvMutex);
    if (running) {
      target = ++loop->virtualRequestSeq;
    }
  }
  loop->virtualCv.notify_all();
  WaitVirtualPump(loop, target, running);
}

uint64_t EventLoopVirtualNowMs(EventLoop *loop) {
  if (loop == nullptr) {
    return 0;
  }
  return loop->virtualNowMs.load(std::memory_order_acquire);
}

static int FireVirtualTimers(EventLoop *loop) {
  const uint64_t now = loop->virtualNowMs.load(std::memory_order_acquire);
  {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    if (loop->virtualTimers.empty()) {
      return 0;
    }
    std::sort(loop->virtualTimers.begin(), loop->virtualTimers.end(),
              [](const VirtualTimerEntry &a, const VirtualTimerEntry &b) {
                if (a.deadlineMs != b.deadlineMs) {
                  return a.deadlineMs < b.deadlineMs;
                }
                return a.seq < b.seq;
              });
    size_t due = 0;
    while (due < loop->virtualTimers.size() && loop->virtualTimers[due].deadlineMs <= now) {
      ++due;
    }
    for (size_t i = 0; i < due; ++i) {
      loop->virtualFiring.push_back(loop->virtualTimers[i]);
    }
    if (due > 0) {
      loop->virtualTimers.erase(loop->virtualTimers.begin(), loop->virtualTimers.begin() + static_cast<long>(due));
    }
  }
  int fired = 0;
  for (;;) {
    VirtualTimerEntry entry;
    bool invoke = false;
    {
      LoopDispatchGuard guard(loop);
      {
        std::lock_guard<std::mutex> lock(loop->timersMutex);
        if (loop->virtualFiring.empty()) {
          return fired;
        }
        entry = loop->virtualFiring.front();
        loop->virtualFiring.pop_front();
        invoke = !entry.cancelled && entry.callback != nullptr;
      }
      if (invoke) {
        gDispatchingTimerCtx.store(entry.ctx, std::memory_order_relaxed);
        gDispatchingTimerCb.store((void *)entry.callback, std::memory_order_relaxed);
        gDispatchingTimerId.store(entry.timerId, std::memory_order_relaxed);
        gDispatchingTimerDeadline.store(entry.deadlineMs, std::memory_order_relaxed);
        entry.callback(entry.ctx, static_cast<int>(entry.timerId), 0);
        gDispatchingTimerCb.store(nullptr, std::memory_order_relaxed);
        gDispatchingTimerCtx.store(nullptr, std::memory_order_relaxed);
        ++fired;
      }
    }
  }
}

void RunEventLoop(EventLoop *loop) {
  if (loop == nullptr) {
    return;
  }
#ifdef _WIN32
  // Covers every exit path of the loop; the OS reference-counts the raised
  // resolution across nested RunEventLoop calls.
  TimerResolutionGuard timerResolutionGuard;
#endif
  if (loop->virtualMode.load(std::memory_order_acquire)) {
    loop->running.store(true);
    loop->stopped.store(false);
    while (!loop->stopped.load()) {
      ProcessPostedCallbacks(loop);
      if (FireVirtualTimers(loop) > 0) {
        loop->stopped.store(true);
      }
#ifdef _WIN32
      PollStdinOnce(loop);
      std::vector<WSAPOLLFD> pollfds;
      {
        std::lock_guard<std::mutex> wlock(loop->watchersMutex);
        pollfds.reserve(loop->watchers.size());
        for (const auto &w : loop->watchers) {
          if (w.fd == STDIN_FILENO) {
            continue;
          }
          WSAPOLLFD p{};
          p.fd = static_cast<SOCKET>(static_cast<intptr_t>(w.fd));
          if (w.events & kEventRead) {
            p.events |= POLLIN;
          }
          if (w.events & kEventWrite) {
            p.events |= POLLOUT;
          }
          pollfds.push_back(p);
        }
      }
      if (!pollfds.empty()) {
        WSAPoll(pollfds.data(), static_cast<ULONG>(pollfds.size()), 0);
      }
#else
      std::vector<pollfd> pollfds;
      std::vector<WatchEntry> snapshot;
      {
        std::lock_guard<std::mutex> wlock(loop->watchersMutex);
        snapshot = loop->watchers;
        pollfds.reserve(snapshot.size());
        for (const auto &w : snapshot) {
          pollfd p{};
          p.fd = w.fd;
          if (w.events & kEventRead) {
            p.events |= POLLIN;
          }
          if (w.events & kEventWrite) {
            p.events |= POLLOUT;
          }
          pollfds.push_back(p);
        }
      }
      if (!pollfds.empty()) {
        poll(pollfds.data(), pollfds.size(), 0);
      }
      for (size_t i = 0; i < pollfds.size(); ++i) {
        if (pollfds[i].revents == 0) {
          continue;
        }
        uint32_t ev = 0;
        if (pollfds[i].revents & POLLIN) {
          ev |= kEventRead;
        }
        if (pollfds[i].revents & POLLOUT) {
          ev |= kEventWrite;
        }
        if (pollfds[i].revents & (POLLERR | POLLHUP)) {
          ev |= kEventError;
        }
        EventCallback cb = nullptr;
        void *ctx = nullptr;
        {
          std::lock_guard<std::mutex> wlock(loop->watchersMutex);
          WatchEntry *w = FindWatcher(loop, snapshot[i].fd);
          if (w != nullptr && w->callback != nullptr) {
            cb = w->callback;
            ctx = w->ctx;
          }
        }
        if (cb != nullptr) {
          LoopDispatchGuard guard(loop);
          cb(ctx, snapshot[i].fd, ev);
        }
      }
#endif
      {
        std::lock_guard<std::mutex> lock(loop->virtualCvMutex);
        loop->virtualDoneSeq = loop->virtualRequestSeq;
      }
      loop->virtualCv.notify_all();
      if (loop->stopped.load()) {
        break;
      }
      std::unique_lock<std::mutex> lk(loop->virtualCvMutex);
      loop->virtualCv.wait_for(lk, std::chrono::milliseconds(1));
    }
    loop->running.store(false);
    return;
  }
  loop->running.store(true);
  loop->stopped.store(false);
  size_t initialWatchers = 0;
  size_t initialTimers = 0;
  {
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    initialWatchers = loop->watchers.size();
  }
  {
    std::lock_guard<std::mutex> tlock(loop->timersMutex);
    initialTimers = loop->timers.size();
  }
  LOG_D << "RunEventLoop: enter (stopped reset, watchers=" << (int)initialWatchers << " timers=" << (int)initialTimers
        << " pending=" << ELDLoopedPostedCount(loop) << ")";

#ifdef __linux__
  uint64_t stale;
  ssize_t sr = read(loop->stopFd, &stale, sizeof(stale));
  if (sr < 0 && errno != EAGAIN) {
    LOG_E << "RunEventLoop: drain(stopFd): " << strerror(errno);
  }

  while (!loop->stopped.load()) {
    struct epoll_event events[64];
    // Bounded wait: a silently dropped one-shot timer delivery must not
    // block the loop forever; the in-loop FireExpiredTimers sweep below
    // recovers such timers within one wake period.
    int nfds = epoll_wait(loop->epollFd, events, 64, 250);
    if (nfds < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    if (nfds == 0 && FireExpiredTimersInLoop(loop) > 0) {
      // Idle wake period delivered a lost one-shot: hand control back to the
      // scheduler so it re-evaluates the newly runnable coroutines.
      loop->stopped.store(true);
      continue;
    }

    for (int i = 0; i < nfds; ++i) {
      // Timer events carry the registration's monotonic timerId tagged with
      // the high bit (see AddTimer). Matching by identity - not by the raw
      // fd in data.fd - keeps a stale batch event for a closed registration
      // from binding to, or evicting, a later timer that reused the fd
      // number. A not-found identity means the entry was cancelled between
      // the epoll_wait capture and this dispatch: the waiter's teardown
      // already ran, so the event is dropped deliberately.
      if ((events[i].data.u64 & (1ULL << 63)) != 0) {
        const uint64_t timerId = events[i].data.u64 & ~(1ULL << 63);
        int timerFdCopy = -1;
        {
          std::lock_guard<std::mutex> lock(loop->timersMutex);
          for (auto it = loop->timers.begin(); it != loop->timers.end(); ++it) {
            if (it->timerId == timerId) {
              timerFdCopy = it->timerFd;
              loop->firing.splice(loop->firing.end(), loop->timers, it);
              // Drain the one-shot counter under the lock: the spliced entry
              // would otherwise be dispatchable by a concurrent nested pump
              // before this thread reads it, and the dispatcher's release
              // path closes the fd.
              uint64_t expirations = 0;
              ssize_t n = read(timerFdCopy, &expirations, sizeof(expirations));
              if (n != (ssize_t)sizeof(expirations) && errno != EAGAIN) {
                LOG_E << "RunEventLoop: read(timerFd=" << timerFdCopy << ") expected " << (int)sizeof(expirations)
                      << " bytes, got " << (int)n;
              }
              break;
            }
          }
        }
        if (timerFdCopy < 0) {
          LOG_D << "RunEventLoop: timer event id=" << timerId << " has no TimerEntry (cancelled mid-batch) - dropped";
          continue;
        }
        DispatchFiringTimers(loop);
        // Timer fired -> its callback typically CoroUnblock'ed a sleeper and
        // called StopEventLoop (which sets stopped=true).  Mark the loop as
        // stopped so the while() exits after draining the current event batch,
        // but do NOT break - other timers may have fired in the same
        // epoll_wait batch and their callbacks must run, otherwise the
        // corresponding coroutines deadlock (especially on kqueue where
        // EVFILT_TIMER events are one-shot and discarded if not processed).
        loop->stopped.store(true);
        continue;
      }
      int eventFd = events[i].data.fd;
      if (eventFd == loop->stopFd) {
        uint64_t val;
        ssize_t n = read(loop->stopFd, &val, sizeof(val));
        if (n != (ssize_t)sizeof(val)) {
          LOG_E << "RunEventLoop: read(stopFd=" << loop->stopFd << ") expected " << (int)sizeof(val) << " bytes, got "
                << (int)n << " (errno=" << errno << ")";
        }
        loop->stopped.store(true);
        // Keep dispatching the rest of this batch: the while() below exits on
        // the stopped flag. A break here would skip events queued behind this
        // one (timers included) and strand their waiters.
        continue;
      }
      if (eventFd == loop->postFd) {
        ProcessPostedCallbacks(loop);
        // Delivered wakeups may have made coroutines READY (possibly on an
        // outer scheduler queue during nested RunCoroUntilDone). Return to
        // the scheduler instead of waiting for the next hardware event,
        // which may never come during silent I/O waits.
        loop->stopped.store(true);
        // Same rationale as stopFd: dispatch the remaining events of this
        // batch (level-triggered epoll would re-report fd events, but the
        // delay can be unbounded; timers behind this event must not wait).
        continue;
      }
      // Timer event: move the entry to the firing staging list under the
      // lock, drain the counter, then invoke through the guarded dispatcher
      // (kernel cleanup included there). A concurrent DelTimer that finds
      // the entry already drained marks it cancelled instead of removing it.
      {
        // Watcher dispatch: copy cb/ctx under watchersMutex with the
        // dispatch guard already raised, so a cross-thread UnwatchFd either
        // erases before the copy (no invoke) or waits out this invoke
        // before freeing the ctx.
        EventCallback wCb = nullptr;
        void *wCtx = nullptr;
        LoopDispatchGuard guard(loop);
        {
          std::lock_guard<std::mutex> wlock(loop->watchersMutex);
          WatchEntry *watcher = FindWatcher(loop, eventFd);
          if (watcher != nullptr && watcher->callback != nullptr) {
            wCb = watcher->callback;
            wCtx = watcher->ctx;
          }
        }
        if (wCb != nullptr) {
          wCb(wCtx, eventFd, events[i].events);
        }
      }
    }
  }

#elif defined(__APPLE__)
  char drainBuf[64];
  ssize_t sr = read(loop->stopPipe[0], drainBuf, sizeof(drainBuf));
  if (sr < 0 && errno != EAGAIN) {
    LOG_E << "RunEventLoop: drain(stopPipe): " << strerror(errno);
  }

  while (!loop->stopped.load()) {
    struct kevent events[64];
    // Bounded wait (see the Linux note): recovers dropped one-shot timers.
    struct timespec pollTimeout = {0, 250 * 1000 * 1000};  // 250ms
    int n = kevent(loop->kqFd, nullptr, 0, events, 64, &pollTimeout);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    if (std::getenv("AL_EV_DBG") != nullptr) {
      fprintf(stderr, "[EVDBG] kevent returned n=%d\n", n);
      for (int i = 0; i < n; ++i) {
        // EVFILT_READ data = readable byte estimate: a permanently positive
        // value across iterations means nobody drains the fd (spin source).
        fprintf(stderr, "[EVDBG] kevent ident=%llu filter=%d data=%lld flags=%u\n", (unsigned long long)events[i].ident,
                (int)events[i].filter, (long long)events[i].data, (unsigned)events[i].flags);
      }
    }
    if (n == 0 && FireExpiredTimersInLoop(loop) > 0) {
      // Idle wake period delivered a lost one-shot: hand control back to the
      // scheduler so it re-evaluates the newly runnable coroutines.
      loop->stopped.store(true);
      continue;
    }

    for (int i = 0; i < n; ++i) {
      uintptr_t ident = events[i].ident;

      if (ident == (uintptr_t)loop->stopPipe[0]) {
        read(loop->stopPipe[0], drainBuf, sizeof(drainBuf));
        loop->stopped.store(true);
        // Keep dispatching the rest of this batch (while() exits on stopped).
        // A break here discards one-shot EVFILT_TIMER events queued behind
        // this event: kqueue one-shot timers delete their kernel filter when
        // they fire, so a skipped event never re-fires and its waiter strands
        // forever (whole-coroutine freeze in the REPL).
        continue;
      }

      if (ident == (uintptr_t)loop->postPipe[0]) {
        ProcessPostedCallbacks(loop);
        // See epoll branch: deliver wakeups back to the scheduler promptly.
        loop->stopped.store(true);
        // Same as stopPipe: one-shot timer events queued behind this event in
        // the same kevent batch must still be dispatched; breaking here lost
        // them permanently.
        continue;
      }

      if (events[i].filter == EVFILT_TIMER) {
        if (std::getenv("AL_CO_SCHED_DBG")) {
          LOG_D << "kqueue timer fired ident=" << (unsigned long long)ident;
        }
        // Move the entry to the firing staging list under the lock, then
        // invoke through the guarded dispatcher (a concurrent DelTimer marks
        // a drained entry cancelled instead of removing it). A not-found
        // event consults the cancel-versus-delivery registry in the same
        // critical section: a record means the entry was erased while this
        // already-queued one-shot event waited to be harvested.
        bool found = false;
        bool expectedOrphan = false;
        {
          std::lock_guard<std::mutex> lock(loop->timersMutex);
          for (auto it = loop->timers.begin(); it != loop->timers.end(); ++it) {
            if (it->timerId == ident) {
              loop->firing.splice(loop->firing.end(), loop->timers, it);
              found = true;
              break;
            }
          }
          if (!found) {
            expectedOrphan = loop->expectedOrphans.erase(ident) > 0;
          }
        }
        if (found) {
          DispatchFiringTimers(loop);
        } else if (expectedOrphan) {
          // The cancel path erased a fired one-shot's entry: EV_DELETE had
          // answered ENOENT (the filter auto-deletes at delivery) and the
          // queued event survived the deletion. The waiter was woken by its
          // completion path before the teardown, so the event is redundant,
          // not a lost wakeup.
          LOG_D << "EVFILT_TIMER ident=" << (unsigned long long)ident
                << " was a cancelled one-shot - orphan event dropped";
        } else {
          // A queued one-shot timer event with no TimerEntry and no cancel
          // record means the entry vanished without a DelTimer owning the
          // race (double remove). The event is consumed either way and
          // one-shot timers never re-fire, so the waiter strands; never
          // silent.
          LOG_E << "EVFILT_TIMER ident=" << (unsigned long long)ident
                << " has no TimerEntry: one-shot wakeup LOST (timer bookkeeping bug)";
        }
        // Timer fired -> callback typically CoroUnblock'ed a sleeper and
        // called StopEventLoop.  Mark stopped so the while() exits after
        // draining the current kevent batch, but do NOT break — kqueue
        // EVFILT_TIMER events are one-shot; if multiple timers expire
        // simultaneously, breaking here discards the remaining events and
        // deadlocks the corresponding coroutines.
        loop->stopped.store(true);
        // Timer idents are synthetic (256+) and share the fd number space:
        // falling through to the fd dispatch below would look up a watcher
        // for a timer id and could spuriously invoke an unrelated watcher
        // whose fd collides.
        continue;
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

      {
        // Watcher dispatch under the dispatch guard (see the epoll branch).
        EventCallback wCb = nullptr;
        void *wCtx = nullptr;
        LoopDispatchGuard guard(loop);
        {
          std::lock_guard<std::mutex> wlock(loop->watchersMutex);
          WatchEntry *watcher = FindWatcher(loop, fd);
          if (watcher != nullptr && watcher->callback != nullptr) {
            wCb = watcher->callback;
            wCtx = watcher->ctx;
          }
        }
        if (wCb != nullptr) {
          wCb(wCtx, fd, evFlags);
        }
      }
    }
  }

#elif defined(_WIN32)
  while (!loop->stopped.load()) {
    size_t watcherCount = 0;
    {
      std::lock_guard<std::mutex> wlock(loop->watchersMutex);
      watcherCount = loop->watchers.size();
    }
    LOG_D << "RunEventLoop: WSAPoll iteration (stopped=" << (int)loop->stopped.load()
          << " pending=" << ELDLoopedPostedCount(loop) << " watchers=" << (int)watcherCount << ")";
    int timeoutMs = -1;
    uint64_t now = GetNowMs();
    // Worker threads push and erase timer entries concurrently with this
    // loop thread's scan; an unlocked std::list traversal can tear.
    {
      std::lock_guard<std::mutex> lock(loop->timersMutex);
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
    }

    // Build WSAPoll array — skip STDIN_FILENO (WSAPoll can't poll console/pipe)
    std::vector<WSAPOLLFD> pollfds;
    pollfds.reserve(watcherCount + 1);
    int nfds = 0;
    bool watchingStdin = false;
    if (loop->wakeupFd != INVALID_SOCKET) {
      WSAPOLLFD wakePoll{};
      wakePoll.fd = loop->wakeupFd;
      wakePoll.events = POLLIN;
      pollfds.push_back(wakePoll);
      ++nfds;
    }
    {
      std::lock_guard<std::mutex> wlock(loop->watchersMutex);
      for (auto &w : loop->watchers) {
        if (w.fd == STDIN_FILENO) {
          watchingStdin = true;
          continue;
        }
        WSAPOLLFD pollfd{};
        pollfd.fd = (SOCKET)(intptr_t)w.fd;
        if (w.events & kEventRead) {
          pollfd.events |= POLLIN;
        }
        if (w.events & kEventWrite) {
          pollfd.events |= POLLOUT;
        }
        pollfds.push_back(pollfd);
        ++nfds;
      }
    }

    // Cap timeout so we periodically check stdin when watching it, and so a
    // registered window-resize hook gets polled even with no stdin watcher
    // (resize records must reach the hook while coroutines park on signals).
    const bool resizePolling = (gWindowResizePollQuery != nullptr && gWindowResizePollQuery());
    if ((watchingStdin || resizePolling) && (timeoutMs < 0 || timeoutMs > 50)) {
      timeoutMs = 50;
    }

    LOG_V << "RunEventLoop: WSAPoll calling timeoutMs=" << timeoutMs << " nfds=" << nfds;
    int n = WSAPoll(pollfds.data(), (ULONG)nfds, timeoutMs);
    LOG_V << "RunEventLoop: WSAPoll returned " << n << " err=" << ((n < 0) ? (int)WSAGetLastError() : 0);
    if (n < 0) {
      int err = WSAGetLastError();
      if (err == WSAEINTR) {
        continue;
      }
      break;
    }

    now = GetNowMs();
    bool timerFired = false;
    {
      // Sweep under timersMutex: due entries move to the firing staging
      // list; invokes run through the guarded dispatcher below (a callback
      // re-entering timer APIs, and worker-thread DelTimer/AddTimer calls,
      // must never see a half-iterated list).
      std::lock_guard<std::mutex> lock(loop->timersMutex);
      for (auto it = loop->timers.begin(); it != loop->timers.end();) {
        if (!it->active) {
          it = loop->timers.erase(it);
          continue;
        }
        if (it->expireTimeMs <= now) {
          loop->firing.splice(loop->firing.end(), loop->timers, it++);
          timerFired = true;
          continue;
        }
        ++it;
      }
    }
    DispatchFiringTimers(loop);
    if (timerFired) {
      // Timer fired -> return to the scheduler so newly READY coroutines run
      // (parity with the epoll/kqueue branches; prevents starvation when no
      // further socket/console events arrive during silent I/O waits).
      loop->stopped.store(true);
    }

    if (n > 0) {
      LOG_D << "RunEventLoop: WSAPoll returned " << n << " ready fd(s)";
      for (int i = 0; i < nfds; ++i) {
        if (pollfds[i].revents == 0) {
          continue;
        }

        if (pollfds[i].fd == loop->wakeupFd) {
          LOG_D << "RunEventLoop: wakeupFd fired -> ProcessPostedCallbacks (pending=" << ELDLoopedPostedCount(loop)
                << ")";
          size_t drained = ProcessPostedCallbacks(loop);
          // Hand control back to the scheduler only when this wakeup actually
          // delivered posted callbacks (parity with epoll/kqueue). A
          // registration wake (WatchFd/UnwatchFd send their datagram with
          // nothing posted) must not end the single pass: the poll snapshot
          // below the wakeup entry in this batch may hold fds whose events
          // have not arrived yet, and the rebuilt next-iteration array picks
          // up the watcher change. Stopping on an empty drain exited the pass
          // before a newly watched fd's data ever arrived.
          if (drained > 0) {
            loop->stopped.store(true);
            break;
          }
          continue;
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

        {
          // Watcher dispatch under the dispatch guard (see the epoll branch).
          EventCallback wCb = nullptr;
          void *wCtx = nullptr;
          LoopDispatchGuard guard(loop);
          {
            std::lock_guard<std::mutex> wlock(loop->watchersMutex);
            WatchEntry *watcher = FindWatcher(loop, fd);
            if (watcher != nullptr && watcher->callback != nullptr) {
              wCb = watcher->callback;
              wCtx = watcher->ctx;
            }
          }
          if (wCb != nullptr) {
            wCb(wCtx, fd, evFlags);
          }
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
    if (resizePolling && gWindowResizePollFn != nullptr) {
      // Drain resize records even when nothing watches stdin; with a stdin
      // watcher this finds the queue already drained and does nothing. The
      // first call also arms ENABLE_WINDOW_INPUT so the console actually
      // generates WINDOW_BUFFER_SIZE_EVENT records.
      gWindowResizePollFn();
    }
  }
#endif

  LOG_D << "RunEventLoop: exit (stopped=" << (int)loop->stopped.load() << " pending=" << ELDLoopedPostedCount(loop)
        << " left)";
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
  {
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    for (auto &w : loop->watchers) {
      if (w.fd == STDIN_FILENO) {
        watchingStdin = true;
        break;
      }
    }
  }
  // The stopped guard applies only to the direct-pump context (allowEof=false):
  // StdinReadyCallback stops the loop after every firing and only RunEventLoop's
  // entry clears the flag, so an unguarded direct poll would re-fire spuriously.
  // The fully-stalled RunEventLoop context (allowEof=true) must poll even when a
  // timer stopped the loop within this same iteration: WSAPoll cannot watch
  // non-socket handles, so this is the only delivery path for regular-file
  // stdin, and skipping it starves the parked reader forever (a periodic pump
  // kick timer stops the loop on every blocking iteration before this call).
  if (!watchingStdin || (!allowEof && loop->stopped.load())) {
    return;
  }
  HANDLE hStdin = (HANDLE)_get_osfhandle(STDIN_FILENO);
  if (hStdin != INVALID_HANDLE_VALUE) {
    bool inputAvailable = false;
    bool recordsOnly = false;
    DWORD consoleMode = 0;
    if (GetConsoleMode(hStdin, &consoleMode)) {
      inputAvailable = (WaitForSingleObject(hStdin, 0) == WAIT_OBJECT_0);
    } else if (GetFileType(hStdin) == FILE_TYPE_PIPE && loop->stdinPipeExternal.load(std::memory_order_acquire)) {
      // Externally owned pipe stdin (the VM's dedicated pipe-reader thread).
      // ALL pipe I/O (PeekNamedPipe/ReadFile) runs on that reader thread: on
      // a pseudo-console input pipe BOTH calls block while the conhost
      // parser is mid-conversion - a trailing CR batch holds the pipe until
      // the next keystroke arrives - and a block on the loop thread freezes
      // the whole scheduler. Pipe bytes reach the VM through the input queue
      // the reader fills, and each push posts a wake callback of its own, so
      // the loop thread fires the stdin callback here only for the parser's
      // own channel - pending CONIN$ records - via a non-blocking console
      // query. kEventWrite tells the callback it is a records-only firing.
      HANDLE conin = static_cast<HANDLE>(LangEventLoopGetConIn());
      DWORD pending = 0;
      LOG_D << "PollStdinOnce: CONIN-Q enter";
      BOOL qOk = (conin != INVALID_HANDLE_VALUE && GetNumberOfConsoleInputEvents(conin, &pending));
      LOG_D << "PollStdinOnce: CONIN-Q exit ok=" << (int)qOk << " pending=" << pending;
      if (qOk && pending > 0) {
        inputAvailable = true;
        recordsOnly = true;
      }
    } else {
      // Bare-loop pipe stdin (unit tests, non-VM hosts - no reader thread),
      // or a non-pipe non-console handle (regular file, NUL, ...).
      //
      // The pipe is queried directly: PeekNamedPipe reports actual readable
      // bytes and never blocks on an anonymous pipe without a competing
      // reader (the blocking pseudo-console case is routed to the reader
      // thread above via SetStdinPipeExternal). Console records (only
      // reachable via CONIN$) are queried second; when records are pending,
      // the callback is told (via kEventWrite) to skip its own pipe peek - a
      // peek right after a console API ran blocks - and drain the records
      // instead.
      //
      // Non-pipe handles: WaitForSingleObject is unreliable here (it can
      // leave the file object non-signalled after a failed query). Reads on
      // regular files never block, so in the pump context (allowEof=false)
      // fire only for FILE_TYPE_DISK so stdin data flows while other
      // coroutines run. NUL / invalid / unknown handles (the bash tool's
      // closed stdin is one of these) are EOF-like and must not fire - an
      // eager "" sentinel would wake feedInput-driven coroutines with void
      // before the feeder runs. EOF delivery stays with the fully-stalled
      // RunEventLoop path (allowEof=true), which fires unconditionally so a
      // closed pipe / exhausted file can deliver its EOF sentinel.
      DWORD avail = 0;
      const bool isPipe = (GetFileType(hStdin) == FILE_TYPE_PIPE);
      if (isPipe && PeekNamedPipe(hStdin, nullptr, 0, nullptr, &avail, nullptr)) {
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
      } else if (allowEof) {
        // Broken pipe (PeekNamedPipe failed) or a non-pipe handle: EOF-like.
        inputAvailable = true;
      } else if (isPipe) {
        // Broken pipe in the pump context: no data and no EOF firing (the
        // fully-stalled RunEventLoop pass delivers the sentinel).
      } else if (GetFileType(hStdin) == FILE_TYPE_DISK) {
        inputAvailable = true;
      }
    }
    if (inputAvailable) {
      uint32_t evFlags = kEventRead;
      if (recordsOnly) {
        evFlags |= kEventWrite;
      }
      // Invoke the stdin watcher under the dispatch guard (same contract as
      // the main dispatch loops: a concurrent UnwatchFd waits out the
      // in-flight callback before freeing the ctx).
      LoopDispatchGuard guard(loop);
      std::unique_lock<std::mutex> wlock(loop->watchersMutex);
      for (auto &w : loop->watchers) {
        if (w.fd == STDIN_FILENO && w.callback != nullptr) {
          EventCallback cb = w.callback;
          void *ctx = w.ctx;
          wlock.unlock();
          cb(ctx, w.fd, evFlags);
          break;
        }
      }
    }
  }
#else
  // POSIX: level-triggered readiness check on fd 0. poll() covers ttys,
  // pipes and sockets alike; FIONREAD separates queued bytes from a
  // zero-byte EOF edge so the pump context (allowEof=false) never pushes
  // an eager EOF sentinel for a closed pipe - EOF delivery stays with the
  // fully-stalled RunEventLoop pass, exactly like the Windows path above.
  if (loop == nullptr) {
    return;
  }
  bool watchingStdin = false;
  {
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    for (auto &w : loop->watchers) {
      if (w.fd == STDIN_FILENO) {
        watchingStdin = true;
        break;
      }
    }
  }
  // Same stopped-guard contract as the Windows body: StdinReadyCallback
  // stops the loop after every firing and only RunEventLoop's entry (or the
  // pump's ResetStop) clears the flag, so an unguarded direct pump poll
  // would re-fire spuriously.
  if (!watchingStdin || (!allowEof && loop->stopped.load())) {
    return;
  }
  struct pollfd pfd;
  pfd.fd = STDIN_FILENO;
  pfd.events = POLLIN;
  pfd.revents = 0;
  if (::poll(&pfd, 1, 0) <= 0 || !(pfd.revents & POLLIN)) {
    return;
  }
  if (!allowEof) {
    int queued = 0;
    if (::ioctl(STDIN_FILENO, FIONREAD, &queued) != 0 || queued <= 0) {
      return;
    }
  }
  // Invoke the stdin watcher under the dispatch guard (same contract as
  // the main dispatch loops: a concurrent UnwatchFd waits out the
  // in-flight callback before freeing the ctx).
  LoopDispatchGuard guard(loop);
  std::unique_lock<std::mutex> wlock(loop->watchersMutex);
  for (auto &w : loop->watchers) {
    if (w.fd == STDIN_FILENO && w.callback != nullptr) {
      EventCallback cb = w.callback;
      void *ctx = w.ctx;
      wlock.unlock();
      cb(ctx, w.fd, kEventRead);
      break;
    }
  }
#endif
}

void SetStdinPipeExternal(EventLoop *loop, bool external) {
  if (loop == nullptr) {
    return;
  }
  loop->stdinPipeExternal.store(external, std::memory_order_release);
}

void StopEventLoop(EventLoop *loop) {
  if (loop == nullptr) {
    return;
  }
  // Idempotent: only the false->true transition writes the wakeup byte.
  // During shutdown many threads (workers, exiting coroutines, module
  // adapters) call this in a tight loop while nobody consumes the pipe
  // anymore; unguarded repeats filled the 64KB pipe and every extra write
  // EAGAIN'd into an ERROR log storm (tens of thousands of lines per run).
  // Repeat callers after the first are no-ops; a ResetEventLoopStop re-arms
  // the write for the next run.
  if (loop->stopped.exchange(true)) {
    return;
  }
#ifdef __linux__
  uint64_t val = 1;
  ssize_t n = write(loop->stopFd, &val, sizeof(val));
  if (n != (ssize_t)sizeof(val)) {
    LOG_E << "StopEventLoop: write(stopFd=" << loop->stopFd << ") expected " << (int)sizeof(val) << " bytes, got "
          << (int)n;
  }
#elif defined(__APPLE__)
  char c = 0;
  ssize_t n = write(loop->stopPipe[1], &c, 1);
  if (n != 1) {
    LOG_E << "StopEventLoop: write(stopPipe) error (errno=" << errno << ")";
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
  EvRingPush(4, static_cast<uint64_t>(static_cast<int64_t>(fd)), events, reinterpret_cast<uint64_t>(ctx));
  if (loop == nullptr) {
    return -1;
  }

  WatchEntry *existing = nullptr;
  // Pre-mutation snapshot for the failure paths: a rebind that the kernel
  // refuses must restore the OLD registration (table and kernel agree on
  // the previous event set) instead of leaving the table pointing at a
  // callback the kernel never calls.
  uint32_t oldEvents = 0;
  EventCallback oldCallback = nullptr;
  void *oldCtx = nullptr;
  {
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    existing = FindWatcher(loop, fd);
    if (existing != nullptr) {
      oldEvents = existing->events;
      oldCallback = existing->callback;
      oldCtx = existing->ctx;
      existing->events = events;
      existing->callback = cb;
      existing->ctx = ctx;
    } else {
      loop->watchers.push_back({fd, events, cb, ctx});
    }
  }

#ifdef __linux__
  // Value-initialize: epoll_ctl consumes the full 64-bit data field, and a
  // .fd write covers only its low half. Stack garbage in the upper half
  // sets bit 63 of the reported data.u64, so the dispatch misreads every
  // event on this fd as a timer event with a bogus id, drops it (no
  // TimerEntry), and the level-triggered fd hot-spins the loop forever.
  struct epoll_event ev{};
  ev.events = events;
  ev.data.fd = fd;
  int op = (existing != nullptr) ? EPOLL_CTL_MOD : EPOLL_CTL_ADD;
  int epollErrno = 0;
  if (epoll_ctl(loop->epollFd, op, fd, &ev) < 0) {
    epollErrno = errno;
    // Table-vs-kernel divergence self-heal. A raw close auto-deregisters the
    // fd while a refused registration can leave the table entry behind
    // (MOD fails ENOENT on the recycled fd number), and a missed erase can
    // leave the kernel registered with no table entry (ADD fails EEXIST).
    // Retry with the opposite op so a healthy fd registers instead of being
    // refused forever by the stale side of the divergence.
    int retryOp = (op == EPOLL_CTL_MOD) ? EPOLL_CTL_ADD : EPOLL_CTL_MOD;
    if ((epollErrno == ENOENT || epollErrno == EEXIST) && epoll_ctl(loop->epollFd, retryOp, fd, &ev) == 0) {
      epollErrno = 0;
    }
  }
  if (epollErrno != 0) {
    if (getenv("AL_EV_DBG") != nullptr) {
      fprintf(stderr, "[EVDBG] WatchFd EPOLL-FAIL fd=%d op=%d errno=%d table=%zu\n", fd, op, epollErrno,
              loop->watchers.size());
    }
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    // Erase THIS fd's entry: a concurrent WatchFd may have pushed its own
    // entry after ours, so a pop_back would erase theirs.
    loop->watchers.erase(
      std::remove_if(loop->watchers.begin(), loop->watchers.end(), [fd](const WatchEntry &w) { return w.fd == fd; }),
      loop->watchers.end());
    if (existing != nullptr) {
      // Rebind refused: put the old registration back so the table entry
      // matches the event set the kernel still delivers.
      loop->watchers.push_back({fd, oldEvents, oldCallback, oldCtx});
    }
    return -1;
  }
#elif defined(__APPLE__)
  // kqueue registers interest per-filter: a re-watch that narrows or flips
  // the event set (READ -> WRITE, both -> READ) must drop the stale opposite
  // filters first, or the kernel keeps level-triggering them after the
  // watchers entry already narrowed. Delete-then-add in separate kevent
  // calls: a failing delete (ENOENT for a filter never added) reports the
  // error on the call and would otherwise stop the remaining changes from
  // being applied.
  if (existing != nullptr) {
    // One kevent call per delete (see UnwatchFd): a batched delete stops at
    // the first ENOENT and leaves the opposite filter orphaned.
    struct kevent del;
    EV_SET(&del, fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
    kevent(loop->kqFd, &del, 1, nullptr, 0, nullptr);
    EV_SET(&del, fd, EVFILT_WRITE, EV_DELETE, 0, 0, nullptr);
    kevent(loop->kqFd, &del, 1, nullptr, 0, nullptr);
    if (getenv("AL_EV_DBG") != nullptr) {
      fprintf(stderr, "[EVDBG] WatchFd REBIND fd=%d events=0x%x\n", fd, events);
    }
  }
  struct kevent changes[2];
  int nch = 0;
  if (events & kEventRead) {
    EV_SET(&changes[nch++], fd, EVFILT_READ, EV_ADD, 0, 0, nullptr);
  }
  if (events & kEventWrite) {
    EV_SET(&changes[nch++], fd, EVFILT_WRITE, EV_ADD, 0, 0, nullptr);
  }
  if (nch > 0 && kevent(loop->kqFd, changes, nch, nullptr, 0, nullptr) < 0) {
    if (getenv("AL_EV_DBG") != nullptr) {
      fprintf(stderr, "[EVDBG] WatchFd fd=%d EV_ADD FAILED errno=%d\n", fd, errno);
    }
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    // Erase THIS fd's entry: a concurrent WatchFd may have pushed its own
    // entry after ours, so a pop_back would erase theirs.
    loop->watchers.erase(
      std::remove_if(loop->watchers.begin(), loop->watchers.end(), [fd](const WatchEntry &w) { return w.fd == fd; }),
      loop->watchers.end());
    if (existing != nullptr) {
      // Rebind refused after the old filters were deleted: re-register the
      // old event set so kernel and table agree on the previous interest,
      // and put the old entry back. If even the restore fails, the table
      // entry stays erased - a consistent "no watch" beats a table entry
      // the kernel never calls (the permanent-mute shape).
      struct kevent restore[2];
      int nr = 0;
      if (oldEvents & kEventRead) {
        EV_SET(&restore[nr++], fd, EVFILT_READ, EV_ADD, 0, 0, nullptr);
      }
      if (oldEvents & kEventWrite) {
        EV_SET(&restore[nr++], fd, EVFILT_WRITE, EV_ADD, 0, 0, nullptr);
      }
      const bool restored = nr == 0 || kevent(loop->kqFd, restore, nr, nullptr, 0, nullptr) >= 0;
      if (restored) {
        loop->watchers.push_back({fd, oldEvents, oldCallback, oldCtx});
      }
    }
    return -1;
  }
  if (getenv("AL_EV_DBG") != nullptr) {
    fprintf(stderr, "[EVDBG] WatchFd fd=%d events=0x%x registered\n", fd, events);
  }
#elif defined(_WIN32)
  (void)existing;
  (void)oldEvents;
  (void)oldCallback;
  (void)oldCtx;
  // WSAPoll rebuilds its fd array once per iteration. A watcher change from
  // another worker must wake that poll, otherwise a newly parked socket can
  // wait behind an old infinite poll snapshot.
  WakeupEventLoop(loop);
#endif

  return 0;
}

void UnwatchFd(EventLoop *loop, int fd) {
  EvRingPush(5, static_cast<uint64_t>(static_cast<int64_t>(fd)), 0, 0);
  if (getenv("AL_EV_DBG") != nullptr) {
    fprintf(stderr, "[EVDBG] UnwatchFd fd=%d\n", fd);
  }
  if (loop == nullptr) {
    return;
  }

#ifdef __linux__
  epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, fd, nullptr);
#elif defined(__APPLE__)
  // One kevent call per delete: kqueue applies a change list sequentially
  // and stops at the first failing change, so batching READ+WRITE deletes
  // lets the first ENOENT (a filter this fd never registered) skip the
  // second - the surviving filter keeps level-triggering with its table
  // entry already erased, and the orphaned event dispatches to no watcher
  // (RunEventLoop then hot-spins dropping it at full CPU).
  struct kevent change;
  EV_SET(&change, fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
  kevent(loop->kqFd, &change, 1, nullptr, 0, nullptr);
  EV_SET(&change, fd, EVFILT_WRITE, EV_DELETE, 0, 0, nullptr);
  kevent(loop->kqFd, &change, 1, nullptr, 0, nullptr);
#elif defined(_WIN32)
  // WSAPoll: no unregister needed, just remove from watchers below
#endif

  {
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    loop->watchers.erase(
      std::remove_if(loop->watchers.begin(), loop->watchers.end(), [fd](const WatchEntry &w) { return w.fd == fd; }),
      loop->watchers.end());
  }
  // Contract: after UnwatchFd returns, no callback invocation touches this
  // watcher's ctx anymore. A dispatch that already resolved the entry holds
  // cb/ctx copies and may be mid-invoke - wait it out before the caller
  // frees the context. The loop thread itself never waits (it may be the
  // one inside the callback calling UnwatchFd re-entrantly).
  WaitForDispatchIdle(loop);
#ifdef _WIN32
  // Rebuild the next WSAPoll snapshot after removing this watcher. This also
  // wakes a poll that was built before the cross-thread unregister.
  WakeupEventLoop(loop);
#endif
}

// --- Timer ---

void *AddTimer(EventLoop *loop, uint32_t delayMs, EventCallback cb, void *ctx) {
  if (loop == nullptr) {
    return nullptr;
  }
  if (loop->virtualMode.load(std::memory_order_acquire)) {
    const uint64_t rawId = loop->nextTimerId.fetch_add(1);
    const uint64_t handleId = rawId | kVirtualTimerTag;
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    VirtualTimerEntry entry;
    entry.timerId = handleId;
    entry.deadlineMs = loop->virtualNowMs.load(std::memory_order_acquire) + delayMs;
    entry.seq = loop->virtualSeq++;
    entry.callback = cb;
    entry.ctx = ctx;
    loop->virtualTimers.push_back(entry);
    loop->virtualCv.notify_all();
    return reinterpret_cast<void *>(static_cast<uintptr_t>(handleId));
  }

#ifdef __linux__
  int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
  if (tfd < 0) {
    LOG_E << "AddTimer: timerfd_create failed errno=" << errno;
    return nullptr;
  }

  struct itimerspec spec;
  spec.it_value.tv_sec = delayMs / 1000;
  spec.it_value.tv_nsec = (delayMs % 1000) * 1000000L;
  spec.it_interval.tv_sec = 0;
  spec.it_interval.tv_nsec = 0;
  if (timerfd_settime(tfd, 0, &spec, nullptr) < 0) {
    LOG_E << "AddTimer: timerfd_settime failed fd=" << tfd << " errno=" << errno;
    close(tfd);
    return nullptr;
  }

  const uint64_t timerId = loop->nextTimerId.fetch_add(1);
  {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    loop->timers.push_back({tfd, timerId, NowMsSteady() + delayMs, cb, ctx});
    // Deliberately NOT registered as a WatchEntry: timer events dispatch
    // exclusively through the timers/firing path (RunEventLoop's timer branch
    // and FireExpiredTimersInLoop both resolve entries by timerId directly).
    // A watcher entry here would let the generic watcher dispatch invoke the
    // same callback a concurrent drain is about to invoke (worker threads
    // call AddTimer and the nested stdout wait pumps FireExpiredTimers
    // concurrently with the main loop).
  }

  struct epoll_event ev{};
  ev.events = EPOLLIN;
  // Bind the kernel registration to the timer's monotonic identity, not the
  // raw fd: the handler matches entries by timerId, so a stale batch event
  // belonging to a closed registration can never bind to - or evict - a
  // later timer that reused the fd number. The high bit tags timer events;
  // stopFd/postFd/watcher registrations carry plain fd numbers whose high
  // bit is always clear.
  ev.data.u64 = (1ULL << 63) | timerId;
  if (epoll_ctl(loop->epollFd, EPOLL_CTL_ADD, tfd, &ev) < 0) {
    LOG_E << "AddTimer: epoll_ctl ADD failed fd=" << tfd << " errno=" << errno;
    // Roll back THIS entry by identity: a concurrent AddTimer may have
    // pushed its own entry after ours, so a pop_back would erase theirs
    // (their one-shot wakeup then never dispatches) and leave ours in the
    // list with no kernel registration behind it.
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    for (auto it = loop->timers.begin(); it != loop->timers.end(); ++it) {
      if (it->timerId == timerId) {
        loop->timers.erase(it);
        break;
      }
    }
    close(tfd);
    return nullptr;
  }

  EvRingPush(1, timerId, delayMs, reinterpret_cast<uint64_t>(ctx));
  return reinterpret_cast<void *>(static_cast<uintptr_t>(timerId));

#elif defined(__APPLE__)
  uintptr_t timerId = loop->nextTimerId.fetch_add(1);
  {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    loop->timers.push_back({timerId, NowMsSteady() + delayMs, cb, ctx});
  }

  struct kevent ev;
  uint64_t timeoutNs = (uint64_t)delayMs * 1000000ULL;
  EV_SET(&ev, timerId, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_NSECONDS, timeoutNs, nullptr);
  if (getenv("AL_EV_DBG") != nullptr) {
    fprintf(stderr, "[EVDBG] AddTimer id=%llu delayMs=%u -> kevent EV_ADD\n", (unsigned long long)timerId, delayMs);
  }
  if (kevent(loop->kqFd, &ev, 1, nullptr, 0, nullptr) < 0) {
    if (getenv("AL_EV_DBG") != nullptr) {
      fprintf(stderr, "[EVDBG] AddTimer id=%llu EV_ADD FAILED errno=%d\n", (unsigned long long)timerId, errno);
    }
    // Roll back THIS entry by identity: a concurrent AddTimer may have
    // pushed its own entry after ours, so a pop_back would erase theirs
    // (their one-shot wakeup then never dispatches) and leave ours in the
    // list with no kernel registration behind it.
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    for (auto it = loop->timers.begin(); it != loop->timers.end(); ++it) {
      if (it->timerId == timerId) {
        loop->timers.erase(it);
        break;
      }
    }
    return nullptr;
  }

  return reinterpret_cast<void *>(static_cast<uintptr_t>(timerId));

#elif defined(_WIN32)
  uint64_t timerId = loop->nextTimerId.fetch_add(1);
  uint64_t expireTime = NowMsSteady() + delayMs;
  std::lock_guard<std::mutex> lock(loop->timersMutex);
  loop->timers.push_back({expireTime, true, timerId, expireTime, cb, ctx});
  return reinterpret_cast<void *>(static_cast<uintptr_t>(timerId));
#endif
}

// Cancel a one-shot timer. Contract: after DelTimer returns, the entry's
// callback will never run again and is not currently running, so the caller
// may free the callback context from ANY thread.
//
// Three states an entry can be in:
// - still in `timers`: removed here (kernel registration cancelled); the
//   callback never fires.
// - already drained into `firing` (the kernel event fired, dispatch has not
//   picked it up yet): marked cancelled here, the dispatcher skips it.
// - mid-invoke (popped from `firing`, callback running): covered by the
//   dispatch-depth wait below - the callback completes before DelTimer
//   returns.
void DelTimer(EventLoop *loop, void *timerHandle) {
  if (loop == nullptr || timerHandle == nullptr) {
    return;
  }
  EvRingPush(2, reinterpret_cast<uint64_t>(timerHandle), 0, 0);
  if (IsVirtualTimerHandle(timerHandle)) {
    const uint64_t id = reinterpret_cast<uintptr_t>(timerHandle);
    {
      std::lock_guard<std::mutex> lock(loop->timersMutex);
      for (auto it = loop->virtualTimers.begin(); it != loop->virtualTimers.end(); ++it) {
        if (it->timerId == id) {
          loop->virtualTimers.erase(it);
          break;
        }
      }
      for (auto &t : loop->virtualFiring) {
        if (t.timerId == id) {
          t.cancelled = true;
          break;
        }
      }
    }
    WaitForDispatchIdle(loop);
    return;
  }

#ifdef __APPLE__
  // Kernel-side cancel first (harmless ENOENT for an already-fired one-shot
  // filter, which auto-deletes itself on delivery). ENOENT is also the
  // signal that the fired event is already queued and retraction is
  // impossible: when the list entry goes away below, one orphan event is
  // owed to the harvest sites - record it there, consume it once.
  uintptr_t appleTimerId = reinterpret_cast<uintptr_t>(timerHandle);
  struct kevent ev;
  EV_SET(&ev, appleTimerId, EVFILT_TIMER, EV_DELETE, 0, 0, nullptr);
  const int delResult = kevent(loop->kqFd, &ev, 1, nullptr, 0, nullptr);
  const bool firedBeforeCancel = (delResult < 0 && errno == ENOENT);
#endif

  bool resolved = false;
  {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
#ifdef __linux__
    // Match by the timer's monotonic identity, never by the fd number: the
    // entry's fd may have been closed and its number handed to a newer
    // timer, and deleting by number here would tear down that unrelated
    // timer's registration (its waiter would then park forever).
    const uint64_t delId = reinterpret_cast<uintptr_t>(timerHandle);
    for (auto it = loop->timers.begin(); it != loop->timers.end(); ++it) {
      if (it->timerId == delId) {
        // Only the timers-list entry owns a live kernel registration here:
        // a firing-list entry's fd is released by the dispatcher. Timer fds
        // are not WatchEntry members, so no watchers bookkeeping applies.
        epoll_ctl(loop->epollFd, EPOLL_CTL_DEL, it->timerFd, nullptr);
        close(it->timerFd);
        loop->timers.erase(it);
        resolved = true;
        break;
      }
    }
    if (!resolved) {
      for (auto &t : loop->firing) {
        if (t.timerId == delId) {
          t.cancelled = true;
          resolved = true;
          break;
        }
      }
    }
#elif defined(__APPLE__)
    for (auto it = loop->timers.begin(); it != loop->timers.end(); ++it) {
      if (it->timerId == appleTimerId) {
        loop->timers.erase(it);
        // Fired before the cancel (ENOENT above): exactly one orphan event
        // is still owed to a harvest site. A firing-list hit below needs
        // no record - the event was already consumed by the drain that
        // staged the entry.
        if (firedBeforeCancel && loop->expectedOrphans.size() < kExpectedOrphanCap) {
          loop->expectedOrphans.insert(appleTimerId);
        }
        resolved = true;
        break;
      }
    }
    if (!resolved) {
      for (auto &t : loop->firing) {
        if (t.timerId == appleTimerId) {
          t.cancelled = true;
          resolved = true;
          break;
        }
      }
    }
#elif defined(_WIN32)
    uint64_t winTimerId = reinterpret_cast<uintptr_t>(timerHandle);
    for (auto it = loop->timers.begin(); it != loop->timers.end(); ++it) {
      if (it->timerId == winTimerId) {
        loop->timers.erase(it);
        resolved = true;
        break;
      }
    }
    if (!resolved) {
      for (auto &t : loop->firing) {
        if (t.timerId == winTimerId) {
          t.cancelled = true;
          resolved = true;
          break;
        }
      }
    }
#endif
  }
  // Mid-invoke entries live in no list: the dispatch-depth wait covers them.
  // Same-thread calls (a callback canceling another timer) never wait.
  WaitForDispatchIdle(loop);
}

// --- Query ---

bool HasWatcherFd(EventLoop *loop, int fd) {
  if (loop == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> wlock(loop->watchersMutex);
  return FindWatcher(loop, fd) != nullptr;
}

bool HasWatchers(EventLoop *loop) {
  if (loop == nullptr) {
    return false;
  }
  bool result = false;
  {
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    result = !loop->watchers.empty();
  }
  if (!result) {
    std::lock_guard<std::mutex> lock(loop->timersMutex);
    result =
      !loop->timers.empty() || !loop->firing.empty() || !loop->virtualTimers.empty() || !loop->virtualFiring.empty();
  }
  if (!result) {
    result = loop->hasPendingPosts.load();
  }
  if (!result) {
    // Non-fd activity sources (a native watcher thread, e.g. the fs file
    // notification) count as registered wakeups: a program only waiting for
    // file changes is idle by design, not wedged.
    result = gActivitySources.load(std::memory_order_relaxed) > 0;
  }
  LOG_D << "HasWatchers -> " << (int)result;
  return result;
}

bool HasStaleTimer(EventLoop *loop, uint64_t staleMs, uint64_t *outTimerId, uint64_t *outDeadlineMs) {
  if (loop == nullptr) {
    return false;
  }
  if (loop->virtualMode.load(std::memory_order_acquire)) {
    return false;
  }
  uint64_t now = NowMsSteady();
  std::lock_guard<std::mutex> lock(loop->timersMutex);
  for (auto &t : loop->timers) {
#ifdef _WIN32
    // Inactive entries are deleted timers awaiting lazy erase; their stale
    // deadlines are meaningless.
    if (!t.active) {
      continue;
    }
#endif
    // deadlineMs == 0 means "deadline not tracked" (defensive; AddTimer always
    // sets it) - such entries never trip the watchdog.
    if (t.deadlineMs != 0 && now > t.deadlineMs && (now - t.deadlineMs) > staleMs) {
      if (outTimerId != nullptr) {
        *outTimerId = static_cast<uint64_t>(t.timerId);
      }
      if (outDeadlineMs != nullptr) {
        *outDeadlineMs = t.deadlineMs;
      }
      return true;
    }
  }
  return false;
}

// --- Thread-safe Callback Posting ---

void PostCallback(EventLoop *loop, PostedCallback callback, void *ctx) {
  if (loop == nullptr) {
    return;
  }
  int queuedAfter = 0;
  {
    std::lock_guard<std::mutex> lock(loop->postedMutex);
    loop->postedQueue.push_back({callback, ctx});
    queuedAfter = (int)loop->postedQueue.size();
  }
  loop->hasPendingPosts = true;
#ifdef _WIN32
  LOG_D << "PostCallback: queued cb=" << (void *)callback << " ctx=" << ctx << " (queue now=" << queuedAfter
        << ", by tid=" << (unsigned long)GetCurrentThreadId() << ")";
#else
  LOG_D << "PostCallback: queued cb=" << (void *)callback << " ctx=" << ctx << " (queue now=" << queuedAfter << ")";
#endif
#ifdef __linux__
  uint64_t val = 1;
  ssize_t n = write(loop->postFd, &val, sizeof(val));
  if (n != (ssize_t)sizeof(val)) {
    LOG_E << "PostCallback: write(postFd=" << loop->postFd << ") expected " << (int)sizeof(val) << " bytes, got "
          << (int)n;
  }
#elif defined(__APPLE__)
  char c = 0;
  ssize_t n = write(loop->postPipe[1], &c, 1);
  if (n != 1) {
    LOG_E << "PostCallback: write(postPipe) error (errno=" << errno << ")";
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

EventLoop *PeekDefaultEventLoop(void) {
  std::lock_guard<std::mutex> lock(EventLoop::defaultMutex);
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

void LangEventLoopAddActivitySource(void) { gActivitySources.fetch_add(1, std::memory_order_relaxed); }

void LangEventLoopRemoveActivitySource(void) { gActivitySources.fetch_sub(1, std::memory_order_relaxed); }

bool LangEventLoopHasWatcherFd(lang::EventLoop *loop, int fd) { return lang::HasWatcherFd(loop, fd); }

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
  // Shared body with the in-loop sweep; the exported entry ignores the return
  // count (the scheduler uses it only to decide whether to re-check).
  FireExpiredTimersInLoop(loop);
}

std::string lang::DumpEventLoopState(lang::EventLoop *loop) {
  if (loop == nullptr) {
    return "  (no event loop)\n";
  }
  std::string out;
  uint64_t staleId = 0;
  uint64_t staleDeadline = 0;
  bool stale = lang::HasStaleTimer(loop, 0, &staleId, &staleDeadline);
  {
    std::lock_guard<std::mutex> wlock(loop->watchersMutex);
    out += "  Watchers: " + std::to_string(loop->watchers.size()) + "\n";
    for (size_t i = 0; i < loop->watchers.size(); ++i) {
      const auto &w = loop->watchers[i];
      char buf[128];
      std::snprintf(buf, sizeof(buf), "    [%zu] fd=%d events=0x%x\n", i, w.fd, w.events);
      out += buf;
    }
  }
  size_t postedCount = 0;
  {
    std::lock_guard<std::mutex> lock(loop->postedMutex);
    postedCount = loop->postedQueue.size();
  }
  std::lock_guard<std::mutex> lock(loop->timersMutex);
  out += "  Timers: " + std::to_string(loop->timers.size()) + " firing: " + std::to_string(loop->firing.size()) + "\n";
  for (auto &t : loop->timers) {
    char buf[200];
    uint64_t id = static_cast<uint64_t>(t.timerId);
    std::snprintf(buf, sizeof(buf), "    id=%llu deadlineMs=%llu nowMs=%llu ctx=%p cb=%p%s\n", (unsigned long long)id,
                  (unsigned long long)t.deadlineMs, (unsigned long long)lang::NowMsSteady(), t.ctx, (void *)t.callback,
                  (stale && id == staleId) ? "  <-- STALE (wakeup lost?)" : "");
    out += buf;
  }
  for (auto &t : loop->firing) {
    char buf[200];
    uint64_t id = static_cast<uint64_t>(t.timerId);
    std::snprintf(buf, sizeof(buf), "    [firing] id=%llu ctx=%p cb=%p cancelled=%d\n", (unsigned long long)id, t.ctx,
                  (void *)t.callback, (int)t.cancelled);
    out += buf;
  }
  out += "  Posted callbacks pending: " + std::to_string(postedCount) + "\n";
  // Event ring replay (the last 24 watch/unwatch/pop lifecycle entries): the
  // on-demand dump path answers "who touched the watcher registrations"
  // without needing a crash - the hang-state wedge diagnosis reads this.
  {
    uint64_t end = gEvRingIdx.load(std::memory_order_relaxed);
    uint64_t start = end > 24 ? end - 24 : 0;
    out += "  Event ring (last " + std::to_string(end - start) + "):\n";
    for (uint64_t i = start; i < end; ++i) {
      const EvRingRec &r = gEvRing[i & 1023];
      char rbuf[128];
      std::snprintf(rbuf, sizeof(rbuf), "    ring[%llu] tag=%llu a=%llu b=%llu c=%llu\n",
                    (unsigned long long)(i - start), (unsigned long long)r.tag, (unsigned long long)r.a,
                    (unsigned long long)r.b, (unsigned long long)r.c);
      out += rbuf;
    }
  }
  return out;
}

// write(2)-class stderr emit for the crash dump: on POSIX write(2) is
// async-signal-safe, which the abort/segv context requires. Windows has no
// POSIX signal context (crash reporting runs under SEH), so the CRT _write
// on the stderr handle is the direct analog. Forwarded to the shared crash
// emitter so every line also lands in the timestamped crash-dump file.
static void CrashWrite(const char *buf, size_t len) {
#ifdef _WIN32
  (void)!_write(STDERR_FILENO, buf, static_cast<unsigned>(len));
#else
  lang::vm::CrashEmit(buf, len);
#endif
}

// Crash forensics entry (called from the runtime's abort/segv handlers):
// async-signal context only tolerates write(2)-class calls, so build the
// report with snprintf into a stack buffer instead of std::string.
void lang::LangEventLoopCrashDump(void) {
  char buf[512];
  void *cb = gDispatchingTimerCb.load(std::memory_order_relaxed);
  const uint64_t dispatchId = gDispatchingTimerId.load(std::memory_order_relaxed);
  if (cb != nullptr) {
    // A timer callback is mid-invoke on some thread right now: ctx/cb name
    // the callback that was executing when the crash hit.
    std::snprintf(
      buf, sizeof(buf), "[CRASH] dispatching timer (in-flight): ctx=%p cb=%p id=%llu deadlineMs=%llu nowMs=%llu\n",
      gDispatchingTimerCtx.load(std::memory_order_relaxed), cb, (unsigned long long)dispatchId,
      (unsigned long long)gDispatchingTimerDeadline.load(std::memory_order_relaxed), (unsigned long long)NowMsSteady());
  } else if (dispatchId != 0) {
    // ctx/cb are cleared after the callback returns while the id is kept
    // (DispatchFiringTimers), so a null pair with a non-null id means the
    // LAST dispatch COMPLETED - it does not name a callback that crashed.
    std::snprintf(buf, sizeof(buf),
                  "[CRASH] dispatching timer (none in-flight; id=%llu deadlineMs=%llu completed): ctx/cb cleared "
                  "post-invoke\n",
                  (unsigned long long)dispatchId,
                  (unsigned long long)gDispatchingTimerDeadline.load(std::memory_order_relaxed));
  } else {
    std::snprintf(buf, sizeof(buf), "[CRASH] dispatching timer: none since start\n");
  }
  CrashWrite(buf, strlen(buf));
#ifndef _WIN32
  if (cb != nullptr) {
    Dl_info info = {};
    if (dladdr(cb, &info) != 0 && info.dli_sname != nullptr) {
      std::snprintf(buf, sizeof(buf), "[CRASH] dispatching timer symbol: %s (%s)\n", info.dli_sname,
                    info.dli_fname != nullptr ? info.dli_fname : "?");
    } else {
      std::snprintf(buf, sizeof(buf), "[CRASH] dispatching timer symbol: <unknown> image=%p\n", info.dli_fbase);
    }
    CrashWrite(buf, strlen(buf));
  }
#endif
  // Event ring: last 48 entries, oldest first.
  {
    uint64_t end = gEvRingIdx.load(std::memory_order_relaxed);
    uint64_t start = end > 48 ? end - 48 : 0;
    for (uint64_t i = start; i < end; ++i) {
      const EvRingRec &r = gEvRing[i & 1023];
      std::snprintf(buf, sizeof(buf), "[CRASH] ev[%llu] tag=%llu a=%llu b=%llu c=%llu\n",
                    (unsigned long long)(i - start), (unsigned long long)r.tag, (unsigned long long)r.a,
                    (unsigned long long)r.b, (unsigned long long)r.c);
      CrashWrite(buf, strlen(buf));
    }
  }
  // Peek, never create: the crash dump must not lazily construct the default
  // singleton (signal-unsafe allocation, and a loop born here is orphaned
  // once VM::InitEventLoop installs its own loop as the default). When the
  // dump runs before any loop exists, DumpEventLoopState(nullptr) prints the
  // "(no event loop)" placeholder.
  std::string state = lang::DumpEventLoopState(lang::PeekDefaultEventLoop());
  if (!state.empty()) {
    CrashWrite(state.data(), state.size());
  }
}
