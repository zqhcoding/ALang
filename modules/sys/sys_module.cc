#include "sys_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Trace hook functions
  api->RegisterFunction(api, "setTrace", SysSetTrace, 1);
  api->RegisterFunction(api, "clearTrace", SysClearTrace, 0);

  // System info and control
  api->RegisterFunction(api, "exit", SysExit, 1);
  api->RegisterFunction(api, "version", SysVersion, 0);
  api->RegisterFunction(api, "platform", SysPlatform, 0);

  // Attributes on namespace object: sys.version and sys.platform are also readable as attributes
  api->SetAttr(api, api->namespaceObj, "version", api->MakeString("v0.1"));
  api->SetAttr(api, api->namespaceObj, "platform", api->MakeString("linux"));

  return 0;
}
