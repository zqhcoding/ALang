#include "debug_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctionN(api, "breakPoint", DebugBreakPoint, 2, nullptr);
  api->RegisterFunctionN(api, "clearBreakPoint", DebugClearBreakPoint, 2, nullptr);
  api->RegisterFunctionN(api, "clearAllBreakPoints", DebugClearAllBreakPoints, 0, nullptr);
  api->RegisterFunctionN(api, "breakPoints", DebugBreakPoints, 0, nullptr);
  api->RegisterFunctionN(api, "where", DebugWhere, 0, nullptr);
  api->RegisterFunctionN(api, "step", DebugStep, 0, nullptr);
  api->RegisterFunctionN(api, "next", DebugNext, 0, nullptr);
  api->RegisterFunctionN(api, "continueExec", DebugContinueExec, 0, nullptr);
  api->RegisterFunctionN(api, "printExpr", DebugPrintExpr, 1, nullptr);
  api->RegisterFunctionN(api, "setHook", DebugSetHook, 1, nullptr);
  api->RegisterFunctionN(api, "getHook", DebugGetHook, 0, nullptr);
  api->RegisterFunctionN(api, "locals", DebugLocals, -1, nullptr);
  api->RegisterFunctionN(api, "runUntilBreak", DebugRunUntilBreak, 0, nullptr);

  return 0;
}
