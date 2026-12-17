#include "os_adapter.h"
#include "lang_module.h"
#include "blocking_queue.h"

static const char *const kOsGetenvArgNames[] = {"name", "default"};
static const char *const kOsOpenUrlArgNames[] = {"url"};
static const LangFunctionReg kOsFunctions[] = {
  {"getEnv", OsGetenv, 2, kOsGetenvArgNames},
  {"setEnv", OsSetenv, 2, nullptr},
  {"unsetEnv", OsUnsetenv, 1, nullptr},
  {"system", OsSystem, 1, nullptr},
  {"popen", OsPopen, 2, nullptr},
  {"spawn", OsSpawn, 1, nullptr},
  {"popenBytes", OsPopenBytes, 2, nullptr},
  {"getCwd", OsGetcwd, 0, nullptr},
  {"chDir", OsChdir, 1, nullptr},
  {"tmpDir", OsTmpDir, 0, nullptr},
  {"mkTmpDir", OsMkTmpDir, -1, nullptr},
  {"mkTmpFile", OsMkTmpFile, -1, nullptr},
  {"uname", OsUname, 0, nullptr},
  {"pid", OsPid, 0, nullptr},
  {"ppid", OsPpid, 0, nullptr},
  {"getTermSize", OsGetTermSize, 0, nullptr},
  {"isatty", OsIsatty, -1, nullptr},
  // camelCase alias: the snake_case original predates the module-function
  // naming rule and stays as an alias.
  {"isAtty", OsIsatty, -1, nullptr},
  {"consoleOwned", OsConsoleOwned, 0, nullptr},
  {"uid", OsUid, 0, nullptr},
  {"gid", OsGid, 0, nullptr},
  {"chmod", OsChmod, 2, nullptr},
  {"kill", OsKill, -1, nullptr},
  {"sleep", OsSleep, 1, nullptr},
  {"hostname", OsHostname, 0, nullptr},
  {"openUrl", OsOpenUrl, 1, kOsOpenUrlArgNames},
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

  api->RegisterFunctions(api, kOsFunctions);

  return 0;
}