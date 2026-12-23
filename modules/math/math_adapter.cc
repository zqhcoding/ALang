#include "math_adapter.h"
#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <algorithm>
#include <climits>
#include <random>
#include <vector>

// RaiseError wrappers: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}

// ---------- Argument helpers ----------

// Require args[idx] to be int|float; report TypeError otherwise
// (bool/str/etc. are NOT numbers). Missing argument also reports.
static bool GetNumArg(LangModuleApi *api, const LangSlot *args, int argc, int idx, const char *funcName, double &out) {
  if (idx >= argc || (args[idx].type != LANG_SLOT_INT && args[idx].type != LANG_SLOT_FLOAT)) {
    RaiseErr(api, "TypeError", funcName);
    return false;
  }
  if (args[idx].type == LANG_SLOT_FLOAT) {
    out = args[idx].value.floatVal;
  } else {
    out = static_cast<double>(args[idx].value.intVal);
  }
  return true;
}

// Require args[idx] to be exactly int (bool rejected).
static bool GetIntArg(LangModuleApi *api, const LangSlot *args, int argc, int idx, const char *funcName, int64_t &out) {
  if (idx >= argc || args[idx].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", funcName);
    return false;
  }
  out = args[idx].value.intVal;
  return true;
}

// True if args[idx] is an int slot (caller guarantees idx < argc and numeric).
static bool IsIntSlot(const LangSlot *args, int idx) { return args[idx].type == LANG_SLOT_INT; }

static void RaiseDomain(LangModuleApi *api, const char *msg) { RaiseErr(api, "DomainError", msg); }

static void RaiseOverflow(LangModuleApi *api, const char *msg) { RaiseErr(api, "OverflowError", msg); }

// Portable signed-integer overflow detection for int64 accumulators.
static bool IntAddOverflow(int64_t a, int64_t b, int64_t *result) {
#if defined(__GNUC__) || defined(__clang__)
  return __builtin_add_overflow(a, b, result);
#else
  if (b > 0 && a > INT64_MAX - b) return true;
  if (b < 0 && a < INT64_MIN - b) return true;
  *result = a + b;
  return false;
#endif
}

static bool IntMulOverflow(int64_t a, int64_t b, int64_t *result) {
#if defined(__GNUC__) || defined(__clang__)
  return __builtin_mul_overflow(a, b, result);
#else
  if (a == 0 || b == 0) {
    *result = 0;
    return false;
  }
  double d = static_cast<double>(a) * static_cast<double>(b);
  if (d > static_cast<double>(INT64_MAX) || d < static_cast<double>(INT64_MIN)) return true;
  *result = a * b;
  return false;
#endif
}

// ---------- Basic functions (existing 21, new error semantics) ----------

LangSlot MathSqrt(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "sqrt requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "sqrt requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  if (x < 0) {
    RaiseDomain(api, "sqrt: negative input");
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, sqrt(x));
}

LangSlot MathPow(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 2) {
    RaiseErr(api, "TypeError", "pow requires exactly 2 numeric arguments");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "pow requires numeric arguments", x)) {
    return api->MakeVoid(api);
  }
  double y;
  if (!GetNumArg(api, args, argc, 1, "pow requires numeric arguments", y)) {
    return api->MakeVoid(api);
  }
  // Negative base with fractional exponent has no real value; a NaN exponent
  // must reach pow() (IEEE NaN result), not trip the domain check
  // (trunc(NaN) != NaN is always true).
  if (x < 0 && !std::isnan(y) && y != trunc(y)) {
    RaiseDomain(api, "pow: negative base with fractional exponent");
    return api->MakeVoid(api);
  }
  double r = pow(x, y);
  if (std::isinf(r)) {
    RaiseOverflow(api, "pow: result overflow");
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, r);
}

LangSlot MathSin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "sin requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "sin requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, sin(x));
}

LangSlot MathCos(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "cos requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "cos requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, cos(x));
}

LangSlot MathTan(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "tan requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "tan requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, tan(x));
}

LangSlot MathAsin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "asin requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "asin requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  if (x < -1.0 || x > 1.0) {
    RaiseDomain(api, "asin: input out of range [-1, 1]");
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, asin(x));
}

LangSlot MathAcos(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "acos requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "acos requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  if (x < -1.0 || x > 1.0) {
    RaiseDomain(api, "acos: input out of range [-1, 1]");
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, acos(x));
}

LangSlot MathAtan(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "atan requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "atan requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, atan(x));
}

LangSlot MathAtan2(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 2) {
    RaiseErr(api, "TypeError", "atan2 requires exactly 2 numeric arguments");
    return api->MakeVoid(api);
  }
  double y;
  if (!GetNumArg(api, args, argc, 0, "atan2 requires numeric arguments", y)) {
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 1, "atan2 requires numeric arguments", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, atan2(y, x));
}

LangSlot MathExp(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "exp requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "exp requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  double r = exp(x);
  if (std::isinf(r)) {
    RaiseOverflow(api, "exp: result overflow");
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, r);
}

// Shared log domain check: x < 0 -> DomainError; x == 0 returns -inf
static bool CheckLogDomain(LangModuleApi *api, double x, const char *name) {
  if (x < 0) {
    RaiseDomain(api, name);
    return false;
  }
  return true;
}

LangSlot MathLog(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "log requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "log requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  if (!CheckLogDomain(api, x, "log: negative input")) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, log(x));  // log(0) -> -inf (not thrown)
}

LangSlot MathLog2(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "log2 requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "log2 requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  if (!CheckLogDomain(api, x, "log2: negative input")) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, log2(x));
}

LangSlot MathLog10(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "log10 requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "log10 requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  if (!CheckLogDomain(api, x, "log10: negative input")) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, log10(x));
}

LangSlot MathCeil(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "ceil requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "ceil requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, ceil(x));
}

LangSlot MathFloor(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "floor requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "floor requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, floor(x));
}

LangSlot MathRound(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "round requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  // C round(): round half away from zero (NOT banker's)
  double x;
  if (!GetNumArg(api, args, argc, 0, "round requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, round(x));
}

LangSlot MathTrunc(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "trunc requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "trunc requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, trunc(x));
}

LangSlot MathFabs(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "fabs requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "fabs requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, fabs(x));
}

// div(a, b): the exact integer quotient, truncating toward zero. Truncation
// keeps the identity a == b * div(a, b) + a % b with the VM's C-style % (the
// remainder takes the dividend's sign). The float round-trip int(a / b) loses
// precision for magnitudes above 2^53 and cannot provide this.
LangSlot MathDiv(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 2) {
    RaiseErr(api, "TypeError", "div requires exactly 2 int arguments");
    return api->MakeVoid(api);
  }
  int64_t a;
  int64_t b;
  if (!GetIntArg(api, args, argc, 0, "div requires int arguments", a) ||
      !GetIntArg(api, args, argc, 1, "div requires int arguments", b)) {
    return api->MakeVoid(api);
  }
  if (b == 0) {
    RaiseErr(api, "ZeroDivisionError", "div: division by zero");
    return api->MakeVoid(api);
  }
  if (a == INT64_MIN && b == -1) {
    RaiseOverflow(api, "div: quotient out of int64 range (INT64_MIN / -1)");
    return api->MakeVoid(api);
  }
  return api->MakeInt(api, a / b);
}

// Per-thread mt19937 state for random()/seed(): the process-level instance
// was an unlocked data race under M:N scheduling (UB and torn sequences),
// and seed(n) could not hold per-thread. Each thread lazily time-seeds its
// own instance; seed(n) re-seeds the CALLING thread's instance (per-thread
// reproducibility), which the SPEC documents.
static std::mt19937 &Rng() {
  static thread_local std::mt19937 rng(static_cast<unsigned>(time(nullptr)));
  return rng;
}

LangSlot MathRandom(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  const LangVmApi *vmApi = api->Vm(api);
  if (vmApi != nullptr && vmApi->NextRandomU64 != nullptr) {
    const uint64_t r = vmApi->NextRandomU64(api);
    return api->MakeFloat(api, static_cast<double>(r >> 11) * (1.0 / 9007199254740992.0));
  }
  static thread_local std::uniform_real_distribution<double> dist(0.0, 1.0);
  return api->MakeFloat(api, dist(Rng()));
}

// seed(n): reset the generator for reproducible sequences
LangSlot MathSeed(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1 || args[0].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "seed requires exactly 1 int argument");
    return api->MakeVoid(api);
  }
  const LangVmApi *vmApi = api->Vm(api);
  if (vmApi != nullptr && vmApi->SeedRandom != nullptr) {
    vmApi->SeedRandom(api, static_cast<uint64_t>(args[0].value.intVal));
  }
  Rng().seed(static_cast<unsigned>(args[0].value.intVal));
  return api->MakeVoid(api);
}

LangSlot MathMin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 2 || (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_FLOAT) ||
      (args[1].type != LANG_SLOT_INT && args[1].type != LANG_SLOT_FLOAT)) {
    RaiseErr(api, "TypeError", "min requires exactly 2 numeric arguments");
    return api->MakeVoid(api);
  }
  if (IsIntSlot(args, 0) && IsIntSlot(args, 1)) {
    return api->MakeInt(api, std::min(args[0].value.intVal, args[1].value.intVal));
  }
  double a;
  if (!GetNumArg(api, args, argc, 0, "min", a)) {
    return api->MakeVoid(api);
  }
  double b;
  if (!GetNumArg(api, args, argc, 1, "min", b)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, std::min(a, b));
}

LangSlot MathMax(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 2 || (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_FLOAT) ||
      (args[1].type != LANG_SLOT_INT && args[1].type != LANG_SLOT_FLOAT)) {
    RaiseErr(api, "TypeError", "max requires exactly 2 numeric arguments");
    return api->MakeVoid(api);
  }
  if (IsIntSlot(args, 0) && IsIntSlot(args, 1)) {
    return api->MakeInt(api, std::max(args[0].value.intVal, args[1].value.intVal));
  }
  double a;
  if (!GetNumArg(api, args, argc, 0, "max", a)) {
    return api->MakeVoid(api);
  }
  double b;
  if (!GetNumArg(api, args, argc, 1, "max", b)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, std::max(a, b));
}

// ---------- Classification functions ----------

LangSlot MathIsinf(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "isinf requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "isinf requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeBool(api, std::isinf(x) ? 1 : 0);
}

LangSlot MathIsnan(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "isnan requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "isnan requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeBool(api, std::isnan(x) ? 1 : 0);
}

LangSlot MathIsfinite(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "isfinite requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "isfinite requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeBool(api, std::isfinite(x) ? 1 : 0);
}

// ---------- Hyperbolic functions ----------

LangSlot MathSinh(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "sinh requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "sinh requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, sinh(x));
}

LangSlot MathCosh(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "cosh requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "cosh requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, cosh(x));
}

LangSlot MathTanh(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "tanh requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "tanh requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, tanh(x));
}

LangSlot MathAsinh(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "asinh requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "asinh requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, asinh(x));
}

LangSlot MathAcosh(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "acosh requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "acosh requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  if (x < 1.0) {
    RaiseDomain(api, "acosh: input out of domain [1, +inf)");
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, acosh(x));
}

LangSlot MathAtanh(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "atanh requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "atanh requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  if (x <= -1.0 || x >= 1.0) {
    RaiseDomain(api, "atanh: input out of domain (-1, 1)");
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, atanh(x));
}

// ---------- Utility functions ----------

LangSlot MathHypot(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) {
    RaiseErr(api, "TypeError", "hypot requires at least 1 numeric argument");
    return api->MakeVoid(api);
  }
  long double sumSq = 0.0L;
  for (int i = 0; i < argc; ++i) {
    double x;
    if (!GetNumArg(api, args, argc, i, "hypot requires numeric arguments", x)) {
      return api->MakeVoid(api);
    }
    sumSq += static_cast<long double>(x) * static_cast<long double>(x);
  }
  return api->MakeFloat(api, static_cast<double>(sqrtl(sumSq)));
}

LangSlot MathCopysign(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 2) {
    RaiseErr(api, "TypeError", "copysign requires exactly 2 numeric arguments");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "copysign requires numeric arguments", x)) {
    return api->MakeVoid(api);
  }
  double y;
  if (!GetNumArg(api, args, argc, 1, "copysign requires numeric arguments", y)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, copysign(x, y));
}

LangSlot MathFmod(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 2) {
    RaiseErr(api, "TypeError", "fmod requires exactly 2 numeric arguments");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "fmod requires numeric arguments", x)) {
    return api->MakeVoid(api);
  }
  double y;
  if (!GetNumArg(api, args, argc, 1, "fmod requires numeric arguments", y)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, fmod(x, y));
}

static int64_t GcdPair(int64_t a, int64_t b) {
  // Use unsigned absolute values to avoid UB negating INT64_MIN.
  uint64_t ua = a < 0 ? ~static_cast<uint64_t>(a) + 1 : static_cast<uint64_t>(a);
  uint64_t ub = b < 0 ? ~static_cast<uint64_t>(b) + 1 : static_cast<uint64_t>(b);
  while (ub != 0) {
    uint64_t t = ua % ub;
    ua = ub;
    ub = t;
  }
  return static_cast<int64_t>(ua);
}

LangSlot MathGcd(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) {
    RaiseErr(api, "TypeError", "gcd requires at least 1 int argument");
    return api->MakeVoid(api);
  }
  int64_t g = 0;
  for (int i = 0; i < argc; ++i) {
    int64_t v;
    if (!GetIntArg(api, args, argc, i, "gcd requires int arguments", v)) {
      return api->MakeVoid(api);
    }
    if (v == 0) {
      RaiseErr(api, "ValueError", "gcd: zero argument");
      return api->MakeVoid(api);
    }
    if (v == INT64_MIN) {
      RaiseErr(api, "ValueError", "gcd: argument out of range (INT64_MIN)");
      return api->MakeVoid(api);
    }
    g = GcdPair(g, v);
  }
  return api->MakeInt(api, g);
}

LangSlot MathLcm(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1) {
    RaiseErr(api, "TypeError", "lcm requires at least 1 int argument");
    return api->MakeVoid(api);
  }
  int64_t l = 1;
  for (int i = 0; i < argc; ++i) {
    int64_t v;
    if (!GetIntArg(api, args, argc, i, "lcm requires int arguments", v)) {
      return api->MakeVoid(api);
    }
    if (v == 0) {
      RaiseErr(api, "ValueError", "lcm: zero argument");
      return api->MakeVoid(api);
    }
    if (v == INT64_MIN) {
      RaiseErr(api, "ValueError", "lcm: argument out of range (INT64_MIN)");
      return api->MakeVoid(api);
    }
    int64_t vAbs = v < 0 ? -v : v;
    int64_t g = GcdPair(l, vAbs);
    if (g == 0) {
      return api->MakeInt(api, l);
    }
    int64_t next = 0;
    if (IntMulOverflow(l / g, vAbs, &next)) {
      RaiseOverflow(api, "lcm: result out of int64 range");
      return api->MakeVoid(api);
    }
    l = next;
  }
  return api->MakeInt(api, l);
}

LangSlot MathDegrees(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "degrees requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "degrees requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, x * 180.0 / M_PI);
}

LangSlot MathRadians(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "radians requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "radians requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, x * M_PI / 180.0);
}

LangSlot MathCbrt(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "cbrt requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  // cbrt accepts negative input (unlike sqrt)
  double x;
  if (!GetNumArg(api, args, argc, 0, "cbrt requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  double r = cbrt(x);
  // glibc's runtime cbrt() is imprecise for perfect cubes (e.g. cbrt(27.0)
  // returns 3.0000000000000004 instead of exactly 3.0; the compiler builtin
  // folds to the exact value but the PLT-resolved libm symbol does not). Snap
  // to the exact integer cube root when the input is a perfect cube so callers
  // get mathematically exact results for integer inputs. The
  // rounded*rounded*rounded product is exact for cubes that fit a double's
  // 52-bit mantissa (cubes of integers up to ~2^17).
  if (std::isfinite(r) && std::abs(r) < 1e15) {
    double rounded = std::round(r);
    if (std::abs(r - rounded) < 1e-9 && rounded * rounded * rounded == x) {
      r = rounded;
    }
  }
  return api->MakeFloat(api, r);
}

LangSlot MathSign(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "sign requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "sign requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  if (x > 0) {
    return api->MakeInt(api, 1);
  }
  if (x < 0) {
    return api->MakeInt(api, -1);
  }
  return api->MakeInt(api, 0);
}

LangSlot MathClamp(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 3 || (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_FLOAT) ||
      (args[1].type != LANG_SLOT_INT && args[1].type != LANG_SLOT_FLOAT) ||
      (args[2].type != LANG_SLOT_INT && args[2].type != LANG_SLOT_FLOAT)) {
    RaiseErr(api, "TypeError", "clamp requires exactly 3 numeric arguments");
    return api->MakeVoid(api);
  }
  // All-int arguments clamp in int64 arithmetic: the double round-trip lost
  // bits past 2^53 and cast UB near INT64_MAX.
  if (IsIntSlot(args, 0) && IsIntSlot(args, 1) && IsIntSlot(args, 2)) {
    int64_t lo64 = args[1].value.intVal;
    int64_t hi64 = args[2].value.intVal;
    if (lo64 > hi64) {
      RaiseErr(api, "ValueError", "clamp: lo must not exceed hi");
      return api->MakeVoid(api);
    }
    int64_t x64 = args[0].value.intVal;
    return api->MakeInt(api, x64 < lo64 ? lo64 : (x64 > hi64 ? hi64 : x64));
  }
  double lo;
  if (!GetNumArg(api, args, argc, 1, "clamp", lo)) {
    return api->MakeVoid(api);
  }
  double hi;
  if (!GetNumArg(api, args, argc, 2, "clamp", hi)) {
    return api->MakeVoid(api);
  }
  if (lo > hi) {
    RaiseErr(api, "ValueError", "clamp: lo must not exceed hi");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "clamp", x)) {
    return api->MakeVoid(api);
  }
  double r = x < lo ? lo : (x > hi ? hi : x);
  return api->MakeFloat(api, r);
}

// ---------- Statistics functions ----------

// Walk a list argument collecting numeric values. Throws TypeError if the arg
// is not a list or contains non-numeric elements. ctx.allInts reports whether
// every element is an int slot (sum/prod keep int-typed results then).
struct NumListCtx {
  std::vector<double> values;
  std::vector<int64_t> ints;  // exact int64 mirrors of the int elements
  bool bad;
  bool allInts;
};

static bool GetNumList(LangModuleApi *api, const LangSlot *args, int argc, const char *funcName,
                       std::vector<double> &out, bool *allInts, std::vector<int64_t> *intsOut = nullptr) {
  *allInts = true;
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", funcName);
    return false;
  }
  // Dicts and sets iterate zero elements through the list iterator, which
  // used to read as an empty list (sum 0, mean "empty list" error); require
  // a real list.
  if (api->ContainerKind(api, args[0].value.objVal) != LANG_CONTAINER_LIST) {
    RaiseErr(api, "TypeError", funcName);
    return false;
  }
  NumListCtx ctx{{}, {}, false, true};
  LangSlot iterSlot1 = api->Iter(api, args[0], LANG_READ_HAND_OUT);
  LangSlot iterKey1{};
  iterKey1.type = LANG_SLOT_VOID;
  LangSlot iterVal1{};
  iterVal1.type = LANG_SLOT_VOID;
  while (api->Next(api, iterSlot1, &iterKey1, &iterVal1)) {
    [](LangModuleApi *api2, LangSlot *elem, void *userCtx) {
      auto *c = static_cast<NumListCtx *>(userCtx);
      if (elem->type == LANG_SLOT_FLOAT) {
        c->values.push_back(elem->value.floatVal);
        c->allInts = false;
      } else if (elem->type == LANG_SLOT_INT) {
        c->values.push_back(static_cast<double>(elem->value.intVal));
        c->ints.push_back(elem->value.intVal);
      } else {
        c->bad = true;
      }
    }(api, &iterVal1, &ctx);
  }
  if (ctx.bad) {
    RaiseErr(api, "TypeError", funcName);
    return false;
  }
  if (intsOut != nullptr) {
    *intsOut = std::move(ctx.ints);
  }
  *allInts = ctx.allInts;
  out = std::move(ctx.values);
  return true;
}

static bool RequireNonEmpty(LangModuleApi *api, size_t n) {
  if (n == 0) {
    RaiseErr(api, "ValueError", "statistics function requires a non-empty list");
    return true;
  }
  return false;
}

LangSlot MathSum(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  bool allInts = false;
  std::vector<int64_t> ints;
  std::vector<double> v;
  if (!GetNumList(api, args, argc, "sum requires a list of numbers", v, &allInts, &ints)) {
    return api->MakeVoid(api);
  }
  if (!allInts) {
    double s = 0.0;
    for (double x : v) {
      s += x;
    }
    return api->MakeFloat(api, s);
  }
  // Exact int64 accumulation: the double round-trip lost bits past 2^53 and
  // cast UB near INT64_MAX; the ints vector carries the original values.
  int64_t s = 0;
  for (int64_t xi : ints) {
    if (IntAddOverflow(s, xi, &s)) {
      RaiseOverflow(api, "sum: integer overflow");
      return api->MakeVoid(api);
    }
  }
  return api->MakeInt(api, s);  // empty list returns 0
}

LangSlot MathProd(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  bool allInts = false;
  std::vector<int64_t> ints;
  std::vector<double> v;
  if (!GetNumList(api, args, argc, "prod requires a list of numbers", v, &allInts, &ints)) {
    return api->MakeVoid(api);
  }
  if (!allInts) {
    double p = 1.0;
    for (double x : v) {
      p *= x;
    }
    return api->MakeFloat(api, p);
  }
  int64_t p = 1;
  for (int64_t xi : ints) {
    if (IntMulOverflow(p, xi, &p)) {
      RaiseOverflow(api, "prod: integer overflow");
      return api->MakeVoid(api);
    }
  }
  return api->MakeInt(api, p);  // empty list returns 1
}

LangSlot MathMean(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  bool ignored = false;
  std::vector<double> v;
  if (!GetNumList(api, args, argc, "mean requires a list of numbers", v, &ignored)) {
    return api->MakeVoid(api);
  }
  if (RequireNonEmpty(api, v.size())) {
    return api->MakeVoid(api);
  }
  double s = 0.0;
  for (double x : v) {
    s += x;
  }
  return api->MakeFloat(api, s / static_cast<double>(v.size()));
}

LangSlot MathVariance(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  bool ignored = false;
  std::vector<double> v;
  if (!GetNumList(api, args, argc, "variance requires a list of numbers", v, &ignored)) {
    return api->MakeVoid(api);
  }
  if (RequireNonEmpty(api, v.size())) {
    return api->MakeVoid(api);
  }
  double mean = 0.0;
  for (double x : v) {
    mean += x;
  }
  mean /= static_cast<double>(v.size());
  double acc = 0.0;
  for (double x : v) {
    double d = x - mean;
    acc += d * d;
  }
  return api->MakeFloat(api, acc / static_cast<double>(v.size()));  // population variance
}

LangSlot MathStddev(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  bool ignored = false;
  std::vector<double> v;
  if (!GetNumList(api, args, argc, "stddev requires a list of numbers", v, &ignored)) {
    return api->MakeVoid(api);
  }
  if (RequireNonEmpty(api, v.size())) {
    return api->MakeVoid(api);
  }
  double mean = 0.0;
  for (double x : v) {
    mean += x;
  }
  mean /= static_cast<double>(v.size());
  double acc = 0.0;
  for (double x : v) {
    double d = x - mean;
    acc += d * d;
  }
  return api->MakeFloat(api, sqrt(acc / static_cast<double>(v.size())));
}

LangSlot MathMedian(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  bool ignored = false;
  std::vector<double> v;
  if (!GetNumList(api, args, argc, "median requires a list of numbers", v, &ignored)) {
    return api->MakeVoid(api);
  }
  if (RequireNonEmpty(api, v.size())) {
    return api->MakeVoid(api);
  }
  std::sort(v.begin(), v.end());
  size_t n = v.size();
  if (n % 2 == 1) {
    return api->MakeFloat(api, v[n / 2]);
  }
  return api->MakeFloat(api, (v[n / 2 - 1] + v[n / 2]) / 2.0);  // even count: mean of middles
}

// ---------- Special functions ----------

LangSlot MathLdexp(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 2 || args[1].type != LANG_SLOT_INT ||
      (args[0].type != LANG_SLOT_INT && args[0].type != LANG_SLOT_FLOAT)) {
    RaiseErr(api, "TypeError", "ldexp requires (num, int)");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "ldexp", x)) {
    return api->MakeVoid(api);
  }
  int64_t i = args[1].value.intVal;
  if (i < INT_MIN || i > INT_MAX) {
    RaiseOverflow(api, "ldexp: exponent out of range");
    return api->MakeVoid(api);
  }
  double r = ldexp(x, static_cast<int>(i));
  if (std::isinf(r)) {
    RaiseOverflow(api, "ldexp: result overflow");
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, r);
}

LangSlot MathFrexp(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "frexp requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "frexp requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  int expVal = 0;
  double mantissa = frexp(x, &expVal);
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  api->Set(api, list, api->MakeVoid(api), api->MakeFloat(api, mantissa), LANG_SET_APPEND);
  api->Set(api, list, api->MakeVoid(api), api->MakeInt(api, expVal), LANG_SET_APPEND);
  return list;
}

LangSlot MathModf(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "modf requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "modf requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  double intPart = 0.0;
  double fracPart = modf(x, &intPart);
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  api->Set(api, list, api->MakeVoid(api), api->MakeFloat(api, fracPart), LANG_SET_APPEND);  // [frac, int] list
  api->Set(api, list, api->MakeVoid(api), api->MakeFloat(api, intPart), LANG_SET_APPEND);
  return list;
}

LangSlot MathErf(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "erf requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "erf requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, erf(x));
}

LangSlot MathErfc(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "erfc requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "erfc requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, erfc(x));
}

LangSlot MathTgamma(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "tgamma requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "tgamma requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, tgamma(x));
}

LangSlot MathLgamma(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1) {
    RaiseErr(api, "TypeError", "lgamma requires exactly 1 numeric argument");
    return api->MakeVoid(api);
  }
  double x;
  if (!GetNumArg(api, args, argc, 0, "lgamma requires a numeric argument", x)) {
    return api->MakeVoid(api);
  }
  return api->MakeFloat(api, lgamma(x));
}
