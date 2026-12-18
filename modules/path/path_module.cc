#include "path_adapter.h"
#include "lang_module.h"

// Borrows a raw Object pointer as a container slot for the Get/Set protocol
// entries. The container argument is never consumed, so no pin is taken.
static LangSlot ObjSlot(void *obj) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  s.value.objVal = obj;
  return s;
}

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

static const LangFunctionReg kPathFunctions[] = {
  // Register functions (all variadic where needed)
  {"join", PathJoin, nullptr, -1, nullptr},
  {"normalize", PathNormalize, nullptr, 1, nullptr},
  {"resolve", PathResolve, nullptr, -1, nullptr},
  {"relative", PathRelative, nullptr, 2, nullptr},
  {"dirName", PathDirName, nullptr, 1, nullptr},
  {"baseName", PathBaseName, nullptr, -1, nullptr},
  {"extName", PathExtName, nullptr, 1, nullptr},
  {"parse", PathParse, nullptr, 1, nullptr},
  {"format", PathFormat, nullptr, 1, nullptr},
  {"isAbsolute", PathIsAbsolute, nullptr, 1, nullptr},
  {"toSlash", PathToSlash, nullptr, 1, nullptr},
  {"fromSlash", PathFromSlash, nullptr, 1, nullptr},
  {"expandUser", PathExpandUser, nullptr, -1, nullptr},
  {"commonPath", PathCommonPath, nullptr, -1, nullptr},
  {"sameFile", PathSameFile, nullptr, 2, nullptr},
  {"isLink", PathIsLink, nullptr, 1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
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
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "sep", strlen("sep")), sepSlot, LANG_SET_PUT);
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "delimiter", strlen("delimiter")), delimSlot,
           LANG_SET_PUT);

  api->RegisterFunctions(api, kPathFunctions);

  return 0;
}
