/**
 * Copyright 2024 ZQH
 *
 * lang::EventLoop — A minimal, self-hosted event loop for A-Lang.
 * Uses epoll + timerfd + eventfd on Linux, kqueue on macOS, WSAPoll on Windows.
 * No third-party dependency.
 *
 * Provides: fd watching, one-shot timers, thread-safe callback posting,
 * and run/stop lifecycle. This is the unified I/O scheduling foundation
 * for both stdin and network CoroBlock in the A-Lang VM.
 */

#ifndef __LANG_EVENT_LOOP_H__
#define __LANG_EVENT_LOOP_H__

#include <stdint.h>

// Visibility macro: export symbol from .so with default visibility
#if (defined(_WIN32) || defined(__WIN32__) || defined(WIN32) || defined(__CYGWIN__))
#define LANG_EV_API __declspec(dllexport)
#else
#define LANG_EV_API __attribute__((visibility("default")))
#endif

namespace lang {

// Event flags (compatible with EPOLLIN/EPOLLOUT)
constexpr uint32_t kEventRead = 0x001;
constexpr uint32_t kEventWrite = 0x004;
constexpr uint32_t kEventError = 0x008;

// Callback types
using EventCallback = void (*)(void *ctx, int fd, uint32_t events);
using PostedCallback = void (*)(void *ctx);

// Opaque event loop handle
struct EventLoop;

// Debug log sink for event-loop/coroutine scheduling tracing. Formats a line and
// writes it to both stderr and a log file in the process working directory
// (event_loop_debug.log), so the trace is still captured when stdout/stderr are
// not visible (e.g. a REPL). Enabled via the DEBUG_EVENT_LOOP switch in the .cc
// files; this function is a no-op when the switch is off.
void EventLoopDebugLog(const char *fmt, ...);

// --- Lifecycle ---
EventLoop *NewEventLoop(void);
void FreeEventLoop(EventLoop *loop);

// --- Query ---
// Check if the loop has any externally-registered watchers or timers.
bool HasWatchers(EventLoop *loop);

// --- Run/Stop ---
void RunEventLoop(EventLoop *loop);
void StopEventLoop(EventLoop *loop);
// Clear the stopped flag so direct non-blocking helpers (PollStdinOnce) can
// service watchers again between RunEventLoop invocations. StdinReadyCallback
// stops the loop after every firing; a caller that polls outside of
// RunEventLoop must reset this first or every poll early-returns.
void ResetEventLoopStop(EventLoop *loop);

// Non-blocking single-shot stdin check (Windows): fires the stdin watcher
// callback when the pipe has readable bytes or CONIN$ has pending records.
// Safe to call from the VM's coroutine pump when RunEventLoop would block.
// When allowEof is false, closed pipes / non-pipe handles do not fire — EOF
// delivery stays with RunEventLoop (the fully-stalled case), matching the
// pre-poll behavior where a feedInput-driven script was never woken by EOF.
void PollStdinOnce(EventLoop *loop, bool allowEof = true);

// --- FD Watching ---
int WatchFd(EventLoop *loop, int fd, uint32_t events, EventCallback cb, void *ctx);
void UnwatchFd(EventLoop *loop, int fd);

// --- Timer ---
void *AddTimer(EventLoop *loop, uint32_t delayMs, EventCallback cb, void *ctx);
void DelTimer(EventLoop *loop, void *timerHandle);

// --- Thread-safe Callback Posting ---
void PostCallback(EventLoop *loop, PostedCallback callback, void *ctx);

// --- Default singleton ---
EventLoop *GetDefaultEventLoop(void);
void SetDefaultEventLoop(EventLoop *loop);

}  // namespace lang

// --- C API (extern "C", Lang prefix for dlsym compatibility) ---
#ifdef __cplusplus
extern "C" {
#endif

LANG_EV_API lang::EventLoop *LangEventLoopNew(void);
LANG_EV_API void LangEventLoopFree(lang::EventLoop *loop);

LANG_EV_API bool LangEventLoopHasWatchers(lang::EventLoop *loop);

LANG_EV_API void LangEventLoopRun(lang::EventLoop *loop);
LANG_EV_API void LangEventLoopStop(lang::EventLoop *loop);
// Clear the stopped flag (StdinReadyCallback stops the loop after every
// firing); required before PollStdinOnce when polling outside RunEventLoop.
LANG_EV_API void LangEventLoopResetStop(lang::EventLoop *loop);

// Non-blocking: single-shot stdin readiness check (Windows). Fires the stdin
// watcher callback if pipe bytes or console records are pending.
LANG_EV_API void LangEventLoopPollStdin(lang::EventLoop *loop, bool allowEof);

// Returns the shared CONIN$ handle (Windows), creating it on first use. All
// console-input paths use the same handle so the pseudo-console (ConPTY) is
// opened exactly once. Returns nullptr on non-Windows.
LANG_EV_API void *LangEventLoopGetConIn(void);

LANG_EV_API int LangEventLoopWatchFd(lang::EventLoop *loop, int fd, uint32_t events, lang::EventCallback cb, void *ctx);
LANG_EV_API void LangEventLoopUnwatchFd(lang::EventLoop *loop, int fd);

LANG_EV_API void *LangEventLoopAddTimer(lang::EventLoop *loop, uint32_t delayMs, lang::EventCallback cb, void *ctx);
LANG_EV_API void LangEventLoopDelTimer(lang::EventLoop *loop, void *timerHandle);

LANG_EV_API void LangEventLoopPostCallback(lang::EventLoop *loop, lang::PostedCallback callback, void *ctx);

LANG_EV_API lang::EventLoop *LangEventLoopGetDefault(void);
LANG_EV_API void LangEventLoopSetDefault(lang::EventLoop *loop);

// Non-blocking: process posted I/O completion callbacks without entering epoll_wait.
// Safe to call at any time — reads postFd eventfd and executes the posted queue.
LANG_EV_API void LangEventLoopProcessPosts(lang::EventLoop *loop);

// Non-blocking: fire any expired software timers.
// Safe to call at any time — does not block or poll for I/O.
LANG_EV_API void LangEventLoopFireExpiredTimers(lang::EventLoop *loop);

#ifdef __cplusplus
}
#endif

#endif  // __LANG_EVENT_LOOP_H__
