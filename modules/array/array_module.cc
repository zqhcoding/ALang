#include "array_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kArrayFunctions[] = {
  LANG_FUNC("ndarray", ArrayNdarray, nullptr, 1, nullptr),
  LANG_FUNC("zeros", ArrayZeros, nullptr, -1, nullptr),
  LANG_FUNC("ones", ArrayOnes, nullptr, -1, nullptr),
  LANG_FUNC("eye", ArrayEye, nullptr, 1, nullptr),
  LANG_FUNC("arange", ArrayArange, nullptr, -1, nullptr),
  LANG_FUNC("zerosLike", ArrayZerosLike, nullptr, 1, nullptr),
  LANG_FUNC("onesLike", ArrayOnesLike, nullptr, 1, nullptr),
  LANG_FUNC("linspace", ArrayLinspace, nullptr, -1, nullptr),
  LANG_FUNC("diag", ArrayDiag, nullptr, 1, nullptr),
  LANG_FUNC("full", ArrayFull, nullptr, 2, nullptr),
  LANG_FUNC("identity", ArrayIdentity, nullptr, 1, nullptr),
  LANG_FUNC("fromBytes", ArrayFromBytes, nullptr, -1, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kArrayFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
