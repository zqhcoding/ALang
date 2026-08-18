#include "os_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "getEnv", OsGetenv, 1);
  api->RegisterFunction(api, "setEnv", OsSetenv, 2);
  api->RegisterFunction(api, "unsetEnv", OsUnsetenv, 1);
  api->RegisterFunction(api, "system", OsSystem, 1);
  api->RegisterFunction(api, "popen", OsPopen, 2);
  api->RegisterFunction(api, "popenBytes", OsPopenBytes, 2);
  api->RegisterFunction(api, "getCwd", OsGetcwd, 0);
  api->RegisterFunction(api, "chdir", OsChdir, 1);
  api->RegisterFunction(api, "uname", OsUname, 0);
  api->RegisterFunction(api, "pid", OsPid, 0);
  api->RegisterFunction(api, "ppid", OsPpid, 0);
  api->RegisterFunction(api, "getTermSize", OsGetTermSize, 0);

  return 0;
}