#include "debug_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "breakPoint", DebugBreakPoint, 2, nullptr);
  api->RegisterFunction(api, "clearBreakPoint", DebugClearBreakPoint, 2, nullptr);
  api->RegisterFunction(api, "clearAllBreakPoints", DebugClearAllBreakPoints, 0, nullptr);
  api->RegisterFunction(api, "breakPoints", DebugBreakPoints, 0, nullptr);
  api->RegisterFunction(api, "where", DebugWhere, 0, nullptr);
  api->RegisterFunction(api, "step", DebugStep, 0, nullptr);
  api->RegisterFunction(api, "next", DebugNext, 0, nullptr);
  api->RegisterFunction(api, "continueExec", DebugContinueExec, 0, nullptr);
  api->RegisterFunction(api, "printExpr", DebugPrintExpr, 1, nullptr);
  api->RegisterFunction(api, "setHook", DebugSetHook, 1, nullptr);
  api->RegisterFunction(api, "getHook", DebugGetHook, 0, nullptr);
  api->RegisterFunction(api, "clearHook", DebugClearHook, 0, nullptr);
  api->RegisterFunction(api, "locals", DebugLocals, -1, nullptr);
  api->RegisterFunction(api, "runUntilBreak", DebugRunUntilBreak, 0, nullptr);

  return 0;
}
