/**
 * Copyright 2024 ZQH
 *
 * lang::EventLoop — A minimal, self-hosted event loop for ALang.
 * Uses epoll + timerfd + eventfd on Linux, kqueue on macOS, WSAPoll on Windows.
 * No third-party dependency.
 *
 * Provides: fd watching, one-shot timers, thread-safe callback posting,
 * and run/stop lifecycle. This is the unified I/O scheduling foundation
 * for both stdin and network CoroBlock in the ALang VM.
 */

#ifndef __LANG_EVENT_LOOP_H__
#define __LANG_EVENT_LOOP_H__

#include <stdint.h>
#include <string>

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

// Check if a watcher is registered for this exact fd.
bool HasWatcherFd(EventLoop *loop, int fd);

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

// (Windows) Mark the loop's stdin pipe as externally owned. The VM sets this
// when its dedicated pipe-reader thread takes over fd 0: PeekNamedPipe on a
// pseudo-console input pipe blocks the loop thread while the conhost parser
// is mid-conversion, so PollStdinOnce stops querying the pipe and only
// reports pending CONIN$ records. Bare-loop consumers (unit tests, non-VM
// hosts - no reader thread) leave this cleared and keep the direct
// PeekNamedPipe readiness path.
void SetStdinPipeExternal(EventLoop *loop, bool external = true);

// (Windows) Register the window-resize poll bridge. The VM owns the console
// input source and the hook state behind LangModuleApi::SetWindowResizeHook;
// it installs this bridge when a module registers a resize hook so
// RunEventLoop can cap its poll timeout and drain WINDOW_BUFFER_SIZE_EVENT
// records without a link-time dependency on vm.cc (event_loop.cc is compiled
// standalone by the C++ unit tests). `query` reports whether a hook is
// registered, `poll` runs the console sweep that consumes resize/junk records
// and fires the hook. Both run on the VM thread. Never called on POSIX.
void SetWindowResizePollBridge(bool (*query)(), void (*poll)());

// --- FD Watching ---
int WatchFd(EventLoop *loop, int fd, uint32_t events, EventCallback cb, void *ctx);
void UnwatchFd(EventLoop *loop, int fd);

// --- Timer ---
void *AddTimer(EventLoop *loop, uint32_t delayMs, EventCallback cb, void *ctx);
void DelTimer(EventLoop *loop, void *timerHandle);

// Verification virtual-clock mode: timers never use the kernel timer
// facilities; they expire only when AdvanceEventLoopVirtualTime moves the
// loop's virtual clock. The loop's blocking waits still service fd watchers
// and posted callbacks, but the virtual clock never advances on its own.
void SetEventLoopVirtual(EventLoop *loop, bool enabled);
void AdvanceEventLoopVirtualTime(EventLoop *loop, uint64_t deltaMs);
void PumpEventLoopVirtual(EventLoop *loop);
uint64_t EventLoopVirtualNowMs(EventLoop *loop);

// True when any pending timer's deadline is older than now - staleMs, i.e. a
// registered timer should have fired long ago and its one-shot wakeup is
// lost (or the VM thread is wedged and cannot dispatch it). Both cases are
// unrecoverable hangs; the watchdog uses this as its primary trigger.
// When returning true, outTimerId/outDeadlineMs (may be null) identify the
// oldest stale timer for diagnostics.
bool HasStaleTimer(EventLoop *loop, uint64_t staleMs, uint64_t *outTimerId, uint64_t *outDeadlineMs);

// --- Thread-safe Callback Posting ---
void PostCallback(EventLoop *loop, PostedCallback callback, void *ctx);

// Dump event loop state (watchers, timers, posted callbacks) to a string.
// For watchdog hang diagnostics. Safe to call from any thread.
std::string DumpEventLoopState(EventLoop *loop);
// Crash forensics: print the mid-dispatch timer entry (ctx/cb) and the
// default loop's watcher/timer state to stderr. Signal-handler context.
void LangEventLoopCrashDump(void);

// --- Default singleton ---
EventLoop *GetDefaultEventLoop(void);
// Returns the current default loop WITHOUT creating one: nullptr when no
// default has been installed yet. Crash-forensics context must use this:
// lazily constructing a loop (epoll/eventfd allocation) inside a signal
// handler both risks deadlock/unsafe allocation and orphans the singleton
// once VM::InitEventLoop installs its own loop over it.
EventLoop *PeekDefaultEventLoop(void);
void SetDefaultEventLoop(EventLoop *loop);

}  // namespace lang

// --- C API (extern "C", Lang prefix for dlsym compatibility) ---
#ifdef __cplusplus
extern "C" {
#endif

LANG_EV_API lang::EventLoop *LangEventLoopNew(void);
LANG_EV_API void LangEventLoopFree(lang::EventLoop *loop);

LANG_EV_API bool LangEventLoopHasWatchers(lang::EventLoop *loop);
// Activity sources without an fd (a native watcher thread, e.g. the fs file
// notification): they keep the idle-process pump from declaring the process
// wedged while they are registered.
LANG_EV_API void LangEventLoopAddActivitySource(void);
LANG_EV_API void LangEventLoopRemoveActivitySource(void);
// True when `fd` is present in the loop's watcher vector. The stdin
// registration self-heal reads this (via RegisterStdinWatcherOnLoop) instead
// of trusting the stdinWatching_ flag alone: a native-call discard path
// desynced the flag from the actual registration and the input delivery
// died silently. Callers must hold no loop locks.
LANG_EV_API bool LangEventLoopHasWatcherFd(lang::EventLoop *loop, int fd);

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
