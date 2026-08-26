#ifndef __PATH_ADAPTER_H__
#define __PATH_ADAPTER_H__

#include "lang_module.h"

LangSlot PathJoin(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathNormalize(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathResolve(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathRelative(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathDirName(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathBaseName(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathExtName(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathParse(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathFormat(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathIsAbsolute(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathToSlash(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathFromSlash(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathExpandUser(LangModuleApi *api, LangSlot *args, int argc);

LangSlot PathCommonPath(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathSameFile(LangModuleApi *api, LangSlot *args, int argc);
LangSlot PathIsLink(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __PATH_ADAPTER_H__
