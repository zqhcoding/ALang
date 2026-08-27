#include "debug_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "breakPoint", DebugBreakPoint, 2);
  api->RegisterFunction(api, "clearBreakPoint", DebugClearBreakPoint, 2);
  api->RegisterFunction(api, "clearAllBreakPoints", DebugClearAllBreakPoints, 0);
  api->RegisterFunction(api, "breakPoints", DebugBreakPoints, 0);
  api->RegisterFunction(api, "where", DebugWhere, 0);
  api->RegisterFunction(api, "step", DebugStep, 0);
  api->RegisterFunction(api, "next", DebugNext, 0);
  api->RegisterFunction(api, "continueExec", DebugContinueExec, 0);
  api->RegisterFunction(api, "printExpr", DebugPrintExpr, 1);
  api->RegisterFunction(api, "setHook", DebugSetHook, 1);
  api->RegisterFunction(api, "getHook", DebugGetHook, 0);
  api->RegisterFunction(api, "locals", DebugLocals, -1);
  api->RegisterFunction(api, "runUntilBreak", DebugRunUntilBreak, 0);

  return 0;
}
