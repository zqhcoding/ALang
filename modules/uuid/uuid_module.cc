#include "uuid_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kUuidFunctions[] = {
  {"v4", UuidV4, nullptr, 0, nullptr},
  {"parse", UuidParse, nullptr, 1, nullptr},
  {"format", UuidFormat, nullptr, 1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }
  api->RegisterFunctions(api, kUuidFunctions);
  return 0;
}
