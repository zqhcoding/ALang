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

  api->RegisterFunction(api, "sqrt", MathSqrt, 1, nullptr);
  api->RegisterFunction(api, "pow", MathPow, 2, nullptr);
  api->RegisterFunction(api, "sin", MathSin, 1, nullptr);
  api->RegisterFunction(api, "cos", MathCos, 1, nullptr);
  api->RegisterFunction(api, "tan", MathTan, 1, nullptr);
  api->RegisterFunction(api, "asin", MathAsin, 1, nullptr);
  api->RegisterFunction(api, "acos", MathAcos, 1, nullptr);
  api->RegisterFunction(api, "atan", MathAtan, 1, nullptr);
  api->RegisterFunction(api, "atan2", MathAtan2, 2, nullptr);
  api->RegisterFunction(api, "exp", MathExp, 1, nullptr);
  api->RegisterFunction(api, "log", MathLog, 1, nullptr);
  api->RegisterFunction(api, "log2", MathLog2, 1, nullptr);
  api->RegisterFunction(api, "log10", MathLog10, 1, nullptr);
  api->RegisterFunction(api, "ceil", MathCeil, 1, nullptr);
  api->RegisterFunction(api, "floor", MathFloor, 1, nullptr);
  api->RegisterFunction(api, "round", MathRound, 1, nullptr);
  api->RegisterFunction(api, "trunc", MathTrunc, 1, nullptr);
  api->RegisterFunction(api, "fabs", MathFabs, 1, nullptr);
  api->RegisterFunction(api, "div", MathDiv, 2, nullptr);
  api->RegisterFunction(api, "random", MathRandom, 0, nullptr);
  api->RegisterFunction(api, "seed", MathSeed, 1, nullptr);
  api->RegisterFunction(api, "min", MathMin, 2, nullptr);
  api->RegisterFunction(api, "max", MathMax, 2, nullptr);

  // Classification
  api->RegisterFunction(api, "isinf", MathIsinf, 1, nullptr);
  api->RegisterFunction(api, "isnan", MathIsnan, 1, nullptr);
  api->RegisterFunction(api, "isfinite", MathIsfinite, 1, nullptr);
  // camelCase spellings of the classification names (the naming rule for
  // module functions): the snake_case originals predate the rule and stay as
  // aliases.
  api->RegisterFunction(api, "isInf", MathIsinf, 1, nullptr);
  api->RegisterFunction(api, "isNaN", MathIsnan, 1, nullptr);
  api->RegisterFunction(api, "isFinite", MathIsfinite, 1, nullptr);

  // Hyperbolic
  api->RegisterFunction(api, "sinh", MathSinh, 1, nullptr);
  api->RegisterFunction(api, "cosh", MathCosh, 1, nullptr);
  api->RegisterFunction(api, "tanh", MathTanh, 1, nullptr);
  api->RegisterFunction(api, "asinh", MathAsinh, 1, nullptr);
  api->RegisterFunction(api, "acosh", MathAcosh, 1, nullptr);
  api->RegisterFunction(api, "atanh", MathAtanh, 1, nullptr);

  // Utility (hypot/gcd/lcm are variadic)
  api->RegisterFunction(api, "hypot", MathHypot, -1, nullptr);
  api->RegisterFunction(api, "copysign", MathCopysign, 2, nullptr);
  api->RegisterFunction(api, "fmod", MathFmod, 2, nullptr);
  api->RegisterFunction(api, "gcd", MathGcd, -1, nullptr);
  api->RegisterFunction(api, "lcm", MathLcm, -1, nullptr);
  api->RegisterFunction(api, "degrees", MathDegrees, 1, nullptr);
  api->RegisterFunction(api, "radians", MathRadians, 1, nullptr);
  api->RegisterFunction(api, "cbrt", MathCbrt, 1, nullptr);
  api->RegisterFunction(api, "sign", MathSign, 1, nullptr);
  api->RegisterFunction(api, "clamp", MathClamp, 3, nullptr);

  // Statistics
  api->RegisterFunction(api, "sum", MathSum, 1, nullptr);
  api->RegisterFunction(api, "prod", MathProd, 1, nullptr);
  api->RegisterFunction(api, "mean", MathMean, 1, nullptr);
  api->RegisterFunction(api, "variance", MathVariance, 1, nullptr);
  api->RegisterFunction(api, "stddev", MathStddev, 1, nullptr);
  api->RegisterFunction(api, "median", MathMedian, 1, nullptr);

  // Special
  api->RegisterFunction(api, "ldexp", MathLdexp, 2, nullptr);
  api->RegisterFunction(api, "frexp", MathFrexp, 1, nullptr);
  api->RegisterFunction(api, "modf", MathModf, 1, nullptr);
  api->RegisterFunction(api, "erf", MathErf, 1, nullptr);
  api->RegisterFunction(api, "erfc", MathErfc, 1, nullptr);
  api->RegisterFunction(api, "tgamma", MathTgamma, 1, nullptr);
  api->RegisterFunction(api, "lgamma", MathLgamma, 1, nullptr);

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