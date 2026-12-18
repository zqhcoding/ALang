#ifndef __SYS_ADAPTER_H__
#define __SYS_ADAPTER_H__

#include "lang_module.h"

LangSlot SysSetTrace(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SysClearTrace(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SysExit(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SysCoroId(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SysTid(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SysFrame(LangModuleApi *api, void *data, const LangSlot *args, int argc);

LangSlot SysModules(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SysExecutable(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SysPath(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot SysProcessMemory(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __SYS_ADAPTER_H__
