#include "random_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kRandomFunctions[] = {
  {"seed", RandomSeed, nullptr, -1, nullptr},    {"int", RandomInt, nullptr, 2, nullptr},
  {"float", RandomFloat, nullptr, 0, nullptr},   {"bytes", RandomBytes, nullptr, 1, nullptr},
  {"choice", RandomChoice, nullptr, 1, nullptr}, {"shuffle", RandomShuffle, nullptr, 1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }
  api->RegisterFunctions(api, kRandomFunctions);
  return 0;
}
