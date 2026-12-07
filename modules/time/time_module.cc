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

  api->RegisterFunction(api, "time", TimeTime, 0, nullptr);
  api->RegisterFunction(api, "timeMs", TimeTimeMs, 0, nullptr);
  api->RegisterFunction(api, "timeNs", TimeTimeNs, 0, nullptr);
  api->RegisterFunction(api, "sleep", TimeSleep, 1, nullptr);
  api->RegisterFunction(api, "strftime", TimeStrftime, 2, nullptr);
  api->RegisterFunction(api, "localTime", TimeLocaltime, 1, nullptr);
  api->RegisterFunction(api, "gmTime", TimeGmtime, 1, nullptr);
  api->RegisterFunction(api, "clock", TimeClock, 0, nullptr);
  api->RegisterFunction(api, "monotonic", TimeMonotonic, 0, nullptr);
  api->RegisterFunction(api, "monotonicMs", TimeMonotonicMs, 0, nullptr);
  api->RegisterFunction(api, "monotonicNs", TimeMonotonicNs, 0, nullptr);
  api->RegisterFunction(api, "now", TimeNow, 0, nullptr);

  return 0;
}