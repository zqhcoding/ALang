#include "sys_adapter.h"
#include "lang_module.h"

// Borrows a raw Object pointer as a container slot for the Get/Set protocol
// entries. The container argument is never consumed, so no pin is taken.
static LangSlot ObjSlot(void *obj) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  s.value.objVal = obj;
  return s;
}

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

static const LangFunctionReg kSysFunctions[] = {
  // Trace hook functions
  {"setTrace", SysSetTrace, nullptr, 1, nullptr},
  {"clearTrace", SysClearTrace, nullptr, 0, nullptr},
  // System info and control
  {"exit", SysExit, nullptr, 1, nullptr},
  {"coroId", SysCoroId, nullptr, 0, nullptr},
  {"tid", SysTid, nullptr, 0, nullptr},
  // Stack frame introspection
  {"frame", SysFrame, nullptr, 1, nullptr},
  {"modules", SysModules, nullptr, 0, nullptr},
  // Process memory footprint (rssKb/dataKb/sizeKb dict)
  {"processMemory", SysProcessMemory, nullptr, 1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kSysFunctions);

  // Attributes: sys.version and sys.platform are read as attributes (not function calls)
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "version", strlen("version")), MkStr(api, "v0.1"),
           LANG_SET_PUT);
#ifdef _WIN32
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "platform", strlen("platform")), MkStr(api, "windows"),
           LANG_SET_PUT);
#elif defined(__APPLE__)
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "platform", strlen("platform")), MkStr(api, "darwin"),
           LANG_SET_PUT);
#else
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "platform", strlen("platform")), MkStr(api, "linux"),
           LANG_SET_PUT);
#endif
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "argv", strlen("argv")),
           api->Vm(api)->GetScriptArgv(api), LANG_SET_PUT);
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "opts", strlen("opts")),
           api->Vm(api)->GetScriptOpts(api), LANG_SET_PUT);
  // New SPEC attrs: executable path and module search path list
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "executable", strlen("executable")),
           SysExecutable(api, nullptr, nullptr, 0), LANG_SET_PUT);
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "path", strlen("path")),
           SysPath(api, nullptr, nullptr, 0), LANG_SET_PUT);

  return 0;
}
