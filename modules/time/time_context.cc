#include "time_context.h"

#include <cstdlib>

TimeAsyncContext *TimeAsyncContextNew(void) {
  TimeAsyncContext *ctx = (TimeAsyncContext *)calloc(1, sizeof(TimeAsyncContext));
  return ctx;
}

void TimeAsyncContextFree(TimeAsyncContext *ctx) {
  if (ctx == nullptr) {
    return;
  }
  free(ctx);
}
