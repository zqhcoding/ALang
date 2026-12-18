#ifndef __DEBUG_ADAPTER_H__
#define __DEBUG_ADAPTER_H__

#include "lang_module.h"

LangSlot DebugBreakPoint(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugClearBreakPoint(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugClearAllBreakPoints(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugBreakPoints(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugWhere(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugStep(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugNext(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugContinueExec(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugPrintExpr(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugSetHook(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugGetHook(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugClearHook(LangModuleApi *api, void *data, const LangSlot *args, int argc);

LangSlot DebugLocals(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot DebugRunUntilBreak(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __DEBUG_ADAPTER_H__
