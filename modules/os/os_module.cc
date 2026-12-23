#include "os_adapter.h"
#include "lang_module.h"
#include "blocking_queue.h"

static const char *const kOsGetenvArgNames[] = {"name", "default"};
static const char *const kOsOpenUrlArgNames[] = {"url"};
static const LangFunctionReg kOsFunctions[] = {
  {"getEnv", OsGetenv, nullptr, 2, kOsGetenvArgNames},
  {"setEnv", OsSetenv, nullptr, 2, nullptr},
  {"unsetEnv", OsUnsetenv, nullptr, 1, nullptr},
  {"system", OsSystem, nullptr, 1, nullptr},
  {"popen", OsPopen, nullptr, 2, nullptr},
  {"spawn", OsSpawn, nullptr, 1, nullptr},
  {"spawnProcess", OsSpawnProcess, nullptr, -1, nullptr},
  {"popenBytes", OsPopenBytes, nullptr, 2, nullptr},
  {"getCwd", OsGetcwd, nullptr, 0, nullptr},
  {"chDir", OsChdir, nullptr, 1, nullptr},
  {"tmpDir", OsTmpDir, nullptr, 0, nullptr},
  {"mkTmpDir", OsMkTmpDir, nullptr, -1, nullptr},
  {"mkTmpFile", OsMkTmpFile, nullptr, -1, nullptr},
  {"uname", OsUname, nullptr, 0, nullptr},
  {"pid", OsPid, nullptr, 0, nullptr},
  {"ppid", OsPpid, nullptr, 0, nullptr},
  {"getTermSize", OsGetTermSize, nullptr, 0, nullptr},
  {"isatty", OsIsatty, nullptr, -1, nullptr},
  // camelCase alias: the snake_case original predates the module-function
  // naming rule and stays as an alias.
  {"isAtty", OsIsatty, nullptr, -1, nullptr},
  {"consoleOwned", OsConsoleOwned, nullptr, 0, nullptr},
  {"uid", OsUid, nullptr, 0, nullptr},
  {"gid", OsGid, nullptr, 0, nullptr},
  {"chmod", OsChmod, nullptr, 2, nullptr},
  {"kill", OsKill, nullptr, -1, nullptr},
  {"sleep", OsSleep, nullptr, 1, nullptr},
  {"hostname", OsHostname, nullptr, 0, nullptr},
  {"openUrl", OsOpenUrl, nullptr, 1, kOsOpenUrlArgNames},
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

  api->RegisterFunctions(api, kOsFunctions);

  return 0;
}