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
  LANG_FUNC("parse", JsonParse, nullptr, 2, kJsonParseArgNames),
  LANG_FUNC("stringify", JsonStringify, nullptr, 3, kJsonStringifyArgNames),
  LANG_FUNC("dumps", JsonDumps, nullptr, 3, kJsonStringifyArgNames),
  LANG_FUNC("loads", JsonLoads, nullptr, 2, kJsonParseArgNames),
  // Text-level JSONC edit API (comment/format preserving saves).
  LANG_FUNC("scan", JsonScan, nullptr, 1, kJsonScanArgNames),
  LANG_FUNC("locate", JsonLocate, nullptr, 2, kJsonLocateArgNames),
  LANG_FUNC("edit", JsonEdit, nullptr, 2, kJsonEditArgNames),
  LANG_FUNC("modify", JsonModify, nullptr, 2, kJsonModifyArgNames),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  if (LANG_REGISTER_FUNCTIONS(api, kJsonFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
