#include "time_adapter.h"
#include "lang_module.h"
#include "blocking_queue.h"

static const LangFunctionReg kTimeFunctions[] = {
  {"time", TimeTime, 0, nullptr},
  {"timeMs", TimeTimeMs, 0, nullptr},
  {"timeNs", TimeTimeNs, 0, nullptr},
  {"sleep", TimeSleep, 1, nullptr},
  {"strftime", TimeStrftime, 2, nullptr},
  {"localTime", TimeLocaltime, 1, nullptr},
  {"gmTime", TimeGmtime, 1, nullptr},
  {"clock", TimeClock, 0, nullptr},
  {"monotonic", TimeMonotonic, 0, nullptr},
  {"monotonicMs", TimeMonotonicMs, 0, nullptr},
  {"monotonicNs", TimeMonotonicNs, 0, nullptr},
  {"now", TimeNow, 0, nullptr},
  {nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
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