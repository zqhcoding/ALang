#include "path_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Register constants as module attributes
#ifdef _WIN32
  LangSlot sepSlot = api->MakeString("\\");
  LangSlot delimSlot = api->MakeString(";");
#else
  LangSlot sepSlot = api->MakeString("/");
  LangSlot delimSlot = api->MakeString(":");
#endif
  api->SetAttr(api, api->namespaceObj, "sep", sepSlot);
  api->SetAttr(api, api->namespaceObj, "delimiter", delimSlot);

  // Register functions (all variadic where needed)
  api->RegisterFunction(api, "join", PathJoin, -1);
  api->RegisterFunction(api, "normalize", PathNormalize, 1);
  api->RegisterFunction(api, "resolve", PathResolve, -1);
  api->RegisterFunction(api, "relative", PathRelative, 2);
  api->RegisterFunction(api, "dirName", PathDirName, 1);
  api->RegisterFunction(api, "baseName", PathBaseName, -1);
  api->RegisterFunction(api, "extName", PathExtName, 1);
  api->RegisterFunction(api, "parse", PathParse, 1);
  api->RegisterFunction(api, "format", PathFormat, 1);
  api->RegisterFunction(api, "isAbsolute", PathIsAbsolute, 1);
  api->RegisterFunction(api, "toSlash", PathToSlash, 1);
  api->RegisterFunction(api, "fromSlash", PathFromSlash, 1);
  api->RegisterFunction(api, "expandUser", PathExpandUser, -1);
  api->RegisterFunction(api, "commonPath", PathCommonPath, -1);
  api->RegisterFunction(api, "sameFile", PathSameFile, 2);
  api->RegisterFunction(api, "isLink", PathIsLink, 1);

  return 0;
}
