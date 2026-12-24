#include "os_adapter.h"
#include "lang_module.h"
#include "blocking_queue.h"

static const char *const kOsGetenvArgNames[] = {"name", "default"};
static const char *const kOsOpenUrlArgNames[] = {"url"};
static const LangFunctionReg kOsFunctions[] = {
  LANG_FUNC("getEnv", OsGetenv, nullptr, 2, kOsGetenvArgNames),
  LANG_FUNC("setEnv", OsSetenv, nullptr, 2, nullptr),
  LANG_FUNC("unsetEnv", OsUnsetenv, nullptr, 1, nullptr),
  LANG_FUNC("system", OsSystem, nullptr, 1, nullptr),
  LANG_FUNC("popen", OsPopen, nullptr, 2, nullptr),
  LANG_FUNC("spawn", OsSpawn, nullptr, 1, nullptr),
  LANG_FUNC("spawnProcess", OsSpawnProcess, nullptr, -1, nullptr),
  LANG_FUNC("popenBytes", OsPopenBytes, nullptr, 2, nullptr),
  LANG_FUNC("getCwd", OsGetcwd, nullptr, 0, nullptr),
  LANG_FUNC("chDir", OsChdir, nullptr, 1, nullptr),
  LANG_FUNC("tmpDir", OsTmpDir, nullptr, 0, nullptr),
  LANG_FUNC("mkTmpDir", OsMkTmpDir, nullptr, -1, nullptr),
  LANG_FUNC("mkTmpFile", OsMkTmpFile, nullptr, -1, nullptr),
  LANG_FUNC("uname", OsUname, nullptr, 0, nullptr),
  LANG_FUNC("pid", OsPid, nullptr, 0, nullptr),
  LANG_FUNC("ppid", OsPpid, nullptr, 0, nullptr),
  LANG_FUNC("getTermSize", OsGetTermSize, nullptr, 0, nullptr),
  LANG_FUNC("isatty", OsIsatty, nullptr, -1, nullptr),
  // camelCase alias: the snake_case original predates the module-function
  // naming rule and stays as an alias.
  LANG_FUNC("isAtty", OsIsatty, nullptr, -1, nullptr),
  LANG_FUNC("consoleOwned", OsConsoleOwned, nullptr, 0, nullptr),
  LANG_FUNC("uid", OsUid, nullptr, 0, nullptr),
  LANG_FUNC("gid", OsGid, nullptr, 0, nullptr),
  LANG_FUNC("chmod", OsChmod, nullptr, 2, nullptr),
  LANG_FUNC("kill", OsKill, nullptr, -1, nullptr),
  LANG_FUNC("sleep", OsSleep, nullptr, 1, nullptr),
  LANG_FUNC("hostname", OsHostname, nullptr, 0, nullptr),
  LANG_FUNC("openUrl", OsOpenUrl, nullptr, 1, kOsOpenUrlArgNames),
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

  if (LANG_REGISTER_FUNCTIONS(api, kOsFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
