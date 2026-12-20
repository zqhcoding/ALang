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
LangSlot MathDiv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathRandom(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathSeed(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathMin(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathMax(LangModuleApi *api, LangSlot *args, int argc);

// Classification
LangSlot MathIsinf(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathIsnan(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathIsfinite(LangModuleApi *api, LangSlot *args, int argc);

// Hyperbolic
LangSlot MathSinh(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathCosh(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathTanh(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathAsinh(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathAcosh(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathAtanh(LangModuleApi *api, LangSlot *args, int argc);

// Utility
LangSlot MathHypot(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathCopysign(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathFmod(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathGcd(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathLcm(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathDegrees(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathRadians(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathCbrt(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathSign(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathClamp(LangModuleApi *api, LangSlot *args, int argc);

// Statistics
LangSlot MathSum(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathProd(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathMean(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathVariance(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathStddev(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathMedian(LangModuleApi *api, LangSlot *args, int argc);

// Special
LangSlot MathLdexp(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathFrexp(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathModf(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathErf(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathErfc(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathTgamma(LangModuleApi *api, LangSlot *args, int argc);
LangSlot MathLgamma(LangModuleApi *api, LangSlot *args, int argc);

#endif  // __MATH_ADAPTER_H__