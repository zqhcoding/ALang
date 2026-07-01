#ifndef __PTY_ADAPTER_H__
#define __PTY_ADAPTER_H__

#include "lang_module.h"

LangSlot PtyOpen(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PtyWrite(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PtyRead(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PtyPoll(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PtyPid(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PtyWait(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PtyClose(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PtySetSize(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PtyFd(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __PTY_ADAPTER_H__
