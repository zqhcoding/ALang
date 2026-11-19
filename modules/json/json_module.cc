#include "json_adapter.h"
#include "json_edit.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Keyword-arg enabled registrations (signatures accept keyword args):
  //   parse(text, jsonc=true), stringify(value, indent=void, sortKeys=false)
  {
    static const char *parseNames[] = {"text", "jsonc"};
    api->RegisterFunctionN(api, "parse", JsonParse, 2, parseNames);
    static const char *stringifyNames[] = {"value", "indent", "sortKeys"};
    api->RegisterFunctionN(api, "stringify", JsonStringify, 3, stringifyNames);
    api->RegisterFunctionN(api, "dumps", JsonDumps, 3, stringifyNames);
    api->RegisterFunctionN(api, "loads", JsonLoads, 2, parseNames);
  }

  // Text-level JSONC edit API (comment/format preserving saves).
  {
    static const char *scanNames[] = {"text"};
    api->RegisterFunctionN(api, "scan", JsonScan, 1, scanNames);
    static const char *locateNames[] = {"text", "path"};
    api->RegisterFunctionN(api, "locate", JsonLocate, 2, locateNames);
    static const char *editNames[] = {"text", "edits"};
    api->RegisterFunctionN(api, "edit", JsonEdit, 2, editNames);
    static const char *modifyNames[] = {"text", "ops"};
    api->RegisterFunctionN(api, "modify", JsonModify, 2, modifyNames);
  }

  return 0;
}