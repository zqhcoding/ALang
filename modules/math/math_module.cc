#include "math_adapter.h"
#include "lang_module.h"
#include <cmath>
#include <limits>

// Borrows a raw Object pointer as a container slot for the Get/Set protocol
// entries. The container argument is never consumed, so no pin is taken.
static LangSlot ObjSlot(void *obj) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  s.value.objVal = obj;
  return s;
}

static void RegisterConst(LangModuleApi *api, const char *name, double value) {
  LangSlot slot;
  slot.type = LANG_SLOT_FLOAT;
  slot.value.floatVal = value;
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, name, strlen(name)), slot, LANG_SET_PUT);
}

static const LangFunctionReg kMathFunctions[] = {
  {"sqrt", MathSqrt, nullptr, 1, nullptr},
  {"pow", MathPow, nullptr, 2, nullptr},
  {"sin", MathSin, nullptr, 1, nullptr},
  {"cos", MathCos, nullptr, 1, nullptr},
  {"tan", MathTan, nullptr, 1, nullptr},
  {"asin", MathAsin, nullptr, 1, nullptr},
  {"acos", MathAcos, nullptr, 1, nullptr},
  {"atan", MathAtan, nullptr, 1, nullptr},
  {"atan2", MathAtan2, nullptr, 2, nullptr},
  {"exp", MathExp, nullptr, 1, nullptr},
  {"log", MathLog, nullptr, 1, nullptr},
  {"log2", MathLog2, nullptr, 1, nullptr},
  {"log10", MathLog10, nullptr, 1, nullptr},
  {"ceil", MathCeil, nullptr, 1, nullptr},
  {"floor", MathFloor, nullptr, 1, nullptr},
  {"round", MathRound, nullptr, 1, nullptr},
  {"trunc", MathTrunc, nullptr, 1, nullptr},
  {"fabs", MathFabs, nullptr, 1, nullptr},
  // Exact integer quotient (rounds toward negative infinity).
  {"div", MathDiv, nullptr, 2, nullptr},
  {"random", MathRandom, nullptr, 0, nullptr},
  {"seed", MathSeed, nullptr, 1, nullptr},
  {"min", MathMin, nullptr, 2, nullptr},
  {"max", MathMax, nullptr, 2, nullptr},
  // Classification
  {"isinf", MathIsinf, nullptr, 1, nullptr},
  {"isnan", MathIsnan, nullptr, 1, nullptr},
  {"isfinite", MathIsfinite, nullptr, 1, nullptr},
  // camelCase aliases of the classification names: the snake_case originals
  // predate the module-function naming rule and stay as aliases.
  {"isInf", MathIsinf, nullptr, 1, nullptr},
  {"isNaN", MathIsnan, nullptr, 1, nullptr},
  {"isFinite", MathIsfinite, nullptr, 1, nullptr},
  // Hyperbolic
  {"sinh", MathSinh, nullptr, 1, nullptr},
  {"cosh", MathCosh, nullptr, 1, nullptr},
  {"tanh", MathTanh, nullptr, 1, nullptr},
  {"asinh", MathAsinh, nullptr, 1, nullptr},
  {"acosh", MathAcosh, nullptr, 1, nullptr},
  {"atanh", MathAtanh, nullptr, 1, nullptr},
  // Utility (hypot/gcd/lcm are variadic)
  {"hypot", MathHypot, nullptr, -1, nullptr},
  {"copysign", MathCopysign, nullptr, 2, nullptr},
  {"fmod", MathFmod, nullptr, 2, nullptr},
  {"gcd", MathGcd, nullptr, -1, nullptr},
  {"lcm", MathLcm, nullptr, -1, nullptr},
  {"degrees", MathDegrees, nullptr, 1, nullptr},
  {"radians", MathRadians, nullptr, 1, nullptr},
  {"cbrt", MathCbrt, nullptr, 1, nullptr},
  {"sign", MathSign, nullptr, 1, nullptr},
  {"clamp", MathClamp, nullptr, 3, nullptr},
  // Statistics
  {"sum", MathSum, nullptr, 1, nullptr},
  {"prod", MathProd, nullptr, 1, nullptr},
  {"mean", MathMean, nullptr, 1, nullptr},
  {"variance", MathVariance, nullptr, 1, nullptr},
  {"stddev", MathStddev, nullptr, 1, nullptr},
  {"median", MathMedian, nullptr, 1, nullptr},
  // Special
  {"ldexp", MathLdexp, nullptr, 2, nullptr},
  {"frexp", MathFrexp, nullptr, 1, nullptr},
  {"modf", MathModf, nullptr, 1, nullptr},
  {"erf", MathErf, nullptr, 1, nullptr},
  {"erfc", MathErfc, nullptr, 1, nullptr},
  {"tgamma", MathTgamma, nullptr, 1, nullptr},
  {"lgamma", MathLgamma, nullptr, 1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kMathFunctions);

  RegisterConst(api, "pi", M_PI);
  RegisterConst(api, "e", M_E);
  RegisterConst(api, "inf", std::numeric_limits<double>::infinity());
  {
    LangSlot nanSlot;
    nanSlot.type = LANG_SLOT_FLOAT;
    nanSlot.value.floatVal = std::numeric_limits<double>::quiet_NaN();
    api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "nan", strlen("nan")), nanSlot, LANG_SET_PUT);
  }

  return 0;
}