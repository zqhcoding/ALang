#include "math_adapter.h"
#include "lang_module.h"
#include <cmath>
#include <limits>

static void RegisterConst(LangModuleApi *api, const char *name, double value) {
  LangSlot slot;
  slot.type = LANG_SLOT_FLOAT;
  slot.value.floatVal = value;
  api->Set(api, api->Module(api), api->MakeString(api, name, strlen(name)), slot, LANG_SET_PUT);
}

static const LangFunctionReg kMathFunctions[] = {
  LANG_FUNC("sqrt", MathSqrt, nullptr, 1, nullptr),
  LANG_FUNC("pow", MathPow, nullptr, 2, nullptr),
  LANG_FUNC("sin", MathSin, nullptr, 1, nullptr),
  LANG_FUNC("cos", MathCos, nullptr, 1, nullptr),
  LANG_FUNC("tan", MathTan, nullptr, 1, nullptr),
  LANG_FUNC("asin", MathAsin, nullptr, 1, nullptr),
  LANG_FUNC("acos", MathAcos, nullptr, 1, nullptr),
  LANG_FUNC("atan", MathAtan, nullptr, 1, nullptr),
  LANG_FUNC("atan2", MathAtan2, nullptr, 2, nullptr),
  LANG_FUNC("exp", MathExp, nullptr, 1, nullptr),
  LANG_FUNC("log", MathLog, nullptr, 1, nullptr),
  LANG_FUNC("log2", MathLog2, nullptr, 1, nullptr),
  LANG_FUNC("log10", MathLog10, nullptr, 1, nullptr),
  LANG_FUNC("ceil", MathCeil, nullptr, 1, nullptr),
  LANG_FUNC("floor", MathFloor, nullptr, 1, nullptr),
  LANG_FUNC("round", MathRound, nullptr, 1, nullptr),
  LANG_FUNC("trunc", MathTrunc, nullptr, 1, nullptr),
  LANG_FUNC("fabs", MathFabs, nullptr, 1, nullptr),
  // Exact integer quotient (rounds toward negative infinity).
  LANG_FUNC("div", MathDiv, nullptr, 2, nullptr),
  LANG_FUNC("random", MathRandom, nullptr, 0, nullptr),
  LANG_FUNC("seed", MathSeed, nullptr, 1, nullptr),
  LANG_FUNC("min", MathMin, nullptr, 2, nullptr),
  LANG_FUNC("max", MathMax, nullptr, 2, nullptr),
  // Classification
  LANG_FUNC("isinf", MathIsinf, nullptr, 1, nullptr),
  LANG_FUNC("isnan", MathIsnan, nullptr, 1, nullptr),
  LANG_FUNC("isfinite", MathIsfinite, nullptr, 1, nullptr),
  // camelCase aliases of the classification names: the snake_case originals
  // predate the module-function naming rule and stay as aliases.
  LANG_FUNC("isInf", MathIsinf, nullptr, 1, nullptr),
  LANG_FUNC("isNaN", MathIsnan, nullptr, 1, nullptr),
  LANG_FUNC("isFinite", MathIsfinite, nullptr, 1, nullptr),
  // Hyperbolic
  LANG_FUNC("sinh", MathSinh, nullptr, 1, nullptr),
  LANG_FUNC("cosh", MathCosh, nullptr, 1, nullptr),
  LANG_FUNC("tanh", MathTanh, nullptr, 1, nullptr),
  LANG_FUNC("asinh", MathAsinh, nullptr, 1, nullptr),
  LANG_FUNC("acosh", MathAcosh, nullptr, 1, nullptr),
  LANG_FUNC("atanh", MathAtanh, nullptr, 1, nullptr),
  // Utility (hypot/gcd/lcm are variadic)
  LANG_FUNC("hypot", MathHypot, nullptr, -1, nullptr),
  LANG_FUNC("copysign", MathCopysign, nullptr, 2, nullptr),
  LANG_FUNC("fmod", MathFmod, nullptr, 2, nullptr),
  LANG_FUNC("gcd", MathGcd, nullptr, -1, nullptr),
  LANG_FUNC("lcm", MathLcm, nullptr, -1, nullptr),
  LANG_FUNC("degrees", MathDegrees, nullptr, 1, nullptr),
  LANG_FUNC("radians", MathRadians, nullptr, 1, nullptr),
  LANG_FUNC("cbrt", MathCbrt, nullptr, 1, nullptr),
  LANG_FUNC("sign", MathSign, nullptr, 1, nullptr),
  LANG_FUNC("clamp", MathClamp, nullptr, 3, nullptr),
  // Statistics
  LANG_FUNC("sum", MathSum, nullptr, 1, nullptr),
  LANG_FUNC("prod", MathProd, nullptr, 1, nullptr),
  LANG_FUNC("mean", MathMean, nullptr, 1, nullptr),
  LANG_FUNC("variance", MathVariance, nullptr, 1, nullptr),
  LANG_FUNC("stddev", MathStddev, nullptr, 1, nullptr),
  LANG_FUNC("median", MathMedian, nullptr, 1, nullptr),
  // Special
  LANG_FUNC("ldexp", MathLdexp, nullptr, 2, nullptr),
  LANG_FUNC("frexp", MathFrexp, nullptr, 1, nullptr),
  LANG_FUNC("modf", MathModf, nullptr, 1, nullptr),
  LANG_FUNC("erf", MathErf, nullptr, 1, nullptr),
  LANG_FUNC("erfc", MathErfc, nullptr, 1, nullptr),
  LANG_FUNC("tgamma", MathTgamma, nullptr, 1, nullptr),
  LANG_FUNC("lgamma", MathLgamma, nullptr, 1, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kMathFunctions)) {
    return 1;
  }

  RegisterConst(api, "pi", M_PI);
  RegisterConst(api, "e", M_E);
  RegisterConst(api, "inf", std::numeric_limits<double>::infinity());
  {
    LangSlot nanSlot;
    nanSlot.type = LANG_SLOT_FLOAT;
    nanSlot.value.floatVal = std::numeric_limits<double>::quiet_NaN();
    api->Set(api, api->Module(api), api->MakeString(api, "nan", strlen("nan")), nanSlot, LANG_SET_PUT);
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
