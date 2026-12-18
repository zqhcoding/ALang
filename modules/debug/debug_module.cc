#include "debug_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kDebugFunctions[] = {
  {"breakPoint", DebugBreakPoint, nullptr, 2, nullptr},
  {"clearBreakPoint", DebugClearBreakPoint, nullptr, 2, nullptr},
  {"clearAllBreakPoints", DebugClearAllBreakPoints, nullptr, 0, nullptr},
  {"breakPoints", DebugBreakPoints, nullptr, 0, nullptr},
  {"where", DebugWhere, nullptr, 0, nullptr},
  {"step", DebugStep, nullptr, 0, nullptr},
  {"next", DebugNext, nullptr, 0, nullptr},
  {"continueExec", DebugContinueExec, nullptr, 0, nullptr},
  {"printExpr", DebugPrintExpr, nullptr, 1, nullptr},
  {"setHook", DebugSetHook, nullptr, 1, nullptr},
  {"getHook", DebugGetHook, nullptr, 0, nullptr},
  {"clearHook", DebugClearHook, nullptr, 0, nullptr},
  {"locals", DebugLocals, nullptr, -1, nullptr},
  {"runUntilBreak", DebugRunUntilBreak, nullptr, 0, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kDebugFunctions);

  return 0;
}
