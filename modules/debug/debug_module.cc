#include "debug_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kDebugFunctions[] = {
  {"breakPoint", DebugBreakPoint, 2, nullptr},
  {"clearBreakPoint", DebugClearBreakPoint, 2, nullptr},
  {"clearAllBreakPoints", DebugClearAllBreakPoints, 0, nullptr},
  {"breakPoints", DebugBreakPoints, 0, nullptr},
  {"where", DebugWhere, 0, nullptr},
  {"step", DebugStep, 0, nullptr},
  {"next", DebugNext, 0, nullptr},
  {"continueExec", DebugContinueExec, 0, nullptr},
  {"printExpr", DebugPrintExpr, 1, nullptr},
  {"setHook", DebugSetHook, 1, nullptr},
  {"getHook", DebugGetHook, 0, nullptr},
  {"clearHook", DebugClearHook, 0, nullptr},
  {"locals", DebugLocals, -1, nullptr},
  {"runUntilBreak", DebugRunUntilBreak, 0, nullptr},
  {nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kDebugFunctions);

  return 0;
}
