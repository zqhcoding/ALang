#ifndef __PATH_ADAPTER_H__
#define __PATH_ADAPTER_H__

#include "lang_module.h"

LangSlot PathJoin(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathNormalize(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathResolve(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathRelative(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathDirName(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathBaseName(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathExtName(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathParse(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathFormat(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathIsAbsolute(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathToSlash(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathFromSlash(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathExpandUser(LangModuleApi *api, void *data, const LangSlot *args, int argc);

LangSlot PathCommonPath(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathSameFile(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot PathIsLink(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __PATH_ADAPTER_H__
