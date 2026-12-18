#ifndef __PTY_ADAPTER_H__
#define __PTY_ADAPTER_H__

#include "lang_module.h"

LangSlot PtySpawn(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtyWrite(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtyRead(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtyPoll(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtyPid(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtyWait(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtyKill(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtyClose(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtySetSize(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtyGetSize(LangModuleApi *api, void *data, const LangSlot *args, int argc);

LangSlot PtyReadBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PtyFileno(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __PTY_ADAPTER_H__
