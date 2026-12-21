#ifndef __TIME_ADAPTER_H__
#define __TIME_ADAPTER_H__

#include "lang_module.h"

LangSlot TimeTime(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeTimeMs(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeTimeNs(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeSleep(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeStrftime(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeLocaltime(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeGmtime(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeClock(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeMonotonic(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeMonotonicMs(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeMonotonicNs(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeNow(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeStrptime(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot TimeMkTime(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __TIME_ADAPTER_H__
