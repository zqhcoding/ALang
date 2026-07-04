#ifndef __SYS_ADAPTER_H__
#define __SYS_ADAPTER_H__

#include "lang_module.h"

LangSlot SysSetTrace(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysClearTrace(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysExit(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysVersion(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysPlatform(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __SYS_ADAPTER_H__
