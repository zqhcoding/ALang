#ifndef RE_ADAPTER_H
#define RE_ADAPTER_H

#include "lang_module.h"

// Module-level functions
LangSlot ReMatch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReFullMatch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReSearch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReFindAll(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReFindIter(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReSub(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReSubN(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReSplit(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReCompile(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReEscape(LangModuleApi *api, LangSlot *args, int argc);
LangSlot RePurge(LangModuleApi *api, LangSlot *args, int argc);

// Match object methods
LangSlot ReMatchGroup(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReMatchGroups(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReMatchStart(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReMatchEnd(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReMatchSpan(LangModuleApi *api, LangSlot *args, int argc);

// Compiled regex object methods
LangSlot ReRegexSearch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReRegexMatch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReRegexFullMatch(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReRegexFindAll(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReRegexFindIter(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReRegexSub(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReRegexSubN(LangModuleApi *api, LangSlot *args, int argc);
LangSlot ReRegexSplit(LangModuleApi *api, LangSlot *args, int argc);

#endif  // RE_ADAPTER_H
