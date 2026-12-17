#include "sys_adapter.h"
#include "lang_module.h"

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(s, strlen(s)); }

static const LangFunctionReg kSysFunctions[] = {
  // Trace hook functions
  {"setTrace", SysSetTrace, 1, nullptr},
  {"clearTrace", SysClearTrace, 0, nullptr},
  // System info and control
  {"exit", SysExit, 1, nullptr},
  {"coroId", SysCoroId, 0, nullptr},
  {"tid", SysTid, 0, nullptr},
  // Stack frame introspection
  {"frame", SysFrame, 1, nullptr},
  {"modules", SysModules, 0, nullptr},
  // Process memory footprint (rssKb/dataKb/sizeKb dict)
  {"processMemory", SysProcessMemory, 1, nullptr},
  {nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kSysFunctions);

  // Attributes: sys.version and sys.platform are read as attributes (not function calls)
  api->SetAttr(api, api->Module(api), "version", MkStr(api, "v0.1"));
#ifdef _WIN32
  api->SetAttr(api, api->Module(api), "platform", MkStr(api, "windows"));
#elif defined(__APPLE__)
  api->SetAttr(api, api->Module(api), "platform", MkStr(api, "darwin"));
#else
  api->SetAttr(api, api->Module(api), "platform", MkStr(api, "linux"));
#endif
  api->SetAttr(api, api->Module(api), "argv", api->Vm(api)->GetScriptArgv(api));
  api->SetAttr(api, api->Module(api), "opts", api->Vm(api)->GetScriptOpts(api));
  // New SPEC attrs: executable path and module search path list
  api->SetAttr(api, api->Module(api), "executable", SysExecutable(api, nullptr, 0));
  api->SetAttr(api, api->Module(api), "path", SysPath(api, nullptr, 0));

  return 0;
}
