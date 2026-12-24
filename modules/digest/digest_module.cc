#include "digest_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kDigestFunctions[] = {
  LANG_FUNC("md5", DigestMd5, nullptr, 1, nullptr),
  LANG_FUNC("sha1", DigestSha1, nullptr, 1, nullptr),
  LANG_FUNC("sha256", DigestSha256, nullptr, 1, nullptr),
  LANG_FUNC("sha512", DigestSha512, nullptr, 1, nullptr),
  LANG_FUNC("hmacSha256", DigestHmacSha256, nullptr, 2, nullptr),
  LANG_FUNC("hmacSha512", DigestHmacSha512, nullptr, 2, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kDigestFunctions)) {
    return 1;
  }
  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
