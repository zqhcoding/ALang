#include "math_adapter.h"
#include "lang_module.h"
#include <cmath>
#include <limits>

static void RegisterConst(LangModuleApi *api, const char *name, double value) {
  LangSlot slot;
  slot.type = LANG_SLOT_FLOAT;
  slot.value.floatVal = value;
  api->SetAttr(api, api->namespaceObj, name, slot);
}

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctionN(api, "sqrt", MathSqrt, 1, nullptr);
  api->RegisterFunctionN(api, "pow", MathPow, 2, nullptr);
  api->RegisterFunctionN(api, "sin", MathSin, 1, nullptr);
  api->RegisterFunctionN(api, "cos", MathCos, 1, nullptr);
  api->RegisterFunctionN(api, "tan", MathTan, 1, nullptr);
  api->RegisterFunctionN(api, "asin", MathAsin, 1, nullptr);
  api->RegisterFunctionN(api, "acos", MathAcos, 1, nullptr);
  api->RegisterFunctionN(api, "atan", MathAtan, 1, nullptr);
  api->RegisterFunctionN(api, "atan2", MathAtan2, 2, nullptr);
  api->RegisterFunctionN(api, "exp", MathExp, 1, nullptr);
  api->RegisterFunctionN(api, "log", MathLog, 1, nullptr);
  api->RegisterFunctionN(api, "log2", MathLog2, 1, nullptr);
  api->RegisterFunctionN(api, "log10", MathLog10, 1, nullptr);
  api->RegisterFunctionN(api, "ceil", MathCeil, 1, nullptr);
  api->RegisterFunctionN(api, "floor", MathFloor, 1, nullptr);
  api->RegisterFunctionN(api, "round", MathRound, 1, nullptr);
  api->RegisterFunctionN(api, "trunc", MathTrunc, 1, nullptr);
  api->RegisterFunctionN(api, "fabs", MathFabs, 1, nullptr);
  api->RegisterFunctionN(api, "random", MathRandom, 0, nullptr);
  api->RegisterFunctionN(api, "seed", MathSeed, 1, nullptr);
  api->RegisterFunctionN(api, "min", MathMin, 2, nullptr);
  api->RegisterFunctionN(api, "max", MathMax, 2, nullptr);

  // Classification
  api->RegisterFunctionN(api, "isinf", MathIsinf, 1, nullptr);
  api->RegisterFunctionN(api, "isnan", MathIsnan, 1, nullptr);
  api->RegisterFunctionN(api, "isfinite", MathIsfinite, 1, nullptr);

  // Hyperbolic
  api->RegisterFunctionN(api, "sinh", MathSinh, 1, nullptr);
  api->RegisterFunctionN(api, "cosh", MathCosh, 1, nullptr);
  api->RegisterFunctionN(api, "tanh", MathTanh, 1, nullptr);
  api->RegisterFunctionN(api, "asinh", MathAsinh, 1, nullptr);
  api->RegisterFunctionN(api, "acosh", MathAcosh, 1, nullptr);
  api->RegisterFunctionN(api, "atanh", MathAtanh, 1, nullptr);

  // Utility (hypot/gcd/lcm are variadic)
  api->RegisterFunctionN(api, "hypot", MathHypot, -1, nullptr);
  api->RegisterFunctionN(api, "copysign", MathCopysign, 2, nullptr);
  api->RegisterFunctionN(api, "fmod", MathFmod, 2, nullptr);
  api->RegisterFunctionN(api, "gcd", MathGcd, -1, nullptr);
  api->RegisterFunctionN(api, "lcm", MathLcm, -1, nullptr);
  api->RegisterFunctionN(api, "degrees", MathDegrees, 1, nullptr);
  api->RegisterFunctionN(api, "radians", MathRadians, 1, nullptr);
  api->RegisterFunctionN(api, "cbrt", MathCbrt, 1, nullptr);
  api->RegisterFunctionN(api, "sign", MathSign, 1, nullptr);
  api->RegisterFunctionN(api, "clamp", MathClamp, 3, nullptr);

  // Statistics
  api->RegisterFunctionN(api, "sum", MathSum, 1, nullptr);
  api->RegisterFunctionN(api, "prod", MathProd, 1, nullptr);
  api->RegisterFunctionN(api, "mean", MathMean, 1, nullptr);
  api->RegisterFunctionN(api, "variance", MathVariance, 1, nullptr);
  api->RegisterFunctionN(api, "stddev", MathStddev, 1, nullptr);
  api->RegisterFunctionN(api, "median", MathMedian, 1, nullptr);

  // Special
  api->RegisterFunctionN(api, "ldexp", MathLdexp, 2, nullptr);
  api->RegisterFunctionN(api, "frexp", MathFrexp, 1, nullptr);
  api->RegisterFunctionN(api, "modf", MathModf, 1, nullptr);
  api->RegisterFunctionN(api, "erf", MathErf, 1, nullptr);
  api->RegisterFunctionN(api, "erfc", MathErfc, 1, nullptr);
  api->RegisterFunctionN(api, "tgamma", MathTgamma, 1, nullptr);
  api->RegisterFunctionN(api, "lgamma", MathLgamma, 1, nullptr);

  RegisterConst(api, "pi", M_PI);
  RegisterConst(api, "e", M_E);
  RegisterConst(api, "inf", std::numeric_limits<double>::infinity());
  {
    LangSlot nanSlot;
    nanSlot.type = LANG_SLOT_FLOAT;
    nanSlot.value.floatVal = std::numeric_limits<double>::quiet_NaN();
    api->SetAttr(api, api->namespaceObj, "nan", nanSlot);
  }

  return 0;
}