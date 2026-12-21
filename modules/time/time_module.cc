#include "time_adapter.h"
#include "lang_module.h"
#include "blocking_queue.h"

static const LangFunctionReg kTimeFunctions[] = {
  {"time", TimeTime, nullptr, 0, nullptr},
  {"timeMs", TimeTimeMs, nullptr, 0, nullptr},
  {"timeNs", TimeTimeNs, nullptr, 0, nullptr},
  {"sleep", TimeSleep, nullptr, 1, nullptr},
  {"strftime", TimeStrftime, nullptr, 2, nullptr},
  {"localTime", TimeLocaltime, nullptr, 1, nullptr},
  {"gmTime", TimeGmtime, nullptr, 1, nullptr},
  {"clock", TimeClock, nullptr, 0, nullptr},
  {"monotonic", TimeMonotonic, nullptr, 0, nullptr},
  {"monotonicMs", TimeMonotonicMs, nullptr, 0, nullptr},
  {"monotonicNs", TimeMonotonicNs, nullptr, 0, nullptr},
  {"now", TimeNow, nullptr, 0, nullptr},
  {"strptime", TimeStrptime, nullptr, 2, nullptr},
  {"mkTime", TimeMkTime, nullptr, 1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Domain-table readiness: this module reads the coroutine table (Park /
  // Wake / CancelWake). A VM built against an older header has a shorter
  // table; refuse to load instead of reading entries it never set.
  if (!LangTableReady(api->Coro(api), sizeof(LangCoroApi))) {
    return 1;
  }

  // Register the native wait-point hooks on this module copy of the work
  // queue: the saturation fallback runs work items inline on the
  // submitting executor, and those blocking syscalls must be registered
  // quiescent for the GC safepoint quorum (no-op on pool worker threads).
  if (api->Vm(api)->BeginNativeWait != nullptr && api->Vm(api)->EndNativeWait != nullptr) {
    BlockingWorkQueue::Instance().SetWaitPointHooks(
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->Vm(api)->BeginNativeWait(api);
      },
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->Vm(api)->EndNativeWait(api);
      },
      api);
  }

  api->RegisterFunctions(api, kTimeFunctions);

  return 0;
}