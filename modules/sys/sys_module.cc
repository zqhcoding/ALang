#include "sys_adapter.h"
#include "lang_module.h"

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

static const LangFunctionReg kSysFunctions[] = {
  // Trace hook functions
  LANG_FUNC("setTrace", SysSetTrace, nullptr, 1, nullptr),
  LANG_FUNC("clearTrace", SysClearTrace, nullptr, 0, nullptr),
  // System info and control
  LANG_FUNC("exit", SysExit, nullptr, 1, nullptr),
  LANG_FUNC("coroId", SysCoroId, nullptr, 0, nullptr),
  LANG_FUNC("tid", SysTid, nullptr, 0, nullptr),
  // Stack frame introspection
  LANG_FUNC("frame", SysFrame, nullptr, 1, nullptr),
  LANG_FUNC("modules", SysModules, nullptr, 0, nullptr),
  // Process memory footprint (rssKb/dataKb/sizeKb dict)
  LANG_FUNC("processMemory", SysProcessMemory, nullptr, 1, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kSysFunctions)) {
    return 1;
  }

  // Attributes: sys.version and sys.platform are read as attributes (not function calls)
  api->Set(api, api->Module(api), api->MakeString(api, "version", strlen("version")), MkStr(api, "v0.1"), LANG_SET_PUT);
#ifdef _WIN32
  api->Set(api, api->Module(api), api->MakeString(api, "platform", strlen("platform")), MkStr(api, "windows"),
           LANG_SET_PUT);
#elif defined(__APPLE__)
  api->Set(api, api->Module(api), api->MakeString(api, "platform", strlen("platform")), MkStr(api, "darwin"),
           LANG_SET_PUT);
#else
  api->Set(api, api->Module(api), api->MakeString(api, "platform", strlen("platform")), MkStr(api, "linux"),
           LANG_SET_PUT);
#endif
  api->Set(api, api->Module(api), api->MakeString(api, "argv", strlen("argv")), api->vm->GetScriptArgv(api),
           LANG_SET_PUT);
  api->Set(api, api->Module(api), api->MakeString(api, "opts", strlen("opts")), api->vm->GetScriptOpts(api),
           LANG_SET_PUT);
  // New SPEC attrs: executable path and module search path list
  api->Set(api, api->Module(api), api->MakeString(api, "executable", strlen("executable")),
           SysExecutable(api, nullptr, nullptr, 0), LANG_SET_PUT);
  api->Set(api, api->Module(api), api->MakeString(api, "path", strlen("path")), SysPath(api, nullptr, nullptr, 0),
           LANG_SET_PUT);

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
