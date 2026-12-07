#include "sys_adapter.h"
#include "lang_module.h"

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(s, strlen(s)); }

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Trace hook functions
  api->RegisterFunction(api, "setTrace", SysSetTrace, 1, nullptr);
  api->RegisterFunction(api, "clearTrace", SysClearTrace, 0, nullptr);

  // System info and control
  api->RegisterFunction(api, "exit", SysExit, 1, nullptr);
  api->RegisterFunction(api, "coroId", SysCoroId, 0, nullptr);
  api->RegisterFunction(api, "tid", SysTid, 0, nullptr);

  // Stack frame introspection
  api->RegisterFunction(api, "frame", SysFrame, 1, nullptr);
  api->RegisterFunction(api, "modules", SysModules, 0, nullptr);

  // Process memory footprint (rssKb/dataKb/sizeKb dict)
  api->RegisterFunction(api, "processMemory", SysProcessMemory, 1, nullptr);

  // Attributes: sys.version and sys.platform are read as attributes (not function calls)
  api->SetAttr(api, api->namespaceObj, "version", MkStr(api, "v0.1"));
#ifdef _WIN32
  api->SetAttr(api, api->namespaceObj, "platform", MkStr(api, "windows"));
#elif defined(__APPLE__)
  api->SetAttr(api, api->namespaceObj, "platform", MkStr(api, "darwin"));
#else
  api->SetAttr(api, api->namespaceObj, "platform", MkStr(api, "linux"));
#endif
  api->SetAttr(api, api->namespaceObj, "argv", api->GetScriptArgv(api));
  api->SetAttr(api, api->namespaceObj, "opts", api->GetScriptOpts(api));
  // New SPEC attrs: executable path and module search path list
  api->SetAttr(api, api->namespaceObj, "executable", SysExecutable(api, nullptr, 0));
  api->SetAttr(api, api->namespaceObj, "path", SysPath(api, nullptr, 0));

  return 0;
}
