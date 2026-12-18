#include "lang_module.h"
#include "re_adapter.h"

// Borrows a raw Object pointer as a container slot for the Get/Set protocol
// entries. The container argument is never consumed, so no pin is taken.
static LangSlot ObjSlot(void *obj) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  s.value.objVal = obj;
  return s;
}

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
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, name, strlen(name)), slot, LANG_SET_PUT);
}

static const LangFunctionReg kReFunctions[] = {
  // Register module-level functions
  {"match", ReMatch, nullptr, 2, nullptr},
  {"fullMatch", ReFullMatch, nullptr, 2, nullptr},
  {"search", ReSearch, nullptr, 2, nullptr},
  {"findAll", ReFindAll, nullptr, 2, nullptr},
  {"findIter", ReFindIter, nullptr, 2, nullptr},
  // sub/subn take an optional 4th flags argument
  {"sub", ReSub, nullptr, -1, nullptr},
  {"subn", ReSubN, nullptr, -1, nullptr},
  {"split", ReSplit, nullptr, -1, nullptr},
  {"compile", ReCompile, nullptr, -1, nullptr},
  {"escape", ReEscape, nullptr, 1, nullptr},
  {"purge", RePurge, nullptr, 0, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kReFunctions);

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
