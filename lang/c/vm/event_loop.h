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

// --- Lifecycle ---
EventLoop *NewEventLoop(void);
void FreeEventLoop(EventLoop *loop);

// --- Query ---
// Check if the loop has any externally-registered watchers or timers.
bool HasWatchers(EventLoop *loop);

// --- Run/Stop ---
void RunEventLoop(EventLoop *loop);
void StopEventLoop(EventLoop *loop);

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
