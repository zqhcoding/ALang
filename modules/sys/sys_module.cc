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
  api->RegisterFunction(api, "coroId", SysCoroId, 0);
  api->RegisterFunction(api, "tid", SysTid, 0);
  // True when running from a packed single-file executable (spec 25.5)
  api->RegisterFunction(api, "isPacked", SysIsPacked, 0);

  // Stack frame introspection
  api->RegisterFunction(api, "frame", SysFrame, 1);
  api->RegisterFunction(api, "modules", SysModules, 0);

  // Process memory footprint (rssKb/dataKb/sizeKb dict)
  api->RegisterFunction(api, "processMemory", SysProcessMemory, 1);

  // Attributes: sys.version and sys.platform are read as attributes (not function calls)
  api->SetAttr(api, api->namespaceObj, "version", api->MakeString("v0.1"));
#ifdef _WIN32
  api->SetAttr(api, api->namespaceObj, "platform", api->MakeString("windows"));
#elif defined(__APPLE__)
  api->SetAttr(api, api->namespaceObj, "platform", api->MakeString("darwin"));
#else
  api->SetAttr(api, api->namespaceObj, "platform", api->MakeString("linux"));
#endif
  api->SetAttr(api, api->namespaceObj, "argv", api->GetScriptArgv(api));
  api->SetAttr(api, api->namespaceObj, "opts", api->GetScriptOpts(api));
  // New SPEC attrs: executable path and module search path list
  api->SetAttr(api, api->namespaceObj, "executable", SysExecutable(api, nullptr, 0));
  api->SetAttr(api, api->namespaceObj, "path", SysPath(api, nullptr, 0));

  return 0;
}
