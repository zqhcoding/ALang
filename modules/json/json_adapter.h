#ifndef __JSON_ADAPTER_H__
#define __JSON_ADAPTER_H__

#include "lang_module.h"

LangSlot JsonParse(LangModuleApi *api, LangSlot *args, int argc);
LangSlot JsonStringify(LangModuleApi *api, LangSlot *args, int argc);
LangSlot JsonDumps(LangModuleApi *api, LangSlot *args, int argc);
LangSlot JsonLoads(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __JSON_ADAPTER_H__