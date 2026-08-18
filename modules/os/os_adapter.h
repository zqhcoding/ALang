#ifndef __OS_ADAPTER_H__
#define __OS_ADAPTER_H__

#include "lang_module.h"

LangSlot OsGetenv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsSetenv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsUnsetenv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsSystem(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsPopen(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsPopenBytes(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsGetcwd(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsChdir(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsUname(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsPid(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsPpid(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsGetTermSize(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __OS_ADAPTER_H__