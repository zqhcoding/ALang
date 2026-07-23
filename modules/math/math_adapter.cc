#include "math_adapter.h"
#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <algorithm>
#include <random>

static double GetFloatArg(LangSlot *args, int argc, int idx) {
  if (idx >= argc) {
    return 0.0;
  }
  if (args[idx].type == LANG_SLOT_FLOAT) {
    return args[idx].value.floatVal;
  }
  if (args[idx].type == LANG_SLOT_INT) {
    return static_cast<double>(args[idx].value.intVal);
  }
  return 0.0;
}

LangSlot MathSqrt(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(sqrt(GetFloatArg(args, argc, 0)));
}

LangSlot MathPow(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(pow(GetFloatArg(args, argc, 0), GetFloatArg(args, argc, 1)));
}

LangSlot MathSin(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(sin(GetFloatArg(args, argc, 0)));
}

LangSlot MathCos(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(cos(GetFloatArg(args, argc, 0)));
}

LangSlot MathTan(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(tan(GetFloatArg(args, argc, 0)));
}

LangSlot MathAsin(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(asin(GetFloatArg(args, argc, 0)));
}

LangSlot MathAcos(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(acos(GetFloatArg(args, argc, 0)));
}

LangSlot MathAtan(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(atan(GetFloatArg(args, argc, 0)));
}

LangSlot MathAtan2(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(atan2(GetFloatArg(args, argc, 0), GetFloatArg(args, argc, 1)));
}

LangSlot MathExp(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(exp(GetFloatArg(args, argc, 0)));
}

LangSlot MathLog(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(log(GetFloatArg(args, argc, 0)));
}

LangSlot MathLog2(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(log2(GetFloatArg(args, argc, 0)));
}

LangSlot MathLog10(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(log10(GetFloatArg(args, argc, 0)));
}

LangSlot MathCeil(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(ceil(GetFloatArg(args, argc, 0)));
}

LangSlot MathFloor(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(floor(GetFloatArg(args, argc, 0)));
}

LangSlot MathRound(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(round(GetFloatArg(args, argc, 0)));
}

LangSlot MathTrunc(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(trunc(GetFloatArg(args, argc, 0)));
}

LangSlot MathFabs(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeFloat(fabs(GetFloatArg(args, argc, 0)));
}

LangSlot MathRandom(LangModuleApi *api, LangSlot *args, int argc) {
  static bool seeded = false;
  static std::mt19937 rng;
  static std::uniform_real_distribution<double> dist(0.0, 1.0);
  if (!seeded) {
    rng.seed(static_cast<unsigned>(time(nullptr)));
    seeded = true;
  }
  return api->MakeFloat(dist(rng));
}

LangSlot MathMin(LangModuleApi *api, LangSlot *args, int argc) {
  double a = GetFloatArg(args, argc, 0);
  double b = GetFloatArg(args, argc, 1);
  if (args[0].type == LANG_SLOT_INT && args[1].type == LANG_SLOT_INT) {
    return api->MakeInt(std::min(args[0].value.intVal, args[1].value.intVal));
  }
  return api->MakeFloat(std::min(a, b));
}

LangSlot MathMax(LangModuleApi *api, LangSlot *args, int argc) {
  double a = GetFloatArg(args, argc, 0);
  double b = GetFloatArg(args, argc, 1);
  if (args[0].type == LANG_SLOT_INT && args[1].type == LANG_SLOT_INT) {
    return api->MakeInt(std::max(args[0].value.intVal, args[1].value.intVal));
  }
  return api->MakeFloat(std::max(a, b));
}