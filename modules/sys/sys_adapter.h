#ifndef __SYS_ADAPTER_H__
#define __SYS_ADAPTER_H__

#include "lang_module.h"

LangSlot SysSetTrace(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysClearTrace(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysExit(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysCoroId(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysTid(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysFrame(LangModuleApi *api, LangSlot *args, int argc);

LangSlot SysModules(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysExecutable(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysIsPacked(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysPath(LangModuleApi *api, LangSlot *args, int argc);
LangSlot SysProcessMemory(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __SYS_ADAPTER_H__
