#include "event_loop.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#pragma comment(lib, "ws2_32.lib")

#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#endif

static long long TimeMs() {
  LARGE_INTEGER freq, cnt;
  QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&cnt);
  return cnt.QuadPart * 1000LL / freq.QuadPart;
}

struct SocketPair {
  SOCKET server;
  SOCKET client;
};

static SocketPair CreateTcpPair() {
  SOCKET listenSock = socket(AF_INET, SOCK_STREAM, 0);
  assert(listenSock != INVALID_SOCKET);

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  int r = bind(listenSock, (struct sockaddr *)&addr, sizeof(addr));
  assert(r == 0);
  r = listen(listenSock, 1);
  assert(r == 0);

  int addrLen = sizeof(addr);
  r = getsockname(listenSock, (struct sockaddr *)&addr, &addrLen);
  assert(r == 0);

  SOCKET clientSock = socket(AF_INET, SOCK_STREAM, 0);
  assert(clientSock != INVALID_SOCKET);
  connect(clientSock, (struct sockaddr *)&addr, sizeof(addr));

  SOCKET serverSock = accept(listenSock, nullptr, nullptr);
  assert(serverSock != INVALID_SOCKET);

  closesocket(listenSock);
  return {serverSock, clientSock};
}
#else
#include <fcntl.h>
#include <pthread.h>
#include <sys/time.h>
#include <unistd.h>

static long TimeMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return tv.tv_sec * 1000 + tv.tv_usec / 1000;
}
#endif

using namespace lang;

// --- Test 1: Run + Stop ---
static void DoRun(void *arg) {
  EventLoop *loop = static_cast<EventLoop *>(arg);
  RunEventLoop(loop);
}

static bool TestRunStop() {
  EventLoop *loop = NewEventLoop();
  assert(loop != nullptr);

  std::thread t(DoRun, loop);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  StopEventLoop(loop);

  t.join();
  FreeEventLoop(loop);
  printf("  [PASS] Run + Stop\n");
  return true;
}

// --- Test 2: Timer ---
static bool g_timerFired = false;
static void OnTimer(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_timerFired = true;
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

static bool TestTimer() {
  EventLoop *loop = NewEventLoop();
  g_timerFired = false;

  long long start = TimeMs();
  void *timer = AddTimer(loop, 100, OnTimer, loop);
  assert(timer != nullptr);

  RunEventLoop(loop);

  long long elapsed = TimeMs() - start;
  assert(g_timerFired);
  assert(elapsed >= 80 && elapsed <= 500);

  FreeEventLoop(loop);
  printf("  [PASS] Timer (elapsed=%lldms)\n", (long long)elapsed);
  return true;
}

// --- Test 3: Fd watch ---
static bool g_fdFired = false;

#ifdef _WIN32
static SocketPair g_pair3;
static void OnFdRead(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_fdFired = true;
  char buf[64];
  int n = recv(fd, buf, sizeof(buf), 0);
  assert(n >= 0);
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

static bool TestFdWatch() {
  EventLoop *loop = NewEventLoop();
  g_fdFired = false;
  g_pair3 = CreateTcpPair();

  WatchFd(loop, (int)g_pair3.server, kEventRead, OnFdRead, loop);

  std::thread t([loop]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    send(g_pair3.client, "hello", 5, 0);
  });

  RunEventLoop(loop);

  t.join();
  assert(g_fdFired);

  UnwatchFd(loop, (int)g_pair3.server);
  closesocket(g_pair3.server);
  closesocket(g_pair3.client);
  FreeEventLoop(loop);
  printf("  [PASS] Fd watch\n");
  return true;
}
#else
static int g_pipeReadFd = -1;
static void OnFdRead(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_fdFired = true;
  char buf[64];
  assert(read(fd, buf, sizeof(buf)) >= 0);
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

static bool TestFdWatch() {
  EventLoop *loop = NewEventLoop();
  g_fdFired = false;

  int pipeFd[2];
  assert(pipe(pipeFd) == 0);
  g_pipeReadFd = pipeFd[0];

  WatchFd(loop, pipeFd[0], kEventRead, OnFdRead, loop);

  std::thread t([loop, pipeFd]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    assert(write(pipeFd[1], "hello", 5) == 5);
  });

  RunEventLoop(loop);

  t.join();
  assert(g_fdFired);

  UnwatchFd(loop, pipeFd[0]);
  close(pipeFd[0]);
  close(pipeFd[1]);
  FreeEventLoop(loop);
  printf("  [PASS] Fd watch\n");
  return true;
}
#endif

// --- Test 4: PostCallback ---
static bool g_postExecuted = false;
static void OnPosted(void *ctx) {
  (void)ctx;
  g_postExecuted = true;
}

static bool TestPostCallback() {
  EventLoop *loop = NewEventLoop();
  g_postExecuted = false;

  std::thread t([loop]() { RunEventLoop(loop); });

  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  PostCallback(loop, OnPosted, nullptr);

  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  StopEventLoop(loop);

  t.join();
  assert(g_postExecuted);

  FreeEventLoop(loop);
  printf("  [PASS] PostCallback\n");
  return true;
}

// --- Test 5: Multi-event (Timer + Fd watch together) ---
static bool g_multiTimerFired = false;
static bool g_multiFdFired = false;
static int g_multiCount = 0;

#ifdef _WIN32
static SocketPair g_pair5;
static void OnMultiTimer(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_multiTimerFired = true;
  ++g_multiCount;
  if (g_multiCount >= 2) {
    EventLoop *loop = static_cast<EventLoop *>(ctx);
    StopEventLoop(loop);
  }
}

static void OnMultiFdRead(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_multiFdFired = true;
  char buf[64];
  int n = recv(fd, buf, sizeof(buf), 0);
  assert(n >= 0);
  ++g_multiCount;
  if (g_multiCount >= 2) {
    EventLoop *loop = static_cast<EventLoop *>(ctx);
    StopEventLoop(loop);
  }
}

static bool TestMultiEvent() {
  EventLoop *loop = NewEventLoop();
  g_multiTimerFired = false;
  g_multiFdFired = false;
  g_multiCount = 0;
  g_pair5 = CreateTcpPair();

  WatchFd(loop, (int)g_pair5.server, kEventRead, OnMultiFdRead, loop);
  AddTimer(loop, 50, OnMultiTimer, loop);

  std::thread t([loop]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    send(g_pair5.client, "data", 4, 0);
  });

  RunEventLoop(loop);

  t.join();
  assert(g_multiTimerFired);
  assert(g_multiFdFired);

  UnwatchFd(loop, (int)g_pair5.server);
  closesocket(g_pair5.server);
  closesocket(g_pair5.client);
  FreeEventLoop(loop);
  printf("  [PASS] Multi-event (timer + fd)\n");
  return true;
}
#else
static void OnMultiTimer(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_multiTimerFired = true;
  ++g_multiCount;
  if (g_multiCount >= 2) {
    EventLoop *loop = static_cast<EventLoop *>(ctx);
    StopEventLoop(loop);
  }
}

static void OnMultiFdRead(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_multiFdFired = true;
  char buf[64];
  assert(read(fd, buf, sizeof(buf)) >= 0);
  ++g_multiCount;
  if (g_multiCount >= 2) {
    EventLoop *loop = static_cast<EventLoop *>(ctx);
    StopEventLoop(loop);
  }
}

static bool TestMultiEvent() {
  EventLoop *loop = NewEventLoop();
  g_multiTimerFired = false;
  g_multiFdFired = false;
  g_multiCount = 0;

  int pipeFd[2];
  assert(pipe(pipeFd) == 0);

  WatchFd(loop, pipeFd[0], kEventRead, OnMultiFdRead, loop);
  AddTimer(loop, 50, OnMultiTimer, loop);

  std::thread t([loop, pipeFd]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    assert(write(pipeFd[1], "data", 4) == 4);
  });

  RunEventLoop(loop);

  t.join();
  assert(g_multiTimerFired);
  assert(g_multiFdFired);

  UnwatchFd(loop, pipeFd[0]);
  close(pipeFd[0]);
  close(pipeFd[1]);
  FreeEventLoop(loop);
  printf("  [PASS] Multi-event (timer + fd)\n");
  return true;
}
#endif

// --- Test 6: Default singleton ---
static bool TestDefaultSingleton() {
  EventLoop *loop1 = GetDefaultEventLoop();
  EventLoop *loop2 = GetDefaultEventLoop();
  assert(loop1 != nullptr);
  assert(loop1 == loop2);
  printf("  [PASS] Default singleton\n");
  return true;
}

// --- Test 7: DelTimer before firing ---
static bool g_delTimerFired = false;
static void OnDelTimer(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_delTimerFired = true;
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

static bool TestDelTimer() {
  EventLoop *loop = NewEventLoop();

  void *timer = AddTimer(loop, 500, OnDelTimer, loop);
  assert(timer != nullptr);

  DelTimer(loop, timer);

  g_delTimerFired = false;
  void *shortTimer = AddTimer(loop, 50, OnDelTimer, loop);
  assert(shortTimer != nullptr);

  RunEventLoop(loop);
  assert(g_delTimerFired);

  FreeEventLoop(loop);
  printf("  [PASS] DelTimer\n");
  return true;
}

// --- Test 8: Stdin watch with redirected pipe ---
static bool g_stdinFired = false;
static bool g_timeoutFired = false;

static void OnStdinTimeout(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_timeoutFired = true;
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

#ifdef _WIN32
static void OnStdinRead(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_stdinFired = true;
  char buf[64];
  int n = _read(fd, buf, sizeof(buf));
  assert(n >= 0);
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

static bool TestStdinWatch() {
  EventLoop *loop = NewEventLoop();
  g_stdinFired = false;
  g_timeoutFired = false;

  HANDLE hRead, hWrite;
  BOOL ok = CreatePipe(&hRead, &hWrite, NULL, 0);
  assert(ok);

  int readFd = _open_osfhandle((intptr_t)hRead, _O_RDONLY | _O_BINARY);
  assert(readFd >= 0);

  int oldStdin = _dup(STDIN_FILENO);
  assert(oldStdin >= 0);
  assert(_dup2(readFd, STDIN_FILENO) == 0);
  _close(readFd);

  int r = WatchFd(loop, STDIN_FILENO, kEventRead, OnStdinRead, loop);
  assert(r == 0);

  void *timer = AddTimer(loop, 1000, OnStdinTimeout, loop);
  assert(timer != nullptr);

  std::thread t([hWrite]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    DWORD written;
    WriteFile(hWrite, "hello", 5, &written, NULL);
    CloseHandle(hWrite);
  });

  RunEventLoop(loop);

  t.join();

  _dup2(oldStdin, STDIN_FILENO);
  _close(oldStdin);
  CloseHandle(hRead);

  UnwatchFd(loop, STDIN_FILENO);
  FreeEventLoop(loop);

  if (g_stdinFired) {
    printf("  [PASS] Stdin watch (stdin callback fired)\n");
    return true;
  }
  printf("  [FAIL] Stdin watch: timer expired, stdin never fired (WSAPoll cannot poll stdin fd 0)\n");
  return false;
}
#else
static void OnStdinRead(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_stdinFired = true;
  char buf[64];
  assert(read(fd, buf, sizeof(buf)) >= 0);
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

static bool TestStdinWatch() {
  EventLoop *loop = NewEventLoop();
  g_stdinFired = false;
  g_timeoutFired = false;

  int pipeFd[2];
  assert(pipe(pipeFd) == 0);

  int oldStdin = dup(STDIN_FILENO);
  assert(oldStdin >= 0);
  assert(dup2(pipeFd[0], STDIN_FILENO) >= 0);
  close(pipeFd[0]);

  int r = WatchFd(loop, STDIN_FILENO, kEventRead, OnStdinRead, loop);
  assert(r == 0);

  void *timer = AddTimer(loop, 1000, OnStdinTimeout, loop);
  assert(timer != nullptr);

  std::thread t([pipeFd]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    assert(write(pipeFd[1], "hello", 5) == 5);
    close(pipeFd[1]);
  });

  RunEventLoop(loop);

  t.join();

  dup2(oldStdin, STDIN_FILENO);
  close(oldStdin);

  UnwatchFd(loop, STDIN_FILENO);
  FreeEventLoop(loop);

  if (g_stdinFired) {
    printf("  [PASS] Stdin watch\n");
    return true;
  }
  printf("  [FAIL] Stdin watch: timer expired, stdin callback never fired\n");
  return false;
}
#endif

// --- Test 9: Posted callback + one-shot timers delivered in the same batch ---
// Regression for a whole-process freeze seen in the REPL: a kqueue batch that
// contained the loop's own postPipe event followed by expired one-shot
// EVFILT_TIMER events used to break out of the dispatch loop after the
// postPipe branch, discarding the timer events queued behind it. One-shot
// timers never re-fire (the kernel filter deletes itself when it fires), so
// every timer waiter stranded forever and all time.sleep-driven coroutines
// died at once while fd-driven ones kept running.
//
// Repro recipe: post FIRST (postPipe readable), then arm one-shot timers that
// expire while the loop is NOT yet running, so their events queue behind the
// postPipe event in one kevent batch; a single RunEventLoop pass must dispatch
// all of them.
static bool g_batchPostExecuted = false;
static int g_batchTimerAFired = 0;
static int g_batchTimerBFired = 0;

static void OnBatchTimerA(void *ctx, int fd, uint32_t events) {
  (void)ctx;
  (void)fd;
  (void)events;
  ++g_batchTimerAFired;
}

static void OnBatchTimerB(void *ctx, int fd, uint32_t events) {
  (void)ctx;
  (void)fd;
  (void)events;
  ++g_batchTimerBFired;
}

static void OnBatchPosted(void *ctx) {
  (void)ctx;
  g_batchPostExecuted = true;
}

static bool TestPostCallbackWithTimers() {
  for (int round = 0; round < 5; ++round) {
    EventLoop *loop = NewEventLoop();
    g_batchPostExecuted = false;
    g_batchTimerAFired = 0;
    g_batchTimerBFired = 0;

    PostCallback(loop, OnBatchPosted, nullptr);
    void *timerA = AddTimer(loop, 30, OnBatchTimerA, loop);
    void *timerB = AddTimer(loop, 60, OnBatchTimerB, loop);
    assert(timerA != nullptr);
    assert(timerB != nullptr);

    // Let the posted event and both one-shot timers become ready before the
    // loop runs, forcing one kevent batch to carry all three.
    std::this_thread::sleep_for(std::chrono::milliseconds(120));

    RunEventLoop(loop);

    bool ok = g_batchPostExecuted && g_batchTimerAFired == 1 && g_batchTimerBFired == 1;
    FreeEventLoop(loop);
    if (!ok) {
      printf("  [FAIL] PostCallbackWithTimers (round %d): post=%d timerA=%d timerB=%d\n", round,
             g_batchPostExecuted ? 1 : 0, g_batchTimerAFired, g_batchTimerBFired);
      return false;
    }
  }
  printf("  [PASS] PostCallbackWithTimers\n");
  return true;
}

// --- Test 10: Stale-timer detection (watchdog trigger source) ---
static bool TestHasStaleTimer() {
  uint64_t id = 0;
  uint64_t deadline = 0;

  // Fresh loop: no timers, no staleness.
  {
    EventLoop *loop = NewEventLoop();
    if (HasStaleTimer(loop, 50, &id, &deadline)) {
      printf("  [FAIL] HasStaleTimer: fresh loop reported a stale timer\n");
      FreeEventLoop(loop);
      return false;
    }
    FreeEventLoop(loop);
  }

  // An expired-but-undispatched one-shot timer must be reported once its
  // deadline is older than the staleness threshold, and must clear after the
  // timer is dispatched.
  {
    EventLoop *loop = NewEventLoop();
    g_batchTimerAFired = 0;
    AddTimer(loop, 30, OnBatchTimerA, loop);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    if (!HasStaleTimer(loop, 50, &id, &deadline)) {
      printf("  [FAIL] HasStaleTimer: expired undispatched timer not reported\n");
      FreeEventLoop(loop);
      return false;
    }
    RunEventLoop(loop);
    if (g_batchTimerAFired != 1) {
      printf("  [FAIL] HasStaleTimer: dispatched timer did not fire\n");
      FreeEventLoop(loop);
      return false;
    }
    if (HasStaleTimer(loop, 50, &id, &deadline)) {
      printf("  [FAIL] HasStaleTimer: staleness not cleared after dispatch\n");
      FreeEventLoop(loop);
      return false;
    }
    FreeEventLoop(loop);
  }

  printf("  [PASS] HasStaleTimer\n");
  return true;
}

// --- Main ---
int main() {
#ifdef _WIN32
  WSADATA wsa;
  int r = WSAStartup(MAKEWORD(2, 2), &wsa);
  assert(r == 0);
#endif

  setvbuf(stdout, NULL, _IONBF, 0);
  printf("lang::EventLoop unit tests:\n");
  int passed = 0;
  int total = 10;

  if (TestRunStop()) {
    ++passed;
  }
  if (TestTimer()) {
    ++passed;
  }
  if (TestFdWatch()) {
    ++passed;
  }
  if (TestPostCallback()) {
    ++passed;
  }
  if (TestMultiEvent()) {
    ++passed;
  }
  if (TestDefaultSingleton()) {
    ++passed;
  }
  if (TestDelTimer()) {
    ++passed;
  }
  if (TestStdinWatch()) {
    ++passed;
  }
  if (TestPostCallbackWithTimers()) {
    ++passed;
  }
  if (TestHasStaleTimer()) {
    ++passed;
  }

  printf("\n%d/%d tests passed\n", passed, total);

#ifdef _WIN32
  WSACleanup();
#endif

  if (passed < total) {
    fprintf(stderr, "FAIL: %d tests failed\n", total - passed);
    return 1;
  }
  printf("ALL lang::EventLoop tests passed\n");
  return 0;
}
