#ifndef __TIME_ADAPTER_H__
#define __TIME_ADAPTER_H__

#include "lang_module.h"

LangSlot TimeTime(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeTimeMs(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeTimeNs(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeSleep(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeStrftime(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeLocaltime(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeGmtime(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeClock(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeMonotonic(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeMonotonicMs(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeMonotonicNs(LangModuleApi *api, LangSlot *args, int argc);
LangSlot TimeNow(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __TIME_ADAPTER_H__
