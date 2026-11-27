#include "codec_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctionN(api, "decode", CodecDecode, 2, nullptr);
  api->RegisterFunctionN(api, "encode", CodecEncode, 2, nullptr);
  api->RegisterFunctionN(api, "names", CodecNames, 0, nullptr);

  return 0;
}
