#include "uuid_adapter.h"
#include "lang_module.h"

static const LangFunctionReg kUuidFunctions[] = {
  LANG_FUNC("v4", UuidV4, nullptr, 0, nullptr),
  LANG_FUNC("parse", UuidParse, nullptr, 1, nullptr),
  LANG_FUNC("format", UuidFormat, nullptr, 1, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kUuidFunctions)) {
    return 1;
  }
  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
