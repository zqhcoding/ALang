#include "array_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "ndarray", ArrayNdarray, 1, nullptr);
  api->RegisterFunction(api, "zeros", ArrayZeros, -1, nullptr);
  api->RegisterFunction(api, "ones", ArrayOnes, -1, nullptr);
  api->RegisterFunction(api, "eye", ArrayEye, 1, nullptr);
  api->RegisterFunction(api, "arange", ArrayArange, -1, nullptr);
  api->RegisterFunction(api, "zerosLike", ArrayZerosLike, 1, nullptr);
  api->RegisterFunction(api, "onesLike", ArrayOnesLike, 1, nullptr);
  api->RegisterFunction(api, "linspace", ArrayLinspace, -1, nullptr);
  api->RegisterFunction(api, "diag", ArrayDiag, 1, nullptr);
  api->RegisterFunction(api, "full", ArrayFull, 2, nullptr);
  api->RegisterFunction(api, "identity", ArrayIdentity, 1, nullptr);
  api->RegisterFunction(api, "fromBytes", ArrayFromBytes, -1, nullptr);

  return 0;
}
