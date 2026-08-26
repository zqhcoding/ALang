#include "json_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Keyword-arg enabled registrations per SPEC signatures:
  //   parse(text, strict=true), stringify(value, indent=void, sortKeys=false)
  {
    static const char *parseNames[] = {"text", "strict"};
    api->RegisterFunctionN(api, "parse", JsonParse, 2, parseNames);
    static const char *stringifyNames[] = {"value", "indent", "sortKeys"};
    api->RegisterFunctionN(api, "stringify", JsonStringify, 3, stringifyNames);
    api->RegisterFunctionN(api, "dumps", JsonDumps, 3, stringifyNames);
    api->RegisterFunctionN(api, "loads", JsonLoads, 2, parseNames);
  }

  return 0;
}