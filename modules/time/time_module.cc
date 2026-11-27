#include "time_adapter.h"
#include "lang_module.h"
#include "blocking_queue.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Register the native wait-point hooks on this module copy of the work
  // queue: the saturation fallback runs work items inline on the
  // submitting executor, and those blocking syscalls must be registered
  // quiescent for the GC safepoint quorum (no-op on pool worker threads).
  if (api->BeginNativeWait != nullptr && api->EndNativeWait != nullptr) {
    BlockingWorkQueue::Instance().SetWaitPointHooks(
      [](void *a) { static_cast<LangModuleApi *>(a)->BeginNativeWait(static_cast<LangModuleApi *>(a)); },
      [](void *a) { static_cast<LangModuleApi *>(a)->EndNativeWait(static_cast<LangModuleApi *>(a)); }, api);
  }

  api->RegisterFunctionN(api, "time", TimeTime, 0, nullptr);
  api->RegisterFunctionN(api, "timeMs", TimeTimeMs, 0, nullptr);
  api->RegisterFunctionN(api, "timeNs", TimeTimeNs, 0, nullptr);
  api->RegisterFunctionN(api, "sleep", TimeSleep, 1, nullptr);
  api->RegisterFunctionN(api, "strftime", TimeStrftime, 2, nullptr);
  api->RegisterFunctionN(api, "localTime", TimeLocaltime, 1, nullptr);
  api->RegisterFunctionN(api, "gmTime", TimeGmtime, 1, nullptr);
  api->RegisterFunctionN(api, "clock", TimeClock, 0, nullptr);
  api->RegisterFunctionN(api, "monotonic", TimeMonotonic, 0, nullptr);
  api->RegisterFunctionN(api, "monotonicMs", TimeMonotonicMs, 0, nullptr);
  api->RegisterFunctionN(api, "monotonicNs", TimeMonotonicNs, 0, nullptr);
  api->RegisterFunctionN(api, "now", TimeNow, 0, nullptr);

  return 0;
}