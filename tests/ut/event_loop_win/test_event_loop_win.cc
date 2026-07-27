#include "event_loop.h"

#include <cassert>
#include <cstdio>
#include <thread>
#include <chrono>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#pragma comment(lib, "ws2_32.lib")

using namespace lang;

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

static void RunThread(void *arg) {
  EventLoop *loop = static_cast<EventLoop *>(arg);
  RunEventLoop(loop);
}

static bool TestRunStop() {
  EventLoop *loop = NewEventLoop();
  assert(loop != nullptr);

  std::thread t(RunThread, loop);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  StopEventLoop(loop);

  t.join();
  FreeEventLoop(loop);
  printf("  [PASS] Run + Stop\n");
  return true;
}

static bool g_timerFired2 = false;
static void OnTimer2(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_timerFired2 = true;
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

static bool TestTimer() {
  EventLoop *loop = NewEventLoop();
  g_timerFired2 = false;

  long long start = TimeMs();
  void *timer = AddTimer(loop, 100, OnTimer2, loop);
  assert(timer != nullptr);

  RunEventLoop(loop);

  long long elapsed = TimeMs() - start;
  assert(g_timerFired2);
  assert(elapsed >= 80 && elapsed <= 500);

  FreeEventLoop(loop);
  printf("  [PASS] Timer (elapsed=%lldms)\n", elapsed);
  return true;
}

static bool g_fdFired3 = false;
static SocketPair g_pair3;
static void OnFdRead3(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_fdFired3 = true;
  char buf[64];
  int n = recv(fd, buf, sizeof(buf), 0);
  assert(n >= 0);
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

static bool TestFdWatch() {
  EventLoop *loop = NewEventLoop();
  g_fdFired3 = false;
  g_pair3 = CreateTcpPair();

  WatchFd(loop, (int)g_pair3.server, kEventRead, OnFdRead3, loop);

  std::thread t([loop]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    send(g_pair3.client, "hello", 5, 0);
  });

  RunEventLoop(loop);

  t.join();
  assert(g_fdFired3);

  UnwatchFd(loop, (int)g_pair3.server);
  closesocket(g_pair3.server);
  closesocket(g_pair3.client);
  FreeEventLoop(loop);
  printf("  [PASS] Fd watch\n");
  return true;
}

static bool g_postExecuted4 = false;
static void OnPosted4(void *ctx) {
  (void)ctx;
  g_postExecuted4 = true;
}

static bool TestPostCallback() {
  EventLoop *loop = NewEventLoop();
  g_postExecuted4 = false;

  std::thread t([loop]() { RunEventLoop(loop); });

  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  PostCallback(loop, OnPosted4, nullptr);

  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  StopEventLoop(loop);

  t.join();
  assert(g_postExecuted4);

  FreeEventLoop(loop);
  printf("  [PASS] PostCallback\n");
  return true;
}

static bool g_multiTimerFired5 = false;
static bool g_multiFdFired5 = false;
static int g_multiCount5 = 0;
static SocketPair g_pair5;

static void OnMultiTimer5(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_multiTimerFired5 = true;
  g_multiCount5++;
  if (g_multiCount5 >= 2) {
    EventLoop *loop = static_cast<EventLoop *>(ctx);
    StopEventLoop(loop);
  }
}

static void OnMultiFdRead5(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_multiFdFired5 = true;
  char buf[64];
  int n = recv(fd, buf, sizeof(buf), 0);
  assert(n >= 0);
  g_multiCount5++;
  if (g_multiCount5 >= 2) {
    EventLoop *loop = static_cast<EventLoop *>(ctx);
    StopEventLoop(loop);
  }
}

static bool TestMultiEvent() {
  EventLoop *loop = NewEventLoop();
  g_multiTimerFired5 = false;
  g_multiFdFired5 = false;
  g_multiCount5 = 0;
  g_pair5 = CreateTcpPair();

  WatchFd(loop, (int)g_pair5.server, kEventRead, OnMultiFdRead5, loop);
  AddTimer(loop, 50, OnMultiTimer5, loop);

  std::thread t([loop]() {
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    send(g_pair5.client, "data", 4, 0);
  });

  RunEventLoop(loop);

  t.join();
  assert(g_multiTimerFired5);
  assert(g_multiFdFired5);

  UnwatchFd(loop, (int)g_pair5.server);
  closesocket(g_pair5.server);
  closesocket(g_pair5.client);
  FreeEventLoop(loop);
  printf("  [PASS] Multi-event (timer + fd)\n");
  return true;
}

static bool TestDefaultSingleton() {
  EventLoop *loop1 = GetDefaultEventLoop();
  EventLoop *loop2 = GetDefaultEventLoop();
  assert(loop1 != nullptr);
  assert(loop1 == loop2);
  printf("  [PASS] Default singleton\n");
  return true;
}

static bool g_timerFired7 = false;
static void OnTimer7(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_timerFired7 = true;
  EventLoop *loop = static_cast<EventLoop *>(ctx);
  StopEventLoop(loop);
}

static bool TestDelTimer() {
  EventLoop *loop = NewEventLoop();

  void *timer = AddTimer(loop, 500, OnTimer7, loop);
  assert(timer != nullptr);
  DelTimer(loop, timer);

  g_timerFired7 = false;
  void *shortTimer = AddTimer(loop, 50, OnTimer7, loop);
  assert(shortTimer != nullptr);

  RunEventLoop(loop);
  assert(g_timerFired7);

  FreeEventLoop(loop);
  printf("  [PASS] DelTimer\n");
  return true;
}

#endif  // _WIN32

int main() {
#ifdef _WIN32
  WSADATA wsa;
  int r = WSAStartup(MAKEWORD(2, 2), &wsa);
  assert(r == 0);

  printf("lang::EventLoop unit tests (Windows):\n");
  int passed = 0;
  int total = 7;

  if (TestRunStop()) passed++;
  if (TestTimer()) passed++;
  if (TestFdWatch()) passed++;
  if (TestPostCallback()) passed++;
  if (TestMultiEvent()) passed++;
  if (TestDefaultSingleton()) passed++;
  if (TestDelTimer()) passed++;

  printf("\n%d/%d tests passed\n", passed, total);
  WSACleanup();
  if (passed < total) {
    fprintf(stderr, "FAIL: %d tests failed\n", total - passed);
    return 1;
  }
  printf("ALL lang::EventLoop tests passed\n");
  return 0;
#else
  printf("lang::EventLoop unit tests (Windows): skipped (not Windows)\n");
  return 0;
#endif
}
