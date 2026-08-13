#include "array_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "ndarray", ArrayNdarray, 1);
  api->RegisterFunction(api, "zeros", ArrayZeros, -1);
  api->RegisterFunction(api, "ones", ArrayOnes, -1);
  api->RegisterFunction(api, "eye", ArrayEye, 1);
  api->RegisterFunction(api, "arange", ArrayArange, -1);
  api->RegisterFunction(api, "zeros_like", ArrayZerosLike, 1);
  api->RegisterFunction(api, "ones_like", ArrayOnesLike, 1);

  return 0;
}
