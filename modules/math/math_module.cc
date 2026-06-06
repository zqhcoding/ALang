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

  api->RegisterFunction(api, "sqrt", MathSqrt, 1);
  api->RegisterFunction(api, "pow", MathPow, 2);
  api->RegisterFunction(api, "sin", MathSin, 1);
  api->RegisterFunction(api, "cos", MathCos, 1);
  api->RegisterFunction(api, "tan", MathTan, 1);
  api->RegisterFunction(api, "asin", MathAsin, 1);
  api->RegisterFunction(api, "acos", MathAcos, 1);
  api->RegisterFunction(api, "atan", MathAtan, 1);
  api->RegisterFunction(api, "atan2", MathAtan2, 2);
  api->RegisterFunction(api, "exp", MathExp, 1);
  api->RegisterFunction(api, "log", MathLog, 1);
  api->RegisterFunction(api, "log2", MathLog2, 1);
  api->RegisterFunction(api, "log10", MathLog10, 1);
  api->RegisterFunction(api, "ceil", MathCeil, 1);
  api->RegisterFunction(api, "floor", MathFloor, 1);
  api->RegisterFunction(api, "round", MathRound, 1);
  api->RegisterFunction(api, "trunc", MathTrunc, 1);
  api->RegisterFunction(api, "fabs", MathFabs, 1);
  api->RegisterFunction(api, "random", MathRandom, 0);
  api->RegisterFunction(api, "min", MathMin, 2);
  api->RegisterFunction(api, "max", MathMax, 2);

  RegisterConst(api, "PI", M_PI);
  RegisterConst(api, "E", M_E);
  RegisterConst(api, "inf", std::numeric_limits<double>::infinity());
  {
    LangSlot nanSlot;
    nanSlot.type = LANG_SLOT_FLOAT;
    nanSlot.value.floatVal = std::numeric_limits<double>::quiet_NaN();
    api->SetAttr(api, api->namespaceObj, "nan", nanSlot);
  }

  return 0;
}