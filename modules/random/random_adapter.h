// random module: a per-thread pseudorandom sequence for general use.
#pragma once

#include "lang_module.h"

LangSlot RandomSeed(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot RandomInt(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot RandomFloat(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot RandomBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot RandomChoice(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot RandomShuffle(LangModuleApi *api, void *data, const LangSlot *args, int argc);
