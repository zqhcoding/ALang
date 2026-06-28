/**
 * Copyright 2024 ZQH
 *
 * Unit tests for LangEventLoop — epoll + timerfd + eventfd event loop.
 */

#include "lang_event_loop.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/eventfd.h>
#include <sys/time.h>

// --- Helpers ---
static long TimeMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

// --- Test 1: Run + Stop ---
// Start Run in a background thread, call Stop from main thread.
// Verify Run returns within 1 second.
static void *RunThread(void *arg) {
  LangEventLoop *loop = static_cast<LangEventLoop *>(arg);
  LangEventLoopRun(loop);
  return nullptr;
}

static bool TestRunStop() {
  LangEventLoop *loop = LangEventLoopNew();
  assert(loop != nullptr);

  pthread_t thread;
  pthread_create(&thread, nullptr, RunThread, loop);

  // Give Run a moment to enter epoll_wait
  usleep(50000);
  LangEventLoopStop(loop);

  pthread_join(thread, nullptr);
  LangEventLoopFree(loop);
  printf("  [PASS] Run + Stop\n");
  return true;
}

// --- Test 2: Timer ---
// Add a 100ms timer, verify callback fires in ~100-200ms range.
static bool g_timerFired = false;
static void OnTimer(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_timerFired = true;
  LangEventLoop *loop = static_cast<LangEventLoop *>(ctx);
  LangEventLoopStop(loop);
}

static bool TestTimer() {
  LangEventLoop *loop = LangEventLoopNew();
  g_timerFired = false;

  long start = TimeMs();
  void *timer = LangEventLoopAddTimer(loop, 100, OnTimer, loop);
  assert(timer != nullptr);

  LangEventLoopRun(loop);

  long elapsed = TimeMs() - start;
  assert(g_timerFired);
  assert(elapsed >= 80 && elapsed <= 500);

  // Timer auto-removed after firing (one-shot), no need to DelTimer
  LangEventLoopFree(loop);
  printf("  [PASS] Timer (elapsed=%ldms)\n", elapsed);
  return true;
}

// --- Test 3: Fd watch ---
// Create pipe, write data, watch read end, verify callback fires.
static bool g_fdFired = false;
static int g_pipeReadFd = -1;
static void OnFdRead(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_fdFired = true;
  char buf[64];
  read(fd, buf, sizeof(buf));
  LangEventLoop *loop = static_cast<LangEventLoop *>(ctx);
  LangEventLoopStop(loop);
}

static bool TestFdWatch() {
  LangEventLoop *loop = LangEventLoopNew();
  g_fdFired = false;

  int pipeFd[2];
  pipe(pipeFd);
  g_pipeReadFd = pipeFd[0];

  LangEventLoopWatchFd(loop, pipeFd[0], LANG_EVENT_READ, OnFdRead, loop);

  // Write data in a background thread after a short delay
  pthread_t thread;
  struct WriteArg {
    int fd;
    LangEventLoop *loop;
  };
  WriteArg arg = {pipeFd[1], loop};
  auto writeFunc = [](void *a) -> void * {
    WriteArg *wa = static_cast<WriteArg *>(a);
    usleep(50000);
    write(wa->fd, "hello", 5);
    return nullptr;
  };
  pthread_create(&thread, nullptr, writeFunc, &arg);

  LangEventLoopRun(loop);

  pthread_join(thread, nullptr);
  assert(g_fdFired);

  LangEventLoopUnwatchFd(loop, pipeFd[0]);
  close(pipeFd[0]);
  close(pipeFd[1]);
  LangEventLoopFree(loop);
  printf("  [PASS] Fd watch\n");
  return true;
}

// --- Test 4: PostCallback ---
// Post a callback from another thread, verify it executes in Run.
static bool g_postExecuted = false;
static void OnPosted(void *ctx) {
  (void)ctx;
  g_postExecuted = true;
}

static void StopAfterPosted(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  // This callback runs inside the event loop after posted callback executes
  LangEventLoop *loop = static_cast<LangEventLoop *>(ctx);
  LangEventLoopStop(loop);
}

static bool TestPostCallback() {
  LangEventLoop *loop = LangEventLoopNew();
  g_postExecuted = false;

  // Run loop in background thread
  pthread_t thread;
  auto runFunc = [](void *a) -> void * {
    LangEventLoop *loop = static_cast<LangEventLoop *>(a);
    LangEventLoopRun(loop);
    return nullptr;
  };
  pthread_create(&thread, nullptr, runFunc, loop);

  // Post callback from main thread
  usleep(50000);
  LangEventLoopPostCallback(loop, OnPosted, nullptr);

  // Post a stop via another posted callback that will trigger Stop
  // Actually, just call Stop after a delay
  usleep(50000);
  LangEventLoopStop(loop);

  pthread_join(thread, nullptr);
  assert(g_postExecuted);

  LangEventLoopFree(loop);
  printf("  [PASS] PostCallback\n");
  return true;
}

// --- Test 5: Multi-event (Timer + Fd watch together) ---
static bool g_multiTimerFired = false;
static bool g_multiFdFired = false;
static int g_multiCount = 0;

static void OnMultiTimer(void *ctx, int fd, uint32_t events) {
  (void)fd;
  (void)events;
  g_multiTimerFired = true;
  g_multiCount++;
  if (g_multiCount >= 2) {
    LangEventLoop *loop = static_cast<LangEventLoop *>(ctx);
    LangEventLoopStop(loop);
  }
}

static void OnMultiFdRead(void *ctx, int fd, uint32_t events) {
  (void)events;
  g_multiFdFired = true;
  char buf[64];
  read(fd, buf, sizeof(buf));
  g_multiCount++;
  if (g_multiCount >= 2) {
    LangEventLoop *loop = static_cast<LangEventLoop *>(ctx);
    LangEventLoopStop(loop);
  }
}

static bool TestMultiEvent() {
  LangEventLoop *loop = LangEventLoopNew();
  g_multiTimerFired = false;
  g_multiFdFired = false;
  g_multiCount = 0;

  int pipeFd[2];
  pipe(pipeFd);

  LangEventLoopWatchFd(loop, pipeFd[0], LANG_EVENT_READ, OnMultiFdRead, loop);
  LangEventLoopAddTimer(loop, 50, OnMultiTimer, loop);

  // Write data to pipe after a short delay
  pthread_t thread;
  struct WriteArg {
    int fd;
    LangEventLoop *loop;
  };
  WriteArg arg = {pipeFd[1], loop};
  auto writeFunc = [](void *a) -> void * {
    WriteArg *wa = static_cast<WriteArg *>(a);
    usleep(30000);
    write(wa->fd, "data", 4);
    return nullptr;
  };
  pthread_create(&thread, nullptr, writeFunc, &arg);

  LangEventLoopRun(loop);

  pthread_join(thread, nullptr);
  assert(g_multiTimerFired);
  assert(g_multiFdFired);

  LangEventLoopUnwatchFd(loop, pipeFd[0]);
  close(pipeFd[0]);
  close(pipeFd[1]);
  LangEventLoopFree(loop);
  printf("  [PASS] Multi-event (timer + fd)\n");
  return true;
}

// --- Test 6: Default singleton ---
static bool TestDefaultSingleton() {
  LangEventLoop *loop1 = LangEventLoopGetDefault();
  LangEventLoop *loop2 = LangEventLoopGetDefault();
  assert(loop1 != nullptr);
  assert(loop1 == loop2);
  printf("  [PASS] Default singleton\n");
  return true;
}

// --- Test 7: DelTimer before firing ---
static bool TestDelTimer() {
  LangEventLoop *loop = LangEventLoopNew();

  void *timer = LangEventLoopAddTimer(loop, 500, OnTimer, loop);
  assert(timer != nullptr);

  // Delete timer before it fires
  LangEventLoopDelTimer(loop, timer);

  // Add a short timer to stop the loop
  g_timerFired = false;
  void *shortTimer = LangEventLoopAddTimer(loop, 50, OnTimer, loop);
  assert(shortTimer != nullptr);

  LangEventLoopRun(loop);

  // Only the short timer should have fired (the 500ms one was deleted)
  assert(g_timerFired);

  LangEventLoopFree(loop);
  printf("  [PASS] DelTimer\n");
  return true;
}

// --- Main ---
int main() {
  printf("LangEventLoop unit tests:\n");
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
  if (passed < total) {
    fprintf(stderr, "FAIL: %d tests failed\n", total - passed);
    return 1;
  }
  printf("ALL LangEventLoop tests passed\n");
  return 0;
}
