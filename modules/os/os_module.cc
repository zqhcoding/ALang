#include "os_adapter.h"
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

  {
    static const char *names[] = {"name", "default"};
    api->RegisterFunctionN(api, "getEnv", OsGetenv, 2, names);
  }
  api->RegisterFunctionN(api, "setEnv", OsSetenv, 2, nullptr);
  api->RegisterFunctionN(api, "unsetEnv", OsUnsetenv, 1, nullptr);
  api->RegisterFunctionN(api, "system", OsSystem, 1, nullptr);
  api->RegisterFunctionN(api, "popen", OsPopen, 2, nullptr);
  api->RegisterFunctionN(api, "spawn", OsSpawn, 1, nullptr);
  api->RegisterFunctionN(api, "popenBytes", OsPopenBytes, 2, nullptr);
  api->RegisterFunctionN(api, "getCwd", OsGetcwd, 0, nullptr);
  api->RegisterFunctionN(api, "chDir", OsChdir, 1, nullptr);
  api->RegisterFunctionN(api, "tmpDir", OsTmpDir, 0, nullptr);
  api->RegisterFunctionN(api, "mkTmpDir", OsMkTmpDir, -1, nullptr);
  api->RegisterFunctionN(api, "mkTmpFile", OsMkTmpFile, -1, nullptr);
  api->RegisterFunctionN(api, "uname", OsUname, 0, nullptr);
  api->RegisterFunctionN(api, "pid", OsPid, 0, nullptr);
  api->RegisterFunctionN(api, "ppid", OsPpid, 0, nullptr);
  api->RegisterFunctionN(api, "getTermSize", OsGetTermSize, 0, nullptr);
  api->RegisterFunctionN(api, "isatty", OsIsatty, -1, nullptr);
  api->RegisterFunctionN(api, "consoleOwned", OsConsoleOwned, 0, nullptr);
  api->RegisterFunctionN(api, "uid", OsUid, 0, nullptr);
  api->RegisterFunctionN(api, "gid", OsGid, 0, nullptr);
  api->RegisterFunctionN(api, "chmod", OsChmod, 2, nullptr);
  api->RegisterFunctionN(api, "kill", OsKill, -1, nullptr);
  api->RegisterFunctionN(api, "sleep", OsSleep, 1, nullptr);
  api->RegisterFunctionN(api, "hostname", OsHostname, 0, nullptr);
  {
    static const char *names[] = {"url"};
    api->RegisterFunctionN(api, "openUrl", OsOpenUrl, 1, names);
  }

  return 0;
}