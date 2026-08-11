#include "time_adapter.h"
#include "time_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"

#include <chrono>
#include <ctime>
#include <cstring>
#include <thread>

// Free a TimeAsyncContext held in a HeapFrame's coroNativeContext. Passed to
// CoroBlockWithCleanup so VM shutdown can free timer contexts from coroutines
// abandoned in CORO_WAITING state (otherwise leaked at process exit).
static void TimeCoroContextCleanup(void *ctx) {
  TimeAsyncContextFree(static_cast<TimeAsyncContext *>(ctx));
}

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

LangSlot TimeTimeNs(LangModuleApi *api, LangSlot *args, int argc) {
  auto now = std::chrono::system_clock::now();
  double ns = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
  return api->MakeFloat(ns);
}

// Timer callback for lang::EventLoop mode — called when timer expires, resumes coroutine
static void OnTimeSleepExpired(void *ctx) {
  auto *tc = (TimeAsyncContext *)ctx;
  auto *api = (LangModuleApi *)tc->alangApi;
  api->CoroUnblock(api, tc->alangCoro, tc);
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

  if (argc < 1) {
    return api->MakeVoid();
  }
  double secs = 0.0;
  if (args[0].type == LANG_SLOT_FLOAT) {
    secs = args[0].value.floatVal;
  } else if (args[0].type == LANG_SLOT_INT) {
    // int → milliseconds, float → seconds
    secs = static_cast<double>(args[0].value.intVal) / 1000.0;
  }

  // Not in coroutine context — synchronous fallback
  if (api->heapFrame == nullptr) {
    std::this_thread::sleep_for(std::chrono::duration<double>(secs));
    return api->MakeVoid();
  }

  uint32_t delayMs = (uint32_t)(secs * 1000.0);

  TimeAsyncContext *ctx = TimeAsyncContextNew();
  ctx->alangCoro = api->heapFrame;
  ctx->alangApi = api;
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
            auto *api = (LangModuleApi *)tc->alangApi;
            api->CoroUnblock(api, tc->alangCoro, tc);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, ctx, TimeCoroContextCleanup);
  return api->MakeVoid();
}

LangSlot TimeStrftime(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_FLOAT) {
    return api->MakeString("");
  }
  time_t ts = static_cast<time_t>(args[1].value.floatVal);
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
  if (argc < 1 || args[0].type != LANG_SLOT_FLOAT) {
    return api->MakeDict(api);
  }
  time_t ts = static_cast<time_t>(args[0].value.floatVal);
  tm lt;
#ifdef _WIN32
  localtime_s(&lt, &ts);
#else
  localtime_r(&ts, &lt);
#endif
  return MakeTimeDict(api, &lt);
}

LangSlot TimeGmtime(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FLOAT) {
    return api->MakeDict(api);
  }
  time_t ts = static_cast<time_t>(args[0].value.floatVal);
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
