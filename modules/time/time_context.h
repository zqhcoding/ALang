#ifndef __TIME_CONTEXT_H__
#define __TIME_CONTEXT_H__

#include <stdint.h>

typedef struct TimeAsyncContext {
  void *langCoro;    // HeapFrame* — coroutine to resume
  void *langApi;     // LangModuleApi* — for CoroUnblock call
  uint32_t delayMs;  // sleep duration in ms
  void *handle;      // CoroCompletionHub timer handle
} TimeAsyncContext;

TimeAsyncContext *TimeAsyncContextNew(void);
void TimeAsyncContextFree(TimeAsyncContext *ctx);

#endif  // __TIME_CONTEXT_H__
