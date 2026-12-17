#ifndef __TIME_CONTEXT_H__
#define __TIME_CONTEXT_H__

#include <stdint.h>

#include <atomic>

typedef struct TimeAsyncContext {
  void *langCoro{nullptr};              // HeapFrame* — coroutine to resume
  void *langApi{nullptr};               // LangModuleApi* — for CoroUnblock call
  uint32_t delayMs{0};                  // sleep duration in ms (timer path)
  double longSecs{0.0};                 // sleep duration in seconds (thread-pool fallback for >49.7 days)
  std::atomic<void *> handle{nullptr};  // CoroCompletionHub timer handle; exchanged on release
} TimeAsyncContext;

TimeAsyncContext *TimeAsyncContextNew(void);
void TimeAsyncContextFree(TimeAsyncContext *ctx);

#endif  // __TIME_CONTEXT_H__
