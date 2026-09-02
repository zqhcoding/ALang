#include "time_adapter.h"
#include "time_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"

#include <chrono>
#include <cstdint>
#include <ctime>
#include <cstring>
#include <thread>

// Free a TimeAsyncContext held in a HeapFrame's coroNativeContext. Passed to
// CoroBlockWithCleanup so VM shutdown can free timer contexts from coroutines
// abandoned in CORO_WAITING state (otherwise leaked at process exit).
static void TimeCoroContextCleanup(void *ctx) { TimeAsyncContextFree(static_cast<TimeAsyncContext *>(ctx)); }

LangSlot TimeTime(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::system_clock::now();
  double secs = std::chrono::duration<double>(now.time_since_epoch()).count();
  return api->MakeFloat(secs);
}

LangSlot TimeTimeMs(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::system_clock::now();
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
  return api->MakeInt(static_cast<long long>(ms));
}

// NOTE: SPEC says timeNs returns int, but A-Lang integers are 47-bit
// NaN-boxed (range about +/-1.4e14) - epoch nanoseconds (~1.7e18) cannot be
// represented and would silently wrap. Return float until the VM gains
// wider integer support; float keeps ~0.5us accuracy at current epochs.
LangSlot TimeTimeNs(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::system_clock::now();
  double ns =
      static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
  return api->MakeFloat(ns);
}

// Timer callback for lang::EventLoop mode — called when timer expires, resumes coroutine
static void OnTimeSleepExpired(void *ctx) {
  auto *tc = (TimeAsyncContext *)ctx;
  auto *api = (LangModuleApi *)tc->langApi;
  api->CoroUnblock(api, tc->langCoro, tc);
  // Stop lang::EventLoop so blocking pump returns to RunCoroUntilDone
  if (api->StopEventLoop != nullptr) {
    api->StopEventLoop(api->GetEventLoop());
  }
}

LangSlot TimeSleep(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: free context and return void
  if (api->resumeContext != nullptr) {
    TimeAsyncContext *ctx = (TimeAsyncContext *)api->resumeContext;
    TimeAsyncContextFree(ctx);
    return api->MakeVoid();
  }

  if (argc < 1 || (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_FLOAT)) {
    api->ThrowTypedError(api, "TypeError", "sleep requires a number of seconds");
    return api->MakeVoid();
  }
  // SPEC fix: BOTH int and float mean SECONDS (old impl treated int as ms)
  double secs = args[0].type == LANG_SLOT_FLOAT ? args[0].value.floatVal
                                                : static_cast<double>(args[0].value.intVal);
  if (secs < 0) {
    api->ThrowTypedError(api, "ValueError", "sleep: delay must not be negative");
    return api->MakeVoid();
  }

  // SPEC §12.3.8: time.sleep(0) / time.sleep(0.0) return immediately WITHOUT
  // yielding the coroutine. In the coroutine path a 0ms timer would otherwise
  // block forever (AddTimer(0) never fires / event loop already stopped), so
  // short-circuit before CoroBlock in both main and coroutine contexts.
  if (secs == 0.0) {
    return api->MakeVoid();
  }

  // Not in coroutine context — synchronous fallback
  if (api->heapFrame == nullptr) {
    std::this_thread::sleep_for(std::chrono::duration<double>(secs));
    return api->MakeVoid();
  }

  // Coroutine timer path uses a uint32 millisecond timer. Compute in double
  // first to detect overflow before narrowing.
  double secsMs = secs * 1000.0;
  if (secsMs > static_cast<double>(UINT32_MAX)) {
    api->ThrowTypedError(api, "ValueError",
                         "sleep: coroutine timer supports at most 4294967 seconds (~49.7 days)");
    return api->MakeVoid();
  }
  // Preserve sub-millisecond sleeps: round instead of truncating so e.g.
  // 0.5ms doesn't silently collapse to a 0ms immediate wakeup.
  uint32_t delayMs = (uint32_t)(secsMs + 0.5);
  if (secs > 0.0 && delayMs == 0) {
    delayMs = 1;
  }

  TimeAsyncContext *ctx = TimeAsyncContextNew();
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->delayMs = delayMs;

  CoroCompletionHub::Instance().Initialize(api);

  if (CoroCompletionHub::Instance().IsEventLoopMode()) {
    // lang::EventLoop mode: use AddTimer for zero-thread overhead
    ctx->handle = CoroCompletionHub::Instance().AddTimer(delayMs, OnTimeSleepExpired, ctx);
    api->CoroBlockWithCleanup(api, ctx, TimeCoroContextCleanup);
    return api->MakeVoid();
  }

  // Standalone mode: submit sleep_for to thread pool
  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *tc = (TimeAsyncContext *)c;
        std::this_thread::sleep_for(std::chrono::milliseconds(tc->delayMs));
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *tc = (TimeAsyncContext *)c2;
            auto *api = (LangModuleApi *)tc->langApi;
            api->CoroUnblock(api, tc->langCoro, tc);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, ctx, TimeCoroContextCleanup);
  return api->MakeVoid();
}

// Accept int|float epoch seconds (SPEC fix: int timestamps were rejected)
static double GetTimestampArg(LangModuleApi *api, LangSlot *args, int argc, int idx, const char *fn) {
  if (argc <= idx || (args[idx].type != LANG_SLOT_INT && args[idx].type != LANG_SLOT_FLOAT)) {
    api->ThrowTypedError(api, "TypeError", fn);
    return 0;
  }
  return args[idx].type == LANG_SLOT_INT ? static_cast<double>(args[idx].value.intVal) : args[idx].value.floatVal;
}

LangSlot TimeStrftime(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "strftime requires (format: str, timestamp: num)");
    return api->MakeString("");
  }
  double tsd = GetTimestampArg(api, args, argc, 1, "strftime requires a numeric timestamp");
  time_t ts = static_cast<time_t>(tsd);
  tm lt;
#ifdef _WIN32
  localtime_s(&lt, &ts);
#else
  localtime_r(&ts, &lt);
#endif
  char buf[256];
  strftime(buf, sizeof(buf), args[0].value.strVal, &lt);
  return api->MakeString(buf);
}

static LangSlot MakeTimeDict(LangModuleApi *api, tm *lt) {
  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("year"), api->MakeInt(static_cast<long>(lt->tm_year + 1900)));
  api->DictPut(api, &dict, api->MakeString("month"), api->MakeInt(static_cast<long>(lt->tm_mon + 1)));
  api->DictPut(api, &dict, api->MakeString("day"), api->MakeInt(static_cast<long>(lt->tm_mday)));
  api->DictPut(api, &dict, api->MakeString("hour"), api->MakeInt(static_cast<long>(lt->tm_hour)));
  api->DictPut(api, &dict, api->MakeString("min"), api->MakeInt(static_cast<long>(lt->tm_min)));
  api->DictPut(api, &dict, api->MakeString("sec"), api->MakeInt(static_cast<long>(lt->tm_sec)));
  api->DictPut(api, &dict, api->MakeString("wday"), api->MakeInt(static_cast<long>(lt->tm_wday)));
  api->DictPut(api, &dict, api->MakeString("yday"), api->MakeInt(static_cast<long>(lt->tm_yday)));
  api->DictPut(api, &dict, api->MakeString("isdst"), api->MakeInt(static_cast<long>(lt->tm_isdst)));
  return dict;
}

LangSlot TimeLocaltime(LangModuleApi *api, LangSlot *args, int argc) {
  double tsd = GetTimestampArg(api, args, argc, 0, "localTime requires a numeric timestamp");
  time_t ts = static_cast<time_t>(tsd);
  tm lt;
#ifdef _WIN32
  localtime_s(&lt, &ts);
#else
  localtime_r(&ts, &lt);
#endif
  return MakeTimeDict(api, &lt);
}

LangSlot TimeGmtime(LangModuleApi *api, LangSlot *args, int argc) {
  double tsd = GetTimestampArg(api, args, argc, 0, "gmTime requires a numeric timestamp");
  time_t ts = static_cast<time_t>(tsd);
  tm gt;
#ifdef _WIN32
  gmtime_s(&gt, &ts);
#else
  gmtime_r(&ts, &gt);
#endif
  return MakeTimeDict(api, &gt);
}

LangSlot TimeClock(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::steady_clock::now();
  double secs = std::chrono::duration<double>(now.time_since_epoch()).count();
  return api->MakeFloat(secs);
}

// ============================================================
// New SPEC 12.3.8 functions
// ============================================================

// monotonic() — alias of clock(): steady (monotonic) clock seconds
LangSlot TimeMonotonic(LangModuleApi *api, LangSlot *args, int argc) { return TimeClock(api, args, argc); }

// monotonicMs() — steady clock milliseconds as int
LangSlot TimeMonotonicMs(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::steady_clock::now();
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
  return api->MakeInt(static_cast<long long>(ms));
}

// monotonicNs() — steady clock nanoseconds as float (same 47-bit int limit;
// uptime nanoseconds exceed +/-1.4e14 after ~38 hours)
LangSlot TimeMonotonicNs(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::steady_clock::now();
  double ns = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      now.time_since_epoch()).count());
  return api->MakeFloat(ns);
}

// now() — wall-clock split into {sec: int, nsec: int}
LangSlot TimeNow(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::system_clock::now().time_since_epoch();
  auto total = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
  int64_t sec = total / 1000000000LL;
  int64_t nsec = total % 1000000000LL;
  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("sec"), api->MakeInt(sec));
  api->DictPut(api, &dict, api->MakeString("nsec"), api->MakeInt(nsec));
  return dict;
}
