#include "lang_module.h"
#include "re_adapter.h"

// Flag constants matching Python re module flags.
// Internally mapped to PCRE2 flags in re_adapter.cc.
#define RE_I 1   // IGNORECASE  -> PCRE2_CASELESS
#define RE_M 2   // MULTILINE   -> PCRE2_MULTILINE
#define RE_S 4   // DOTALL      -> PCRE2_DOTALL
#define RE_A 8   // ASCII       -> (default, no PCRE2_UCP)
#define RE_X 16  // VERBOSE     -> PCRE2_EXTENDED

static void RegisterFlag(LangModuleApi *api, const char *name, long value) {
  LangSlot slot;
  slot.type = LANG_SLOT_INT;
  slot.value.intVal = value;
  api->Set(api, api->Module(api), api->MakeString(api, name, strlen(name)), slot, LANG_SET_PUT);
}

static const LangFunctionReg kReFunctions[] = {
  // Register module-level functions
  LANG_FUNC("match", ReMatch, nullptr, 2, nullptr),
  LANG_FUNC("fullMatch", ReFullMatch, nullptr, 2, nullptr),
  LANG_FUNC("search", ReSearch, nullptr, 2, nullptr),
  LANG_FUNC("findAll", ReFindAll, nullptr, 2, nullptr),
  LANG_FUNC("findIter", ReFindIter, nullptr, 2, nullptr),
  // sub/subn take an optional 4th flags argument
  LANG_FUNC("sub", ReSub, nullptr, -1, nullptr),
  LANG_FUNC("subn", ReSubN, nullptr, -1, nullptr),
  LANG_FUNC("split", ReSplit, nullptr, -1, nullptr),
  LANG_FUNC("compile", ReCompile, nullptr, -1, nullptr),
  LANG_FUNC("escape", ReEscape, nullptr, 1, nullptr),
  LANG_FUNC("purge", RePurge, nullptr, 0, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kReFunctions)) {
    return 1;
  }

  // Register flag constants
  RegisterFlag(api, "I", RE_I);
  RegisterFlag(api, "IGNORECASE", RE_I);
  RegisterFlag(api, "M", RE_M);
  RegisterFlag(api, "MULTILINE", RE_M);
  RegisterFlag(api, "S", RE_S);
  RegisterFlag(api, "DOTALL", RE_S);
  RegisterFlag(api, "A", RE_A);
  RegisterFlag(api, "ASCII", RE_A);
  RegisterFlag(api, "X", RE_X);
  RegisterFlag(api, "VERBOSE", RE_X);

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
