#include "time_adapter.h"
#include "time_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"
#include "utf8_util.h"

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cstring>
#include <functional>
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

static int64_t WallNowNsApi(LangModuleApi *api) {
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->WallNowNs != nullptr) {
    return vmApi->WallNowNs(api);
  }
  return static_cast<int64_t>(
    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

static int64_t MonoNowNsApi(LangModuleApi *api) {
  const LangPolicyApi *vmApi = api->policy;
  if (vmApi != nullptr && vmApi->MonotonicNowNs != nullptr) {
    return vmApi->MonotonicNowNs(api);
  }
  return static_cast<int64_t>(
    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

static bool VirtualClockOn(LangModuleApi *api) {
  const LangPolicyApi *vmApi = api->policy;
  return vmApi != nullptr && vmApi->IsVirtualClock != nullptr && vmApi->IsVirtualClock(api) != 0;
}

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
  double secs = static_cast<double>(WallNowNsApi(api)) / 1e9;
  return api->MakeFloat(api, secs);
}

LangSlot TimeTimeMs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.timeMs")) {
    return api->MakeInt(api, 0);
  }
  const int64_t ms = WallNowNsApi(api) / 1000000LL;
  return api->MakeInt(api, static_cast<long long>(ms));
}

// Epoch nanoseconds (~1.7e18) fit comfortably in a full int64. The VM now
// represents out-of-Int47-range integers as heap-boxed int64 (kTagInt64Box),
// so timeNs can return the exact integer count instead of a lossy float.
LangSlot TimeTimeNs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.timeNs")) {
    return api->MakeInt(api, 0);
  }
  return api->MakeInt(api, static_cast<long long>(WallNowNsApi(api)));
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
  api->coro->Wake(api, &wakeOpts, &delivered);
  // Stop the event loop so the blocking pump returns to RunCoroUntilDone.
  // The fired one-shot still owns tc->handle; the resume/cleanup paths
  // DelTimer it (which frees it) before the context is released.
  api->loop->Stop(api);
}

LangSlot TimeSleep(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // Resume: free context and return void. A cancellation force-wakes the
  // parked coroutine before the timer fires, so the resume path may own an
  // ARMED wake source - cancel it or the late fire dereferences freed
  // memory.
  if (api->coro->ResumeContext(api) != nullptr) {
    TimeAsyncContext *ctx = (TimeAsyncContext *)api->coro->ResumeContext(api);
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

  // Virtual clock mode: synchronous wait is host-driven; never real sleep.
  if (VirtualClockOn(api) && api->coro->Frame(api) == nullptr) {
    const LangPolicyApi *vmApi = api->policy;
    if (vmApi != nullptr && vmApi->WaitVirtualMs != nullptr) {
      uint64_t ms = static_cast<uint64_t>(secs * 1000.0 + 0.5);
      if (ms == 0) {
        ms = 1;
      }
      vmApi->WaitVirtualMs(api, ms);
    }
    return api->MakeVoid(api);
  }

  // Not in coroutine context — synchronous fallback
  if (api->coro->Frame(api) == nullptr) {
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
    ctxLong->langCoro = api->coro->Frame(api);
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
              api2->coro->Wake(api2, &wakeOpts, &delivered);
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
      if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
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
  ctx->langCoro = api->coro->Frame(api);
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
      if (api->coro->Park(api, &sleepOpts, &sleepResumed) != LANG_OK) {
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
            api->coro->Wake(api, &wakeOpts, &delivered);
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
    if (api->coro->Park(api, &parkOpts, &resumed) != LANG_OK) {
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
#ifdef _WIN32
// The fallback below calls these civil-time helpers; their definitions sit
// after ConvertGmtime (they call it back), so declare them up front.
static int64_t CurrentZoneOffsetSeconds();
static void FillTmFromEpochWithOffset(int64_t epoch, int64_t offset, tm *out);
#endif
static bool ConvertLocaltime(time_t ts, tm *out) {
#ifdef _WIN32
  if (localtime_s(out, &ts) == 0) {
    return true;
  }
  // The Windows CRT refuses anything before 1970; the documented 1900..9999
  // contract falls back to the civil conversion with the current zone
  // offset (see the days-from-civil helpers above).
  FillTmFromEpochWithOffset(static_cast<int64_t>(ts), CurrentZoneOffsetSeconds(), out);
  return true;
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

#ifdef _WIN32
// Civil-time conversion helpers (Howard Hinnant's days-from-civil
// algorithms): valid over the whole documented 1900..9999 year range, where
// the Windows CRT conversion refuses anything before 1970. The fallback
// below derives the zone offset from the CURRENT local time (the OS cannot
// reconstruct historical DST rules), so a dict and the epoch it maps to stay
// roundtrip-consistent through the same offset on both directions.
static int64_t DaysFromCivil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

static void CivilFromDays(int64_t z, int *year, unsigned *month, unsigned *day) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t yy = static_cast<int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned dd = doy - (153 * mp + 2) / 5 + 1;
  const unsigned mm = mp + (mp < 10 ? 3 : -9);
  *year = static_cast<int>(yy + (mm <= 2));
  *month = mm;
  *day = dd;
}

// The zone offset the fallback conversions use: seconds east of UTC at the
// current moment (the same value on both directions keeps the roundtrip
// consistent).
static int64_t CurrentZoneOffsetSeconds() {
  const int64_t now = static_cast<int64_t>(time(nullptr));
  tm utcNow{};
  tm localNow{};
  if (!ConvertGmtime(static_cast<time_t>(now), &utcNow) || !ConvertLocaltime(static_cast<time_t>(now), &localNow)) {
    return 0;
  }
  const int64_t localAsUtc = DaysFromCivil(localNow.tm_year + 1900, static_cast<unsigned>(localNow.tm_mon + 1),
                                           static_cast<unsigned>(localNow.tm_mday)) *
                               86400 +
                             localNow.tm_hour * 3600 + localNow.tm_min * 60 + localNow.tm_sec;
  return localAsUtc - now;
}

static void FillTmFromEpochWithOffset(int64_t epoch, int64_t offset, tm *out) {
  const int64_t local = epoch + offset;
  int64_t days = local / 86400;
  int64_t rem = local % 86400;
  if (rem < 0) {
    rem += 86400;
    days -= 1;
  }
  int y = 0;
  unsigned m = 0;
  unsigned d = 0;
  CivilFromDays(days, &y, &m, &d);
  out->tm_year = y - 1900;
  out->tm_mon = static_cast<int>(m) - 1;
  out->tm_mday = static_cast<int>(d);
  out->tm_hour = static_cast<int>(rem / 3600);
  out->tm_min = static_cast<int>((rem % 3600) / 60);
  out->tm_sec = static_cast<int>(rem % 60);
  int64_t wday = (days + 4) % 7;
  if (wday < 0) {
    wday += 7;
  }
  out->tm_wday = static_cast<int>(wday);
  const int64_t janFirst = DaysFromCivil(y, 1, 1);
  out->tm_yday = static_cast<int>(days - janFirst);
  out->tm_isdst = 0;
}
#endif  // _WIN32 civil-time fallback helpers

// Common failure message for out-of-range timestamps.
static void RaiseTimestampRange(LangModuleApi *api, const char *fn) {
  std::string msg = std::string(fn) + ": timestamp out of range";
  RaiseErr(api, "ValueError", msg.c_str());
}

#ifdef _WIN32
// The CRT strftime walks the format in the current CRT locale and rejects
// UTF-8 literal bytes as invalid multibyte characters, so a format carrying
// non-ASCII literals returns 0 from the byte-level loop and the result comes
// back empty. Mirror CPython's approach: decode the UTF-8 format to UTF-16,
// render through wcsftime (directive semantics mirror the narrow table and
// literals pass through as wide characters), and encode the result back to
// UTF-8. The growth loop keeps the same hard cap as the byte path.
static std::string StrftimeDynamicWide(const std::wstring &format, const tm &lt) {
  const size_t kStart = 256;
  const size_t kCapChars = 1 << 20;
  if (format.empty()) {
    return std::string();
  }
  std::wstring buf;
  size_t size = kStart;
  for (;;) {
    buf.resize(size);
    size_t written = wcsftime(&buf[0], size, format.c_str(), &lt);
    if (written > 0) {
      buf.resize(written);
      return lang::common::WideToU8(buf);
    }
    if (size >= kCapChars) {
      return std::string();
    }
    size *= 4;
  }
}
#endif

// Renders `lt` through strftime with a dynamically grown buffer. POSIX
// strftime returns 0 both for "buffer too small" (contents undefined) and
// for a legitimately empty result, so an empty format short-circuits and
// the growth loop stops at a hard cap: past it the format is treated as
// pathological and the call returns "" without throwing (the established
// non-throwing contract of this function). Windows strftime also returns 0
// for both conditions, and it additionally rejects UTF-8 literal bytes, so
// on Windows valid-UTF-8 formats render through the wide path above and the
// byte loop is the fallback for input the UTF-8 decoder rejects.
static std::string StrftimeDynamic(const char *format, const tm &lt) {
  const size_t kStart = 256;
  const size_t kCapBytes = 1 << 20;
  if (format[0] == '\0') {
    return std::string();
  }
#ifdef _WIN32
  if (lang::common::IsValidUtf8(format, strlen(format))) {
    return StrftimeDynamicWide(lang::common::U8ToWide(format), lt);
  }
#endif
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
  double secs = static_cast<double>(MonoNowNsApi(api)) / 1e9;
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
  return api->MakeInt(api, static_cast<long long>(MonoNowNsApi(api) / 1000000LL));
}

// monotonicNs() — steady clock nanoseconds as int64. Uptime nanoseconds
// exceed the inline Int47 range after ~38 hours, but the VM now heap-boxes
// wider int64 values, so the exact integer count is safe to return.
LangSlot TimeMonotonicNs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.monotonicNs")) {
    return api->MakeInt(api, 0);
  }
  return api->MakeInt(api, static_cast<long long>(MonoNowNsApi(api)));
}

// now() — wall-clock split into {sec: int, nsec: int}
LangSlot TimeNow(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (!CheckNoArgs(api, args, argc, "time.now")) {
    return api->NewContainer(api, LANG_CONTAINER_DICT);
  }
  const int64_t total = WallNowNsApi(api);
  int64_t sec = total / 1000000000LL;
  int64_t nsec = total % 1000000000LL;
  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, dict, MkStr(api, "sec"), api->MakeInt(api, sec), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "nsec"), api->MakeInt(api, nsec), LANG_SET_PUT);
  return dict;
}

// ============================================================
// strptime / mkTime
// ============================================================

namespace {

// Days since 1970-01-01 of a civil date (proleptic Gregorian).
int64_t DaysFromCivil(int64_t y, int m, int d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int yoe = static_cast<int>(y - era * 400);
  const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

bool IsLeap(int64_t y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); }

int DaysInMonth(int64_t y, int m) {
  static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && IsLeap(y)) {
    return 29;
  }
  return kDays[m - 1];
}

const char *const kMonthShort[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
const char *const kMonthLong[12] = {"January", "February", "March",     "April",   "May",      "June",
                                    "July",    "August",   "September", "October", "November", "December"};
const char *const kWdayShort[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
const char *const kWdayLong[7] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

bool StartsWithNoCase(const std::string &text, size_t pos, const char *prefix) {
  const size_t len = strlen(prefix);
  if (pos + len > text.size()) {
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    if (std::tolower(static_cast<unsigned char>(text[pos + i])) !=
        std::tolower(static_cast<unsigned char>(prefix[i]))) {
      return false;
    }
  }
  return true;
}

// Reads up to `maxDigits` decimal digits at pos into value; false when the
// field is absent.
bool ReadNumber(const std::string &text, size_t &pos, int maxDigits, int64_t &value) {
  if (pos >= text.size() || !isdigit(static_cast<unsigned char>(text[pos]))) {
    return false;
  }
  int digits = 0;
  value = 0;
  while (pos < text.size() && digits < maxDigits && isdigit(static_cast<unsigned char>(text[pos]))) {
    value = value * 10 + (text[pos] - '0');
    pos++;
    digits++;
  }
  return true;
}

// The fields strptime fills, with the defaults of a format that leaves them
// out: 1900-01-01 00:00:00.
struct ParsedTime {
  int64_t year = 1900;
  int month = 1;
  int day = 1;
  int hour = 0;
  int min = 0;
  int sec = 0;
  int yday = 0;          // set by %j
  int weekdayName = -1;  // set by %a / %A
  bool seenYear = false;
  bool seenMonth = false;
  bool seenDay = false;
  bool pm = false;
  bool hasAmPm = false;
  bool hasOffset = false;
  int64_t offsetSeconds = 0;
};

bool TimeInRange(const ParsedTime &t) {
  if (t.month < 1 || t.month > 12 || t.day < 1 || t.day > DaysInMonth(t.year, t.month)) {
    return false;
  }
  if (t.hasAmPm) {
    return t.hour >= 1 && t.hour <= 12 && t.min >= 0 && t.min <= 59 && t.sec >= 0 && t.sec <= 59;
  }
  return t.hour >= 0 && t.hour <= 23 && t.min >= 0 && t.min <= 59 && t.sec >= 0 && t.sec <= 59;
}

}  // namespace

// time.strptime(text, fmt) -> dict with the fields of time.localTime.
// The parser is written here rather than taken from the C library, which has
// no strptime on Windows, so every platform behaves the same.
LangSlot TimeStrptime(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  if (argc != 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "strptime requires (text, str) of type str");
    return api->MakeVoid(api);
  }
  const std::string text(args[0].value.strVal, LangSlotStrLen(&args[0]));
  const std::string fmt(args[1].value.strVal, LangSlotStrLen(&args[1]));
  ParsedTime t;
  size_t pos = 0;
  auto fail = [&](size_t at, const std::string &what) {
    const std::string message = "strptime: " + what + " at position " + std::to_string(at);
    RaiseErr(api, "ValueError", message.c_str());
  };
  for (size_t fi = 0; fi < fmt.size(); fi++) {
    const char fc = fmt[fi];
    if (fc != '%') {
      if (isspace(static_cast<unsigned char>(fc))) {
        while (pos < text.size() && isspace(static_cast<unsigned char>(text[pos]))) {
          pos++;
        }
        continue;
      }
      if (pos >= text.size() || text[pos] != fc) {
        fail(pos, "expected '" + std::string(1, fc) + "'");
        return api->MakeVoid(api);
      }
      pos++;
      continue;
    }
    fi++;
    if (fi >= fmt.size()) {
      fail(fi - 1, "stray '%' at the end of the format");
      return api->MakeVoid(api);
    }
    int64_t value = 0;
    int matched = -1;
    switch (fmt[fi]) {
      case '%':
        if (pos >= text.size() || text[pos] != '%') {
          fail(pos, "expected '%'");
          return api->MakeVoid(api);
        }
        pos++;
        break;
      case 'Y':
        if (!ReadNumber(text, pos, 4, value)) {
          fail(pos, "expected a year");
          return api->MakeVoid(api);
        }
        t.year = value;
        t.seenYear = true;
        break;
      case 'y':
        if (!ReadNumber(text, pos, 2, value)) {
          fail(pos, "expected a two-digit year");
          return api->MakeVoid(api);
        }
        t.year = value <= 68 ? 2000 + value : 1900 + value;
        t.seenYear = true;
        break;
      case 'm':
        if (!ReadNumber(text, pos, 2, value)) {
          fail(pos, "expected a month");
          return api->MakeVoid(api);
        }
        t.month = static_cast<int>(value);
        t.seenMonth = true;
        break;
      case 'd':
        if (!ReadNumber(text, pos, 2, value)) {
          fail(pos, "expected a day of the month");
          return api->MakeVoid(api);
        }
        t.day = static_cast<int>(value);
        t.seenDay = true;
        break;
      case 'H':
        if (!ReadNumber(text, pos, 2, value)) {
          fail(pos, "expected an hour");
          return api->MakeVoid(api);
        }
        t.hour = static_cast<int>(value);
        break;
      case 'M':
        if (!ReadNumber(text, pos, 2, value)) {
          fail(pos, "expected a minute");
          return api->MakeVoid(api);
        }
        t.min = static_cast<int>(value);
        break;
      case 'S':
        if (!ReadNumber(text, pos, 2, value)) {
          fail(pos, "expected a second");
          return api->MakeVoid(api);
        }
        t.sec = static_cast<int>(value);
        break;
      case 'j': {
        if (!ReadNumber(text, pos, 3, value) || value < 1 || value > 366) {
          fail(pos, "expected a day of the year");
          return api->MakeVoid(api);
        }
        // Resolved against the year once the whole format has been read.
        t.yday = static_cast<int>(value);
        t.seenMonth = true;
        t.seenDay = true;
        break;
      }
      case 'b':
      case 'B':
        for (int i = 0; i < 12; i++) {
          const char *name = fmt[fi] == 'b' ? kMonthShort[i] : kMonthLong[i];
          if (StartsWithNoCase(text, pos, name)) {
            matched = i;
            pos += strlen(name);
            break;
          }
        }
        if (matched < 0) {
          fail(pos, "expected a month name");
          return api->MakeVoid(api);
        }
        t.month = matched + 1;
        t.seenMonth = true;
        break;
      case 'a':
      case 'A':
        // The weekday name is checked against the date after the parse.
        for (int i = 0; i < 7; i++) {
          const char *name = fmt[fi] == 'a' ? kWdayShort[i] : kWdayLong[i];
          if (StartsWithNoCase(text, pos, name)) {
            matched = i;
            pos += strlen(name);
            break;
          }
        }
        if (matched < 0) {
          fail(pos, "expected a weekday name");
          return api->MakeVoid(api);
        }
        t.weekdayName = matched;
        break;
      case 'p':
        if (StartsWithNoCase(text, pos, "AM")) {
          t.hasAmPm = true;
          pos += 2;
        } else if (StartsWithNoCase(text, pos, "PM")) {
          t.hasAmPm = true;
          t.pm = true;
          pos += 2;
        } else {
          fail(pos, "expected 'AM' or 'PM'");
          return api->MakeVoid(api);
        }
        break;
      case 'z': {
        if (pos < text.size() && (text[pos] == 'Z' || text[pos] == 'z')) {
          pos++;
          t.hasOffset = true;
          break;
        }
        // "+HHMM" and "+HH:MM" are both accepted.
        if (pos + 4 >= text.size() || (text[pos] != '+' && text[pos] != '-') ||
            !isdigit(static_cast<unsigned char>(text[pos + 1])) ||
            !isdigit(static_cast<unsigned char>(text[pos + 2]))) {
          fail(pos, "expected a timezone offset such as +05:30, +0530 or Z");
          return api->MakeVoid(api);
        }
        size_t mmPos = pos + 3;
        if (text[pos + 3] == ':') {
          mmPos = pos + 4;
        }
        if (mmPos + 1 >= text.size() || !isdigit(static_cast<unsigned char>(text[mmPos])) ||
            !isdigit(static_cast<unsigned char>(text[mmPos + 1]))) {
          fail(pos, "expected a timezone offset such as +05:30, +0530 or Z");
          return api->MakeVoid(api);
        }
        const int hh = (text[pos + 1] - '0') * 10 + (text[pos + 2] - '0');
        const int mm = (text[mmPos] - '0') * 10 + (text[mmPos + 1] - '0');
        if (hh > 23 || mm > 59) {
          fail(pos, "invalid timezone offset");
          return api->MakeVoid(api);
        }
        t.offsetSeconds = hh * 3600 + mm * 60;
        if (text[pos] == '-') {
          t.offsetSeconds = -t.offsetSeconds;
        }
        t.hasOffset = true;
        pos = mmPos + 2;
        break;
      }
      default:
        fail(fi - 1, std::string("unsupported format directive '%") + fmt[fi] + "'");
        return api->MakeVoid(api);
    }
  }
  while (pos < text.size() && isspace(static_cast<unsigned char>(text[pos]))) {
    pos++;
  }
  if (pos != text.size()) {
    fail(pos, "unconverted text remains");
    return api->MakeVoid(api);
  }
  // %j fixes the date from the year and the day of the year.
  if (t.yday != 0) {
    int yday = t.yday;
    if ((yday > 365 && !IsLeap(t.year)) || yday < 1) {
      const std::string message =
        "strptime: day of the year " + std::to_string(yday) + " is out of range for " + std::to_string(t.year);
      RaiseErr(api, "ValueError", message.c_str());
      return api->MakeVoid(api);
    }
    t.month = 1;
    t.day = 1;
    while (yday > DaysInMonth(t.year, t.month)) {
      yday -= DaysInMonth(t.year, t.month);
      t.month++;
    }
    t.day = yday;
  }
  if (!TimeInRange(t)) {
    RaiseErr(api, "ValueError", "strptime: the fields are not a valid date and time");
    return api->MakeVoid(api);
  }
  if (t.hasAmPm) {
    t.hour = t.hour % 12 + (t.pm ? 12 : 0);
  }
  if (t.hasOffset) {
    // The instant is the wall-clock fields read in the given offset; the
    // result describes it in local time, like time.localTime does.
    const int64_t utc =
      DaysFromCivil(t.year, t.month, t.day) * 86400 + t.hour * 3600 + t.min * 60 + t.sec - t.offsetSeconds;
    time_t when = static_cast<time_t>(utc);
    tm lt{};
    if (!ConvertLocaltime(when, &lt)) {
      RaiseErr(api, "OSError", "strptime: the time is out of range");
      return api->MakeVoid(api);
    }
    return MakeTimeDict(api, &lt);
  }
  tm lt{};
  lt.tm_year = static_cast<int>(t.year - 1900);
  lt.tm_mon = t.month - 1;
  lt.tm_mday = t.day;
  lt.tm_hour = t.hour;
  lt.tm_min = t.min;
  lt.tm_sec = t.sec;
  lt.tm_isdst = -1;
  // The weekday follows from the date once the format gives the whole date;
  // then a weekday name in the format must agree with it. Without the whole
  // date the weekday name itself is what the result reports.
  int wday = static_cast<int>(((DaysFromCivil(t.year, t.month, t.day) + 4) % 7 + 7) % 7);
  if (t.weekdayName >= 0 && !(t.seenYear && t.seenMonth && t.seenDay)) {
    wday = t.weekdayName;
  }
  if (t.weekdayName >= 0 && t.seenYear && t.seenMonth && t.seenDay && t.weekdayName != wday) {
    RaiseErr(api, "ValueError", "strptime: the weekday name does not match the date");
    return api->MakeVoid(api);
  }
  lt.tm_wday = wday;
  lt.tm_yday = static_cast<int>(DaysFromCivil(t.year, t.month, t.day) - DaysFromCivil(t.year, 1, 1));
  return MakeTimeDict(api, &lt);
}

// time.mkTime(dict) -> int epoch seconds. The dictionary is read as local
// time; it is the inverse of time.localTime.
LangSlot TimeMkTime(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)data;
  if (argc != 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "mkTime requires a dict with year, month, day, hour, min and sec");
    return api->MakeVoid(api);
  }
  auto field = [&](const char *name, int64_t fallback, int64_t &out) -> bool {
    const LangSlot value = api->Get(api, args[0], MkStr(api, name), 0);
    if (value.type == LANG_SLOT_VOID || value.type == LANG_SLOT_INVALID) {
      out = fallback;
      return true;
    }
    if (value.type != LANG_SLOT_INT) {
      return false;
    }
    out = value.value.intVal;
    return true;
  };
  ParsedTime t;
  int64_t year = 0;
  int64_t month = 0;
  int64_t day = 0;
  int64_t hour = 0;
  int64_t min = 0;
  int64_t sec = 0;
  if (!field("year", 1900, year) || !field("month", 1, month) || !field("day", 1, day) || !field("hour", 0, hour) ||
      !field("min", 0, min) || !field("sec", 0, sec)) {
    RaiseErr(api, "TypeError", "mkTime: the fields of the dict must be int values");
    return api->MakeVoid(api);
  }
  t.year = year;
  t.month = static_cast<int>(month);
  t.day = static_cast<int>(day);
  t.hour = static_cast<int>(hour);
  t.min = static_cast<int>(min);
  t.sec = static_cast<int>(sec);
  if (t.year < 1900 || t.year > 9999 || !TimeInRange(t)) {
    RaiseErr(api, "ValueError", "mkTime: the fields are not a valid date and time between 1900 and 9999");
    return api->MakeVoid(api);
  }
  tm lt{};
  lt.tm_year = static_cast<int>(t.year - 1900);
  lt.tm_mon = t.month - 1;
  lt.tm_mday = t.day;
  lt.tm_hour = t.hour;
  lt.tm_min = t.min;
  lt.tm_sec = t.sec;
  lt.tm_isdst = -1;
  time_t when = mktime(&lt);
  if (when == static_cast<time_t>(-1) && (t.year != 1969 || t.month != 12 || t.day != 31)) {
#ifdef _WIN32
    // The Windows CRT refuses anything before 1970; the documented
    // 1900..9999 contract falls back to the civil conversion with the
    // current zone offset (no historical DST reconstruction - the OS cannot
    // provide it), keeping the strptime roundtrip self-consistent.
    when =
      static_cast<time_t>(DaysFromCivil(t.year, static_cast<unsigned>(t.month), static_cast<unsigned>(t.day)) * 86400 +
                          t.hour * 3600 + t.min * 60 + t.sec - CurrentZoneOffsetSeconds());
#else
    RaiseErr(api, "OSError", "mkTime: the time cannot be represented");
    return api->MakeVoid(api);
#endif
  }
  return api->MakeInt(api, static_cast<int64_t>(when));
}
