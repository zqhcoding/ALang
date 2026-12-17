#include "path_adapter.h"
#include "lang_module.h"

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(s, strlen(s)); }

static const LangFunctionReg kPathFunctions[] = {
  // Register functions (all variadic where needed)
  {"join", PathJoin, -1, nullptr},
  {"normalize", PathNormalize, 1, nullptr},
  {"resolve", PathResolve, -1, nullptr},
  {"relative", PathRelative, 2, nullptr},
  {"dirName", PathDirName, 1, nullptr},
  {"baseName", PathBaseName, -1, nullptr},
  {"extName", PathExtName, 1, nullptr},
  {"parse", PathParse, 1, nullptr},
  {"format", PathFormat, 1, nullptr},
  {"isAbsolute", PathIsAbsolute, 1, nullptr},
  {"toSlash", PathToSlash, 1, nullptr},
  {"fromSlash", PathFromSlash, 1, nullptr},
  {"expandUser", PathExpandUser, -1, nullptr},
  {"commonPath", PathCommonPath, -1, nullptr},
  {"sameFile", PathSameFile, 2, nullptr},
  {"isLink", PathIsLink, 1, nullptr},
  {nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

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
  api->SetAttr(api, api->Module(api), "sep", sepSlot);
  api->SetAttr(api, api->Module(api), "delimiter", delimSlot);

  api->RegisterFunctions(api, kPathFunctions);

  return 0;
}
