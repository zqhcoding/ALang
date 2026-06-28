/**
 * Copyright 2024 ZQH
 *
 * LangEventLoop — A minimal, self-hosted event loop for A-Lang.
 * Uses epoll + timerfd + eventfd on Linux. No third-party dependency.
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

#ifdef __cplusplus
extern "C" {
#endif

// Event flags (compatible with EPOLLIN/EPOLLOUT)
#define LANG_EVENT_READ   0x001
#define LANG_EVENT_WRITE  0x004
#define LANG_EVENT_ERROR  0x008

// Callback types
typedef void (*LangEventCallback)(void *ctx, int fd, uint32_t events);
typedef void (*LangPostedCallback)(void *ctx);

// Opaque event loop handle
typedef struct LangEventLoop LangEventLoop;

// --- Lifecycle ---
LANG_EV_API LangEventLoop *LangEventLoopNew(void);
LANG_EV_API void LangEventLoopFree(LangEventLoop *loop);

// --- Query ---
// Check if the loop has any externally-registered watchers or timers.
LANG_EV_API bool LangEventLoopHasWatchers(LangEventLoop *loop);

// --- Run/Stop ---
LANG_EV_API void LangEventLoopRun(LangEventLoop *loop);
LANG_EV_API void LangEventLoopStop(LangEventLoop *loop);

// --- FD Watching ---
LANG_EV_API int LangEventLoopWatchFd(LangEventLoop *loop, int fd, uint32_t events,
                                      LangEventCallback cb, void *ctx);
LANG_EV_API void LangEventLoopUnwatchFd(LangEventLoop *loop, int fd);

// --- Timer ---
LANG_EV_API void *LangEventLoopAddTimer(LangEventLoop *loop, uint32_t delayMs,
                                         LangEventCallback cb, void *ctx);
LANG_EV_API void LangEventLoopDelTimer(LangEventLoop *loop, void *timerHandle);

// --- Thread-safe Callback Posting ---
LANG_EV_API void LangEventLoopPostCallback(LangEventLoop *loop,
                                            LangPostedCallback callback, void *ctx);

// --- Default singleton ---
LANG_EV_API LangEventLoop *LangEventLoopGetDefault(void);

#ifdef __cplusplus
}
#endif

#endif  // __LANG_EVENT_LOOP_H__
