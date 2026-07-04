#include "sys_adapter.h"

#include <cstdlib>
#include <string>

LangSlot SysSetTrace(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    api->ThrowError(api, "sys.setTrace expects a function argument");
    return api->MakeVoid();
  }
  api->SetTraceHook(api, args[0]);
  return api->MakeVoid();
}

LangSlot SysClearTrace(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot voidSlot = api->MakeVoid();
  api->SetTraceHook(api, voidSlot);
  return api->MakeVoid();
}

LangSlot SysExit(LangModuleApi *api, LangSlot *args, int argc) {
  int code = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    code = static_cast<int>(args[0].value.intVal);
  }
  std::exit(code);
  return api->MakeVoid();  // unreachable
}

LangSlot SysVersion(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeString("v0.1");
}

LangSlot SysPlatform(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeString("linux");
}
