#include "time_adapter.h"
#include "lang_module.h"
#include "blocking_queue.h"

static const LangFunctionReg kTimeFunctions[] = {
  LANG_FUNC("time", TimeTime, nullptr, 0, nullptr),
  LANG_FUNC("timeMs", TimeTimeMs, nullptr, 0, nullptr),
  LANG_FUNC("timeNs", TimeTimeNs, nullptr, 0, nullptr),
  LANG_FUNC("sleep", TimeSleep, nullptr, 1, nullptr),
  LANG_FUNC("strftime", TimeStrftime, nullptr, 2, nullptr),
  LANG_FUNC("localTime", TimeLocaltime, nullptr, 1, nullptr),
  LANG_FUNC("gmTime", TimeGmtime, nullptr, 1, nullptr),
  LANG_FUNC("clock", TimeClock, nullptr, 0, nullptr),
  LANG_FUNC("monotonic", TimeMonotonic, nullptr, 0, nullptr),
  LANG_FUNC("monotonicMs", TimeMonotonicMs, nullptr, 0, nullptr),
  LANG_FUNC("monotonicNs", TimeMonotonicNs, nullptr, 0, nullptr),
  LANG_FUNC("now", TimeNow, nullptr, 0, nullptr),
  LANG_FUNC("strptime", TimeStrptime, nullptr, 2, nullptr),
  LANG_FUNC("mkTime", TimeMkTime, nullptr, 1, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  // Register the native wait-point hooks on this module copy of the work
  // queue: the saturation fallback runs work items inline on the
  // submitting executor, and those blocking syscalls must be registered
  // quiescent for the GC safepoint quorum (no-op on pool worker threads).
  if (api->vm->BeginNativeWait != nullptr && api->vm->EndNativeWait != nullptr) {
    BlockingWorkQueue::Instance().SetWaitPointHooks(
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->vm->BeginNativeWait(api);
      },
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->vm->EndNativeWait(api);
      },
      api);
  }

  if (LANG_REGISTER_FUNCTIONS(api, kTimeFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
