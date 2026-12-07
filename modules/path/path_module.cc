#include "path_adapter.h"
#include "lang_module.h"

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(s, strlen(s)); }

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
  api->SetAttr(api, api->namespaceObj, "sep", sepSlot);
  api->SetAttr(api, api->namespaceObj, "delimiter", delimSlot);

  // Register functions (all variadic where needed)
  api->RegisterFunction(api, "join", PathJoin, -1, nullptr);
  api->RegisterFunction(api, "normalize", PathNormalize, 1, nullptr);
  api->RegisterFunction(api, "resolve", PathResolve, -1, nullptr);
  api->RegisterFunction(api, "relative", PathRelative, 2, nullptr);
  api->RegisterFunction(api, "dirName", PathDirName, 1, nullptr);
  api->RegisterFunction(api, "baseName", PathBaseName, -1, nullptr);
  api->RegisterFunction(api, "extName", PathExtName, 1, nullptr);
  api->RegisterFunction(api, "parse", PathParse, 1, nullptr);
  api->RegisterFunction(api, "format", PathFormat, 1, nullptr);
  api->RegisterFunction(api, "isAbsolute", PathIsAbsolute, 1, nullptr);
  api->RegisterFunction(api, "toSlash", PathToSlash, 1, nullptr);
  api->RegisterFunction(api, "fromSlash", PathFromSlash, 1, nullptr);
  api->RegisterFunction(api, "expandUser", PathExpandUser, -1, nullptr);
  api->RegisterFunction(api, "commonPath", PathCommonPath, -1, nullptr);
  api->RegisterFunction(api, "sameFile", PathSameFile, 2, nullptr);
  api->RegisterFunction(api, "isLink", PathIsLink, 1, nullptr);

  return 0;
}
