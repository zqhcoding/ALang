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
    api->RegisterFunction(api, "getEnv", OsGetenv, 2, names);
  }
  api->RegisterFunction(api, "setEnv", OsSetenv, 2, nullptr);
  api->RegisterFunction(api, "unsetEnv", OsUnsetenv, 1, nullptr);
  api->RegisterFunction(api, "system", OsSystem, 1, nullptr);
  api->RegisterFunction(api, "popen", OsPopen, 2, nullptr);
  api->RegisterFunction(api, "spawn", OsSpawn, 1, nullptr);
  api->RegisterFunction(api, "popenBytes", OsPopenBytes, 2, nullptr);
  api->RegisterFunction(api, "getCwd", OsGetcwd, 0, nullptr);
  api->RegisterFunction(api, "chDir", OsChdir, 1, nullptr);
  api->RegisterFunction(api, "tmpDir", OsTmpDir, 0, nullptr);
  api->RegisterFunction(api, "mkTmpDir", OsMkTmpDir, -1, nullptr);
  api->RegisterFunction(api, "mkTmpFile", OsMkTmpFile, -1, nullptr);
  api->RegisterFunction(api, "uname", OsUname, 0, nullptr);
  api->RegisterFunction(api, "pid", OsPid, 0, nullptr);
  api->RegisterFunction(api, "ppid", OsPpid, 0, nullptr);
  api->RegisterFunction(api, "getTermSize", OsGetTermSize, 0, nullptr);
  api->RegisterFunction(api, "isatty", OsIsatty, -1, nullptr);
  // camelCase spelling (the naming rule for module functions): the snake_case
  // original predates the rule and stays as an alias.
  api->RegisterFunction(api, "isAtty", OsIsatty, -1, nullptr);
  api->RegisterFunction(api, "consoleOwned", OsConsoleOwned, 0, nullptr);
  api->RegisterFunction(api, "uid", OsUid, 0, nullptr);
  api->RegisterFunction(api, "gid", OsGid, 0, nullptr);
  api->RegisterFunction(api, "chmod", OsChmod, 2, nullptr);
  api->RegisterFunction(api, "kill", OsKill, -1, nullptr);
  api->RegisterFunction(api, "sleep", OsSleep, 1, nullptr);
  api->RegisterFunction(api, "hostname", OsHostname, 0, nullptr);
  {
    static const char *names[] = {"url"};
    api->RegisterFunction(api, "openUrl", OsOpenUrl, 1, names);
  }

  return 0;
}