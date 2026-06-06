#ifndef __MATH_ADAPTER_H__
#define __MATH_ADAPTER_H__

#include "lang_module.h"

LangSlot MathSqrt(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathPow(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathSin(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathCos(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathTan(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathAsin(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathAcos(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathAtan(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathAtan2(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathExp(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathLog(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathLog2(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathLog10(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathCeil(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathFloor(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathRound(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathTrunc(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathFabs(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathRandom(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathMin(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathMax(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __MATH_ADAPTER_H__