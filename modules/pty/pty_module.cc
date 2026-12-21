#include "pty_adapter.h"
#include "lang_module.h"
#include "blocking_queue.h"

static const LangFunctionReg kPtyFunctions[] = {
  {"spawn", PtySpawn, nullptr, -1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Domain-table readiness: this module reads the VM environment table
  // (Wrap/Unwrap). A VM built against an older header has a shorter table;
  // refuse to load instead of reading entries it never set.
  if (!LangTableReady(api->Vm(api), sizeof(LangVmApi))) {
    return 1;
  }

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

  api->RegisterFunctions(api, kPtyFunctions);

  return 0;
}
