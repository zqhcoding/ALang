#include "pty_adapter.h"
#include "lang_module.h"
#include "blocking_queue.h"

static const LangFunctionReg kPtyFunctions[] = {
  LANG_FUNC("spawn", PtySpawn, nullptr, -1, nullptr),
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

  if (LANG_REGISTER_FUNCTIONS(api, kPtyFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
