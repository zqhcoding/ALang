/**
 * Event-loop debug tracing macros, shared by vm.cc and event_loop.cc.
 *
 * Defines the DEBUG_EVENT_LOOP switch plus ELOOP_DEBUG / ELOOP_DEBUG_VERBOSE so
 * the coroutine/event-loop scheduling trace is defined exactly once. The format
 * string embeds the source file/line, which lang::EventLoopDebugLog (declared
 * below) prepends a timestamp to and writes to both stderr and the working-dir
 * log file.
 *
 * Portability: the macros must compile under C++17 gcc/clang and MSVC's
 * traditional preprocessor. Callers must always pass at least one extra argument
 * (never an empty __VA_ARGS__) so the trailing-comma form never leaves a
 * dangling comma.
 */
#ifndef LANG_EVENT_LOOP_DEBUG_H
#define LANG_EVENT_LOOP_DEBUG_H

#include <cstdlib>

namespace lang {

// Debug log sink for event-loop/coroutine scheduling tracing. Formats a line and
// writes it to both stderr and a log file in the process working directory
// (event_loop_debug.log), so the trace is still captured when stdout/stderr are
// not visible (e.g. a REPL). Enabled via the DEBUG_EVENT_LOOP switch; this
// function is a no-op when the switch is off.
void EventLoopDebugLog(const char *fmt, ...);

}  // namespace lang

// Debug switch for coroutine/event-loop scheduling tracing. Kept ON by default
// so the problematic HTTP streaming flow can be diagnosed; set to 0 to silence.
#ifndef DEBUG_EVENT_LOOP
#define DEBUG_EVENT_LOOP 1
#endif

// Stringify a macro value (for __LINE__) so it can be pasted into a literal.
#define LANG_EL_STR2(x) #x
#define LANG_EL_STR(x) LANG_EL_STR2(x)

#if DEBUG_EVENT_LOOP
#define ELOOP_DEBUG(fmt, ...) \
  lang::EventLoopDebugLog("[EventLoop] <" __FILE__ ":" LANG_EL_STR(__LINE__) "> " fmt "\n", __VA_ARGS__)
// Ultra-frequent per-scheduling-quantum logs (e.g. every WSAPoll iteration, or
// every 100 instructions on CPU-bound coroutines) are gated behind
// AL_EV_LOOP_DBG_VERBOSE so they do not drown out the event-flow trace in a
// default debug run.
#define ELOOP_DEBUG_VERBOSE(fmt, ...)                                                                         \
  do {                                                                                                        \
    static const bool g_alangEvLoopVerbose_ = (std::getenv("AL_EV_LOOP_DBG_VERBOSE") != nullptr);             \
    if (g_alangEvLoopVerbose_) {                                                                              \
      lang::EventLoopDebugLog("[EventLoop] <" __FILE__ ":" LANG_EL_STR(__LINE__) "> " fmt "\n", __VA_ARGS__); \
    }                                                                                                         \
  } while (0)
#else
#define ELOOP_DEBUG(fmt, ...) \
  do {                        \
  } while (0)
#define ELOOP_DEBUG_VERBOSE(fmt, ...) \
  do {                                \
  } while (0)
#endif

#endif  // LANG_EVENT_LOOP_DEBUG_H
