#ifndef RE_ADAPTER_H
#define RE_ADAPTER_H

#include "lang_module.h"

// Module-level functions
LangSlot ReMatch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReFullMatch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReSearch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReFindAll(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReFindIter(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReSub(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReSubN(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReSplit(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReCompile(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReEscape(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot RePurge(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Match object methods
LangSlot ReMatchGroup(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReMatchGroups(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReMatchStart(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReMatchEnd(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReMatchSpan(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Compiled regex object methods
LangSlot ReRegexSearch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReRegexMatch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReRegexFullMatch(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReRegexFindAll(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReRegexFindIter(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReRegexSub(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReRegexSubN(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot ReRegexSplit(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // RE_ADAPTER_H
