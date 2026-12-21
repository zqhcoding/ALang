#include "digest_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kDigestFunctions[] = {
  {"md5", DigestMd5, nullptr, 1, nullptr},
  {"sha1", DigestSha1, nullptr, 1, nullptr},
  {"sha256", DigestSha256, nullptr, 1, nullptr},
  {"sha512", DigestSha512, nullptr, 1, nullptr},
  {"hmacSha256", DigestHmacSha256, nullptr, 2, nullptr},
  {"hmacSha512", DigestHmacSha512, nullptr, 2, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }
  api->RegisterFunctions(api, kDigestFunctions);
  return 0;
}
