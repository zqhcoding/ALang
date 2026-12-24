#include "codec_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kCodecFunctions[] = {
  LANG_FUNC("decode", CodecDecode, nullptr, 2, nullptr),
  LANG_FUNC("encode", CodecEncode, nullptr, 2, nullptr),
  LANG_FUNC("names", CodecNames, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kCodecFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
