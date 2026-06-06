#include "os_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "getenv", OsGetenv, 1);
  api->RegisterFunction(api, "setenv", OsSetenv, 2);
  api->RegisterFunction(api, "unsetenv", OsUnsetenv, 1);
  api->RegisterFunction(api, "system", OsSystem, 1);
  api->RegisterFunction(api, "popen", OsPopen, 2);
  api->RegisterFunction(api, "getcwd", OsGetcwd, 0);
  api->RegisterFunction(api, "chdir", OsChdir, 1);
  api->RegisterFunction(api, "uname", OsUname, 0);
  api->RegisterFunction(api, "pid", OsPid, 0);
  api->RegisterFunction(api, "ppid", OsPpid, 0);

  return 0;
}