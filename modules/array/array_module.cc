#include "array_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctionN(api, "ndarray", ArrayNdarray, 1, nullptr);
  api->RegisterFunctionN(api, "zeros", ArrayZeros, -1, nullptr);
  api->RegisterFunctionN(api, "ones", ArrayOnes, -1, nullptr);
  api->RegisterFunctionN(api, "eye", ArrayEye, 1, nullptr);
  api->RegisterFunctionN(api, "arange", ArrayArange, -1, nullptr);
  api->RegisterFunctionN(api, "zerosLike", ArrayZerosLike, 1, nullptr);
  api->RegisterFunctionN(api, "onesLike", ArrayOnesLike, 1, nullptr);
  api->RegisterFunctionN(api, "linspace", ArrayLinspace, -1, nullptr);
  api->RegisterFunctionN(api, "diag", ArrayDiag, 1, nullptr);
  api->RegisterFunctionN(api, "full", ArrayFull, 2, nullptr);
  api->RegisterFunctionN(api, "identity", ArrayIdentity, 1, nullptr);
  api->RegisterFunctionN(api, "fromBytes", ArrayFromBytes, -1, nullptr);

  return 0;
}
