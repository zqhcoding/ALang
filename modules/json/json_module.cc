#include "json_adapter.h"
#include "json_edit.h"
#include "lang_module.h"

static const char *const kJsonParseArgNames[] = {"text", "jsonc"};
static const char *const kJsonStringifyArgNames[] = {"value", "indent", "sortKeys"};
static const char *const kJsonScanArgNames[] = {"text"};
static const char *const kJsonLocateArgNames[] = {"text", "path"};
static const char *const kJsonEditArgNames[] = {"text", "edits"};
static const char *const kJsonModifyArgNames[] = {"text", "ops"};
static const LangFunctionReg kJsonFunctions[] = {
  // Keyword-arg enabled registrations (signatures accept keyword args):
  //   parse(text, jsonc=true), stringify(value, indent=void, sortKeys=false)
  {"parse", JsonParse, 2, kJsonParseArgNames},
  {"stringify", JsonStringify, 3, kJsonStringifyArgNames},
  {"dumps", JsonDumps, 3, kJsonStringifyArgNames},
  {"loads", JsonLoads, 2, kJsonParseArgNames},
  // Text-level JSONC edit API (comment/format preserving saves).
  {"scan", JsonScan, 1, kJsonScanArgNames},
  {"locate", JsonLocate, 2, kJsonLocateArgNames},
  {"edit", JsonEdit, 2, kJsonEditArgNames},
  {"modify", JsonModify, 2, kJsonModifyArgNames},
  {nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunctions(api, kJsonFunctions);

  return 0;
}