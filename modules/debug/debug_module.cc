#include "debug_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kDebugFunctions[] = {
  LANG_FUNC("breakPoint", DebugBreakPoint, nullptr, 2, nullptr),
  LANG_FUNC("clearBreakPoint", DebugClearBreakPoint, nullptr, 2, nullptr),
  LANG_FUNC("clearAllBreakPoints", DebugClearAllBreakPoints, nullptr, 0, nullptr),
  LANG_FUNC("breakPoints", DebugBreakPoints, nullptr, 0, nullptr),
  LANG_FUNC("where", DebugWhere, nullptr, 0, nullptr),
  LANG_FUNC("step", DebugStep, nullptr, 0, nullptr),
  LANG_FUNC("next", DebugNext, nullptr, 0, nullptr),
  LANG_FUNC("continueExec", DebugContinueExec, nullptr, 0, nullptr),
  LANG_FUNC("printExpr", DebugPrintExpr, nullptr, 1, nullptr),
  LANG_FUNC("setHook", DebugSetHook, nullptr, 1, nullptr),
  LANG_FUNC("getHook", DebugGetHook, nullptr, 0, nullptr),
  LANG_FUNC("clearHook", DebugClearHook, nullptr, 0, nullptr),
  LANG_FUNC("locals", DebugLocals, nullptr, -1, nullptr),
  LANG_FUNC("runUntilBreak", DebugRunUntilBreak, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kDebugFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
