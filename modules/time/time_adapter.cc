#include "time_adapter.h"
#include "time_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <cstring>
#include <string>
#include <thread>

// RaiseError wrappers: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

// Free a TimeAsyncContext held in a HeapFrame's coroNativeContext. The park
// release callback (LangParkOpts::cleanup) - VM shutdown frees timer contexts
// from coroutines abandoned in CORO_WAITING state (otherwise leaked at
// process exit). Shutdown may also be reached with the thread-pool fallback
// in flight; nothing pumps the loop after shutdown begins, so the queued
// completion never dereferences the freed context.
static void TimeCoroContextCleanup(LangModuleApi *api, const LangParkInfo *info) {
  (void)api;
  TimeAsyncContextFree(static_cast<TimeAsyncContext *>(info->ctx));
}

// Cancel-time abandon: timer-mode sleeps (handle set) own their single wake
// source - cancel it and free. Pool-fallback sleeps (no handle, a
// BlockingWorkQueue completion is in flight) cannot free mid-run: the queued
// completion still dereferences the context, so it is left allocated (a
// bounded leak on a rare path - sleeps beyond the timer range).
static void TimeParkAbandon(LangModuleApi *api, const LangParkInfo *info) {
  auto *tc = static_cast<TimeAsyncContext *>(info->ctx);
  if (tc == nullptr) {
    return;
  }
  tc->langCoro = nullptr;
  // Claim the handle with an exchange first: a racing resume path may be
  // DelTimer-ing the same fired handle, and a hub timer handle frees its
  // wrapper exactly once.
  void *h = tc->handle.exchange(nullptr);
  if (h != nullptr) {
    CoroCompletionHub::Instance().DelTimer(h);
    TimeAsyncContextFree(tc);
  }
}

// The time module signatures take no parameters; extra arguments are a
// TypeError so mistakes are not silently ignored.
static bool CheckNoArgs(LangModuleApi *api, const LangSlot *args, int argc, const char *fn) {
  if (argc > 0) {
    std::string msg = std::string(fn) + " takes no arguments";
    RaiseErr(api, "TypeError", msg.c_str());
    return false;
  }
  return true;
}

LangSlot TimeTime(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.time")) {
    return api->MakeFloat(api, 0);
  }
  auto now = std::chrono::system_clock::now();
  double secs = std::chrono::duration<double>(now.time_since_epoch()).count();
  return api->MakeFloat(api, secs);
}

LangSlot TimeTimeMs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.timeMs")) {
    return api->MakeInt(api, 0);
  }
  auto now = std::chrono::system_clock::now();
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
  return api->MakeInt(api, static_cast<long long>(ms));
}

// Epoch nanoseconds (~1.7e18) fit comfortably in a full int64. The VM now
// represents out-of-Int47-range integers as heap-boxed int64 (kTagInt64Box),
// so timeNs can return the exact integer count instead of a lossy float.
LangSlot TimeTimeNs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.timeNs")) {
    return api->MakeInt(api, 0);
  }
  auto now = std::chrono::system_clock::now();
  long long ns =
    static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
  return api->MakeInt(api, ns);
}

// Timer callback for lang::EventLoop mode — called when timer expires, resumes coroutine
static void OnTimeSleepExpired(void *ctx) {
  auto *tc = (TimeAsyncContext *)ctx;
  auto *api = (LangModuleApi *)tc->langApi;
  LangWakeOpts wakeOpts{};
  wakeOpts.structSize = sizeof(LangWakeOpts);
  wakeOpts.frame = tc->langCoro;
  wakeOpts.ioContext = tc;
  int delivered = LANG_WAKE_REJECTED;
  api->Coro(api)->Wake(api, &wakeOpts, &delivered);
  // Stop the event loop so the blocking pump returns to RunCoroUntilDone.
  // The fired one-shot still owns tc->handle; the resume/cleanup paths
  // DelTimer it (which frees it) before the context is released.
  api->Loop(api)->Stop(api);
}

LangSlot TimeSleep(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Resume: free context and return void. A cancellation force-wakes the
  // parked coroutine before the timer fires, so the resume path may own an
  // ARMED wake source - cancel it or the late fire dereferences freed
  // memory.
  if (api->Coro(api)->ResumeContext(api) != nullptr) {
    TimeAsyncContext *ctx = (TimeAsyncContext *)api->Coro(api)->ResumeContext(api);
    if (ctx->handle != nullptr) {
      CoroCompletionHub::Instance().DelTimer(ctx->handle.exchange(nullptr));
    }
    TimeAsyncContextFree(ctx);
    return api->MakeVoid(api);
  }

  if (argc < 1 || (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_FLOAT)) {
    RaiseErr(api, "TypeError", "sleep requires a number of seconds");
    return api->MakeVoid(api);
  }
  if (argc > 1) {
    RaiseErr(api, "TypeError", "sleep takes exactly one argument");
    return api->MakeVoid(api);
  }
  // SPEC fix: BOTH int and float mean SECONDS (old impl treated int as ms)
  double secs = args[0].type == LANG_SLOT_FLOAT ? args[0].value.floatVal : static_cast<double>(args[0].value.intVal);
  // NaN/inf must not reach the sleep primitives: a NaN delay compares false
  // against every bound and lands in the timer math as an unspecified value
  // (0ms timer that never fires, or an immediate return depending on the
  // path), silently turning the sleep into a no-op or a hang.
  if (!std::isfinite(secs)) {
    RaiseErr(api, "ValueError", "sleep: delay must be finite");
    return api->MakeVoid(api);
  }
  if (secs < 0) {
    RaiseErr(api, "ValueError", "sleep: delay must not be negative");
    return api->MakeVoid(api);
  }

  // time.sleep(0) / time.sleep(0.0) return immediately WITHOUT
  // yielding the coroutine. In the coroutine path a 0ms timer would otherwise
  // block forever (AddTimer(0) never fires / event loop already stopped), so
  // short-circuit before CoroBlock in both main and coroutine contexts.
  if (secs == 0.0) {
    return api->MakeVoid(api);
  }

  // Not in coroutine context — synchronous fallback
  if (api->Coro(api)->Frame(api) == nullptr) {
    std::this_thread::sleep_for(std::chrono::duration<double>(secs));
    return api->MakeVoid(api);
  }

  // Coroutine timer path uses a uint32 millisecond timer. Sleeps longer than
  // the timer range (~49.7 days) fall back to the thread pool with a full double-precision
  // the documented large-sleep contract falls back to the thread pool with a full double-precision
  // sleep instead of erroring out.
  double secsMs = secs * 1000.0;
  if (secsMs > static_cast<double>(UINT32_MAX)) {
    TimeAsyncContext *ctxLong = TimeAsyncContextNew();
    ctxLong->langCoro = api->Coro(api)->Frame(api);
    ctxLong->langApi = api;
    // The fallback closure sleeps on THIS field: it was never assigned (a
    // calloc zero), so the documented full-precision long sleep actually
    // slept zero seconds and completed instantly.
    ctxLong->longSecs = secs;
    CoroCompletionHub::Instance().Initialize(api);
    BlockingWorkQueue::Instance().Submit({
      .func =
        [](void *c) {
          auto *tc = (TimeAsyncContext *)c;
          std::this_thread::sleep_for(std::chrono::duration<double>(tc->longSecs));
        },
      .ctx = ctxLong,
      .onComplete =
        [](void *c) {
          CoroCompletionHub::Instance().PostCompletion(
            [](void *c2) {
              auto *tc = (TimeAsyncContext *)c2;
              auto *api2 = (LangModuleApi *)tc->langApi;
              LangWakeOpts wakeOpts{};
              wakeOpts.structSize = sizeof(LangWakeOpts);
              wakeOpts.frame = tc->langCoro;
              wakeOpts.ioContext = tc;
              int delivered = LANG_WAKE_REJECTED;
              api2->Coro(api2)->Wake(api2, &wakeOpts, &delivered);
            },
            c);
        },
    });
    {
      LangParkOpts parkOpts{};
      parkOpts.structSize = sizeof(LangParkOpts);
      parkOpts.ioContext = ctxLong;
      parkOpts.cleanup = TimeCoroContextCleanup;
      int resumed = LANG_RESUMED;
      if (api->Coro(api)->Park(api, &parkOpts, &resumed) != LANG_OK) {
        // A nested-native park refusal: the pending RuntimeError is raised at
        // the call boundary; return MakeVoid without further VM calls.
        return api->MakeVoid(api);
      }
    }
    return api->MakeVoid(api);
  }
  // Preserve sub-millisecond sleeps: round instead of truncating so e.g.
  // 0.5ms doesn't silently collapse to a 0ms immediate wakeup.
  uint32_t delayMs = (uint32_t)(secsMs + 0.5);
  if (secs > 0.0 && delayMs == 0) {
    delayMs = 1;
  }

  TimeAsyncContext *ctx = TimeAsyncContextNew();
  ctx->langCoro = api->Coro(api)->Frame(api);
  ctx->langApi = api;
  ctx->delayMs = delayMs;

  CoroCompletionHub::Instance().Initialize(api);

  if (CoroCompletionHub::Instance().IsEventLoopMode()) {
    // lang::EventLoop mode: use AddTimer for zero-thread overhead
    ctx->handle = CoroCompletionHub::Instance().AddTimer(delayMs, OnTimeSleepExpired, ctx);
    {
      LangParkOpts sleepOpts{};
      sleepOpts.structSize = sizeof(LangParkOpts);
      sleepOpts.ioContext = ctx;
      sleepOpts.cleanup = TimeCoroContextCleanup;
      sleepOpts.abandon = TimeParkAbandon;
      int sleepResumed = LANG_RESUMED;
      if (api->Coro(api)->Park(api, &sleepOpts, &sleepResumed) != LANG_OK) {
        return api->MakeVoid(api);
      }
    }
    return api->MakeVoid(api);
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
            LangWakeOpts wakeOpts{};
            wakeOpts.structSize = sizeof(LangWakeOpts);
            wakeOpts.frame = tc->langCoro;
            wakeOpts.ioContext = tc;
            int delivered = LANG_WAKE_REJECTED;
            api->Coro(api)->Wake(api, &wakeOpts, &delivered);
          },
          c);
      },
  });

  {
    LangParkOpts parkOpts{};
    parkOpts.structSize = sizeof(LangParkOpts);
    parkOpts.ioContext = ctx;
    parkOpts.cleanup = TimeCoroContextCleanup;
    int resumed = LANG_RESUMED;
    if (api->Coro(api)->Park(api, &parkOpts, &resumed) != LANG_OK) {
      return api->MakeVoid(api);
    }
  }
  return api->MakeVoid(api);
}

// Common failure message for out-of-range timestamps. Declared before
// GetTimestampArg so the NaN/inf check can reuse the same ValueError shape.
static void RaiseTimestampRange(LangModuleApi *api, const char *fn);

// Accept int|float epoch seconds (SPEC fix: int timestamps were rejected).
// NaN/inf spellings fail the finite check and surface as the same
// timestamp-out-of-range ValueError a bounded-but-unconvertible value gets:
// casting NaN through time_t is unspecified and yields platform-dependent
// garbage dictionaries on the successful-looking path.
static double GetTimestampArg(LangModuleApi *api, const LangSlot *args, int argc, int idx, const char *fn) {
  if (argc <= idx || (args[idx].type != LANG_SLOT_INT && args[idx].type != LANG_SLOT_FLOAT)) {
    RaiseErr(api, "TypeError", fn);
    return 0;
  }
  double v = args[idx].type == LANG_SLOT_INT ? static_cast<double>(args[idx].value.intVal) : args[idx].value.floatVal;
  if (!std::isfinite(v)) {
    RaiseTimestampRange(api, fn);
    return 0;
  }
  return v;
}

// Convert an epoch timestamp to local time. Returns false (leaving *out
// untouched) when the timestamp is out of range for the platform's time_t
// conversion - never return an uninitialized tm filled with garbage.
static bool ConvertLocaltime(time_t ts, tm *out) {
#ifdef _WIN32
  return localtime_s(out, &ts) == 0;
#else
  return localtime_r(&ts, out) != nullptr;
#endif
}

// Convert an epoch timestamp to UTC. Same failure contract as ConvertLocaltime.
static bool ConvertGmtime(time_t ts, tm *out) {
#ifdef _WIN32
  return gmtime_s(out, &ts) == 0;
#else
  return gmtime_r(&ts, out) != nullptr;
#endif
}

// Common failure message for out-of-range timestamps.
static void RaiseTimestampRange(LangModuleApi *api, const char *fn) {
  std::string msg = std::string(fn) + ": timestamp out of range";
  RaiseErr(api, "ValueError", msg.c_str());
}

// Renders `lt` through strftime with a dynamically grown buffer. POSIX
// strftime returns 0 both for "buffer too small" (contents undefined) and
// for a legitimately empty result, so an empty format short-circuits and
// the growth loop stops at a hard cap: past it the format is treated as
// pathological and the call returns "" without throwing (the established
// non-throwing contract of this function). Windows strftime also returns 0
// for both conditions, so the same loop covers both platforms.
static std::string StrftimeDynamic(const char *format, const tm &lt) {
  const size_t kStart = 256;
  const size_t kCapBytes = 1 << 20;
  if (format[0] == '\0') {
    return std::string();
  }
  std::string buf;
  size_t size = kStart;
  for (;;) {
    buf.resize(size);
    size_t written = strftime(&buf[0], size, format, &lt);
    if (written > 0) {
      buf.resize(written);
      return buf;
    }
    if (size >= kCapBytes) {
      return std::string();
    }
    size *= 4;
  }
}

LangSlot TimeStrftime(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "strftime requires (format: str, timestamp: num)");
    return api->MakeString(api, "", 0);
  }
  if (argc > 2) {
    RaiseErr(api, "TypeError", "strftime takes exactly two arguments");
    return api->MakeString(api, "", 0);
  }
  double tsd = GetTimestampArg(api, args, argc, 1, "strftime requires a numeric timestamp");
  time_t ts = static_cast<time_t>(tsd);
  tm lt;
  if (!ConvertLocaltime(ts, &lt)) {
    RaiseTimestampRange(api, "strftime");
    return api->MakeString(api, "", 0);
  }
  std::string out = StrftimeDynamic(args[0].value.strVal, lt);
  return api->MakeString(api, out.data(), out.size());
}

static LangSlot MakeTimeDict(LangModuleApi *api, tm *lt) {
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, dict, MkStr(api, "year"), api->MakeInt(api, static_cast<long>(lt->tm_year + 1900)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "month"), api->MakeInt(api, static_cast<long>(lt->tm_mon + 1)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "day"), api->MakeInt(api, static_cast<long>(lt->tm_mday)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "hour"), api->MakeInt(api, static_cast<long>(lt->tm_hour)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "min"), api->MakeInt(api, static_cast<long>(lt->tm_min)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "sec"), api->MakeInt(api, static_cast<long>(lt->tm_sec)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "wday"), api->MakeInt(api, static_cast<long>(lt->tm_wday)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "yday"), api->MakeInt(api, static_cast<long>(lt->tm_yday)), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "isdst"), api->MakeInt(api, static_cast<long>(lt->tm_isdst)), LANG_SET_PUT);
  return dict;
}

LangSlot TimeLocaltime(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc > 1) {
    RaiseErr(api, "TypeError", "localTime takes exactly one argument");
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  double tsd = GetTimestampArg(api, args, argc, 0, "localTime requires a numeric timestamp");
  time_t ts = static_cast<time_t>(tsd);
  tm lt;
  if (!ConvertLocaltime(ts, &lt)) {
    RaiseTimestampRange(api, "localTime");
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  return MakeTimeDict(api, &lt);
}

LangSlot TimeGmtime(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc > 1) {
    RaiseErr(api, "TypeError", "gmTime takes exactly one argument");
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  double tsd = GetTimestampArg(api, args, argc, 0, "gmTime requires a numeric timestamp");
  time_t ts = static_cast<time_t>(tsd);
  tm gt;
  if (!ConvertGmtime(ts, &gt)) {
    RaiseTimestampRange(api, "gmTime");
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  return MakeTimeDict(api, &gt);
}

LangSlot TimeClock(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.clock")) {
    return api->MakeFloat(api, 0);
  }
  auto now = std::chrono::steady_clock::now();
  double secs = std::chrono::duration<double>(now.time_since_epoch()).count();
  return api->MakeFloat(api, secs);
}

// ============================================================
// New functions
// ============================================================

// monotonic() — alias of clock(): steady (monotonic) clock seconds
LangSlot TimeMonotonic(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  return TimeClock(api, data, args, argc);
}

// monotonicMs() — steady clock milliseconds as int
LangSlot TimeMonotonicMs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.monotonicMs")) {
    return api->MakeInt(api, 0);
  }
  auto now = std::chrono::steady_clock::now();
  auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
  return api->MakeInt(api, static_cast<long long>(ms));
}

// monotonicNs() — steady clock nanoseconds as int64. Uptime nanoseconds
// exceed the inline Int47 range after ~38 hours, but the VM now heap-boxes
// wider int64 values, so the exact integer count is safe to return.
LangSlot TimeMonotonicNs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.monotonicNs")) {
    return api->MakeInt(api, 0);
  }
  auto now = std::chrono::steady_clock::now();
  long long ns =
    static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
  return api->MakeInt(api, ns);
}

// now() — wall-clock split into {sec: int, nsec: int}
LangSlot TimeNow(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.now")) {
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  auto now = std::chrono::system_clock::now().time_since_epoch();
  auto total = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
  int64_t sec = total / 1000000000LL;
  int64_t nsec = total % 1000000000LL;
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, dict, MkStr(api, "sec"), api->MakeInt(api, sec), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "nsec"), api->MakeInt(api, nsec), LANG_SET_PUT);
  return dict;
}
