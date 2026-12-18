#ifndef __MATH_ADAPTER_H__
#define __MATH_ADAPTER_H__

#include "lang_module.h"

LangSlot MathSqrt(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathPow(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathSin(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathCos(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathTan(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathAsin(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathAcos(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathAtan(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathAtan2(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathExp(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathLog(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathLog2(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathLog10(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathCeil(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathFloor(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathRound(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathTrunc(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathFabs(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathDiv(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathRandom(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathSeed(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathMin(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathMax(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Classification
LangSlot MathIsinf(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathIsnan(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathIsfinite(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Hyperbolic
LangSlot MathSinh(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathCosh(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathTanh(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathAsinh(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathAcosh(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathAtanh(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Utility
LangSlot MathHypot(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathCopysign(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathFmod(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathGcd(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathLcm(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathDegrees(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathRadians(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathCbrt(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathSign(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathClamp(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Statistics
LangSlot MathSum(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathProd(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathMean(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathVariance(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathStddev(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathMedian(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Special
LangSlot MathLdexp(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathFrexp(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathModf(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathErf(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathErfc(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathTgamma(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot MathLgamma(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#endif  // __MATH_ADAPTER_H__