#ifndef __DEBUG_ADAPTER_H__
#define __DEBUG_ADAPTER_H__

#include "lang_module.h"

LangSlot DebugBreakPoint(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugClearBreakPoint(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugClearAllBreakPoints(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugBreakPoints(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugWhere(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugStep(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugNext(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugContinueExec(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugPrintExpr(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugSetHook(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugGetHook(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugClearHook(LangModuleApi *api, LangSlot *args, int argc);

LangSlot DebugLocals(LangModuleApi *api, LangSlot *args, int argc);
LangSlot DebugRunUntilBreak(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __DEBUG_ADAPTER_H__
