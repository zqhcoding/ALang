#include "lang_module.h"
#include "re_adapter.h"

// Flag constants matching Python re module flags.
// Internally mapped to PCRE2 flags in re_adapter.cc.
#define RE_I 1       // IGNORECASE  -> PCRE2_CASELESS
#define RE_M 2       // MULTILINE   -> PCRE2_MULTILINE
#define RE_S 4       // DOTALL      -> PCRE2_DOTALL
#define RE_A 8       // ASCII       -> (default, no PCRE2_UCP)
#define RE_X 16      // VERBOSE     -> PCRE2_EXTENDED

static void RegisterFlag(LangModuleApi *api, const char *name, long value) {
  LangSlot slot;
  slot.type = LANG_SLOT_INT;
  slot.value.intVal = value;
  api->SetAttr(api, api->namespaceObj, name, slot);
}

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Register module-level functions
  api->RegisterFunction(api, "match", ReMatch, 2);
  api->RegisterFunction(api, "fullMatch", ReFullMatch, 2);
  api->RegisterFunction(api, "search", ReSearch, 2);
  api->RegisterFunction(api, "findAll", ReFindAll, 2);
  api->RegisterFunction(api, "findIter", ReFindIter, 2);
  // sub/subn take an optional 4th flags argument (SPEC fix: flags were
  // previously read from the wrong argument index and silently ignored)
  api->RegisterFunction(api, "sub", ReSub, -1);
  api->RegisterFunction(api, "subn", ReSubN, -1);
  api->RegisterFunction(api, "split", ReSplit, -1);
  api->RegisterFunction(api, "compile", ReCompile, -1);
  api->RegisterFunction(api, "escape", ReEscape, 1);
  api->RegisterFunction(api, "purge", RePurge, 0);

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
