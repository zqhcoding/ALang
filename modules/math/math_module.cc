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
  {"sqrt", MathSqrt, 1, nullptr},
  {"pow", MathPow, 2, nullptr},
  {"sin", MathSin, 1, nullptr},
  {"cos", MathCos, 1, nullptr},
  {"tan", MathTan, 1, nullptr},
  {"asin", MathAsin, 1, nullptr},
  {"acos", MathAcos, 1, nullptr},
  {"atan", MathAtan, 1, nullptr},
  {"atan2", MathAtan2, 2, nullptr},
  {"exp", MathExp, 1, nullptr},
  {"log", MathLog, 1, nullptr},
  {"log2", MathLog2, 1, nullptr},
  {"log10", MathLog10, 1, nullptr},
  {"ceil", MathCeil, 1, nullptr},
  {"floor", MathFloor, 1, nullptr},
  {"round", MathRound, 1, nullptr},
  {"trunc", MathTrunc, 1, nullptr},
  {"fabs", MathFabs, 1, nullptr},
  // Exact integer quotient (rounds toward negative infinity).
  {"div", MathDiv, 2, nullptr},
  {"random", MathRandom, 0, nullptr},
  {"seed", MathSeed, 1, nullptr},
  {"min", MathMin, 2, nullptr},
  {"max", MathMax, 2, nullptr},
  // Classification
  {"isinf", MathIsinf, 1, nullptr},
  {"isnan", MathIsnan, 1, nullptr},
  {"isfinite", MathIsfinite, 1, nullptr},
  // camelCase aliases of the classification names: the snake_case originals
  // predate the module-function naming rule and stay as aliases.
  {"isInf", MathIsinf, 1, nullptr},
  {"isNaN", MathIsnan, 1, nullptr},
  {"isFinite", MathIsfinite, 1, nullptr},
  // Hyperbolic
  {"sinh", MathSinh, 1, nullptr},
  {"cosh", MathCosh, 1, nullptr},
  {"tanh", MathTanh, 1, nullptr},
  {"asinh", MathAsinh, 1, nullptr},
  {"acosh", MathAcosh, 1, nullptr},
  {"atanh", MathAtanh, 1, nullptr},
  // Utility (hypot/gcd/lcm are variadic)
  {"hypot", MathHypot, -1, nullptr},
  {"copysign", MathCopysign, 2, nullptr},
  {"fmod", MathFmod, 2, nullptr},
  {"gcd", MathGcd, -1, nullptr},
  {"lcm", MathLcm, -1, nullptr},
  {"degrees", MathDegrees, 1, nullptr},
  {"radians", MathRadians, 1, nullptr},
  {"cbrt", MathCbrt, 1, nullptr},
  {"sign", MathSign, 1, nullptr},
  {"clamp", MathClamp, 3, nullptr},
  // Statistics
  {"sum", MathSum, 1, nullptr},
  {"prod", MathProd, 1, nullptr},
  {"mean", MathMean, 1, nullptr},
  {"variance", MathVariance, 1, nullptr},
  {"stddev", MathStddev, 1, nullptr},
  {"median", MathMedian, 1, nullptr},
  // Special
  {"ldexp", MathLdexp, 2, nullptr},
  {"frexp", MathFrexp, 1, nullptr},
  {"modf", MathModf, 1, nullptr},
  {"erf", MathErf, 1, nullptr},
  {"erfc", MathErfc, 1, nullptr},
  {"tgamma", MathTgamma, 1, nullptr},
  {"lgamma", MathLgamma, 1, nullptr},
  {nullptr, nullptr, 0, nullptr},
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