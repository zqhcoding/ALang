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

LangSlot SysFrame(LangModuleApi *api, LangSlot *args, int argc) {
  int skip = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    skip = static_cast<int>(args[0].value.intVal);
  }
  int totalDepth = api->GetFrameDepth(api);
  if (totalDepth <= 0) {
    return api->MakeVoid();
  }
  int frameIndex = totalDepth - 1 - skip;
  if (frameIndex < 0) {
    frameIndex = 0;
  }
  return api->GetFrameInfo(api, frameIndex);
}

LangSlot SysExit(LangModuleApi *api, LangSlot *args, int argc) {
  int code = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    code = static_cast<int>(args[0].value.intVal);
  }
  std::exit(code);
  return api->MakeVoid();
}
