#include "time_context.h"

TimeAsyncContext *TimeAsyncContextNew(void) { return new TimeAsyncContext(); }

void TimeAsyncContextFree(TimeAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  delete ctx;
}
