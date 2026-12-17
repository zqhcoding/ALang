#include "codec_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kCodecFunctions[] = {
  {"decode", CodecDecode, 2, nullptr},
  {"encode", CodecEncode, 2, nullptr},
  {"names", CodecNames, 0, nullptr},
  {nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kCodecFunctions);

  return 0;
}
