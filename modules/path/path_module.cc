#include "path_adapter.h"
#include "lang_module.h"

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

static const LangFunctionReg kPathFunctions[] = {
  // Register functions (all variadic where needed)
  LANG_FUNC("join", PathJoin, nullptr, -1, nullptr),
  LANG_FUNC("normalize", PathNormalize, nullptr, 1, nullptr),
  LANG_FUNC("resolve", PathResolve, nullptr, -1, nullptr),
  LANG_FUNC("relative", PathRelative, nullptr, 2, nullptr),
  LANG_FUNC("dirName", PathDirName, nullptr, 1, nullptr),
  LANG_FUNC("baseName", PathBaseName, nullptr, -1, nullptr),
  LANG_FUNC("extName", PathExtName, nullptr, 1, nullptr),
  LANG_FUNC("parse", PathParse, nullptr, 1, nullptr),
  LANG_FUNC("format", PathFormat, nullptr, 1, nullptr),
  LANG_FUNC("isAbsolute", PathIsAbsolute, nullptr, 1, nullptr),
  LANG_FUNC("toSlash", PathToSlash, nullptr, 1, nullptr),
  LANG_FUNC("fromSlash", PathFromSlash, nullptr, 1, nullptr),
  LANG_FUNC("expandUser", PathExpandUser, nullptr, -1, nullptr),
  LANG_FUNC("commonPath", PathCommonPath, nullptr, -1, nullptr),
  LANG_FUNC("sameFile", PathSameFile, nullptr, 2, nullptr),
  LANG_FUNC("isLink", PathIsLink, nullptr, 1, nullptr),
  LANG_FUNC_END,
};

static int ModuleInit(LangModuleApi *api) {
  // Register constants as module attributes. path.sep is always "/" for
  // cross-platform consistency — all path module functions return
  // forward-slash-normalized paths. path.fromSlash() converts to native
  // separators when needed. path.delimiter is platform-specific (used for
  // PATH environment variable splitting, not path components).
  LangSlot sepSlot = MkStr(api, "/");
#ifdef _WIN32
  LangSlot delimSlot = MkStr(api, ";");
#else
  LangSlot delimSlot = MkStr(api, ":");
#endif
  api->Set(api, api->Module(api), api->MakeString(api, "sep", strlen("sep")), sepSlot, LANG_SET_PUT);
  api->Set(api, api->Module(api), api->MakeString(api, "delimiter", strlen("delimiter")), delimSlot, LANG_SET_PUT);

  if (LANG_REGISTER_FUNCTIONS(api, kPathFunctions)) {
    return 1;
  }

  return 0;
}

LANG_MODULE_ENTRY(ModuleInit);
