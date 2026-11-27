#include "sys_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Trace hook functions
  api->RegisterFunctionN(api, "setTrace", SysSetTrace, 1, nullptr);
  api->RegisterFunctionN(api, "clearTrace", SysClearTrace, 0, nullptr);

  // System info and control
  api->RegisterFunctionN(api, "exit", SysExit, 1, nullptr);
  api->RegisterFunctionN(api, "coroId", SysCoroId, 0, nullptr);
  api->RegisterFunctionN(api, "tid", SysTid, 0, nullptr);

  // Stack frame introspection
  api->RegisterFunctionN(api, "frame", SysFrame, 1, nullptr);
  api->RegisterFunctionN(api, "modules", SysModules, 0, nullptr);

  // Process memory footprint (rssKb/dataKb/sizeKb dict)
  api->RegisterFunctionN(api, "processMemory", SysProcessMemory, 1, nullptr);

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
