#include "array_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kArrayFunctions[] = {
  {"ndarray", ArrayNdarray, nullptr, 1, nullptr},   {"zeros", ArrayZeros, nullptr, -1, nullptr},
  {"ones", ArrayOnes, nullptr, -1, nullptr},        {"eye", ArrayEye, nullptr, 1, nullptr},
  {"arange", ArrayArange, nullptr, -1, nullptr},    {"zerosLike", ArrayZerosLike, nullptr, 1, nullptr},
  {"onesLike", ArrayOnesLike, nullptr, 1, nullptr}, {"linspace", ArrayLinspace, nullptr, -1, nullptr},
  {"diag", ArrayDiag, nullptr, 1, nullptr},         {"full", ArrayFull, nullptr, 2, nullptr},
  {"identity", ArrayIdentity, nullptr, 1, nullptr}, {"fromBytes", ArrayFromBytes, nullptr, -1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Domain-table readiness: this module reads the VM environment table
  // (Wrap/Unwrap). A VM built against an older header has a shorter table;
  // refuse to load instead of reading entries it never set.
  if (!LangTableReady(api->Vm(api), sizeof(LangVmApi))) {
    return 1;
  }

  api->RegisterFunctions(api, kArrayFunctions);

  return 0;
}
