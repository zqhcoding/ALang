#include "array_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kArrayFunctions[] = {
  {"ndarray", ArrayNdarray, 1, nullptr},   {"zeros", ArrayZeros, -1, nullptr},
  {"ones", ArrayOnes, -1, nullptr},        {"eye", ArrayEye, 1, nullptr},
  {"arange", ArrayArange, -1, nullptr},    {"zerosLike", ArrayZerosLike, 1, nullptr},
  {"onesLike", ArrayOnesLike, 1, nullptr}, {"linspace", ArrayLinspace, -1, nullptr},
  {"diag", ArrayDiag, 1, nullptr},         {"full", ArrayFull, 2, nullptr},
  {"identity", ArrayIdentity, 1, nullptr}, {"fromBytes", ArrayFromBytes, -1, nullptr},
  {nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kArrayFunctions);

  return 0;
}
