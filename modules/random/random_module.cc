#include "random_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kRandomFunctions[] = {
  LANG_FUNC("seed", RandomSeed, nullptr, -1, nullptr),
  LANG_FUNC("int", RandomInt, nullptr, 2, nullptr),
  LANG_FUNC("float", RandomFloat, nullptr, 0, nullptr),
  LANG_FUNC("bytes", RandomBytes, nullptr, 1, nullptr),
  LANG_FUNC("choice", RandomChoice, nullptr, 1, nullptr),
  LANG_FUNC("shuffle", RandomShuffle, nullptr, 1, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kRandomFunctions)) {
    return 1;
  }
  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
