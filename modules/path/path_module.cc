#include "path_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Register constants as module attributes. path.sep is always "/" for
  // cross-platform consistency — all path module functions return
  // forward-slash-normalized paths. path.fromSlash() converts to native
  // separators when needed. path.delimiter is platform-specific (used for
  // PATH environment variable splitting, not path components).
  LangSlot sepSlot = api->MakeString("/");
#ifdef _WIN32
  LangSlot delimSlot = api->MakeString(";");
#else
  LangSlot delimSlot = api->MakeString(":");
#endif
  api->SetAttr(api, api->namespaceObj, "sep", sepSlot);
  api->SetAttr(api, api->namespaceObj, "delimiter", delimSlot);

  // Register functions (all variadic where needed)
  api->RegisterFunctionN(api, "join", PathJoin, -1, nullptr);
  api->RegisterFunctionN(api, "normalize", PathNormalize, 1, nullptr);
  api->RegisterFunctionN(api, "resolve", PathResolve, -1, nullptr);
  api->RegisterFunctionN(api, "relative", PathRelative, 2, nullptr);
  api->RegisterFunctionN(api, "dirName", PathDirName, 1, nullptr);
  api->RegisterFunctionN(api, "baseName", PathBaseName, -1, nullptr);
  api->RegisterFunctionN(api, "extName", PathExtName, 1, nullptr);
  api->RegisterFunctionN(api, "parse", PathParse, 1, nullptr);
  api->RegisterFunctionN(api, "format", PathFormat, 1, nullptr);
  api->RegisterFunctionN(api, "isAbsolute", PathIsAbsolute, 1, nullptr);
  api->RegisterFunctionN(api, "toSlash", PathToSlash, 1, nullptr);
  api->RegisterFunctionN(api, "fromSlash", PathFromSlash, 1, nullptr);
  api->RegisterFunctionN(api, "expandUser", PathExpandUser, -1, nullptr);
  api->RegisterFunctionN(api, "commonPath", PathCommonPath, -1, nullptr);
  api->RegisterFunctionN(api, "sameFile", PathSameFile, 2, nullptr);
  api->RegisterFunctionN(api, "isLink", PathIsLink, 1, nullptr);

  return 0;
}
