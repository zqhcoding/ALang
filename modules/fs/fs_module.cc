#include "fs_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "open", FsOpen, 2);
  api->RegisterFunction(api, "readFile", FsReadFile, 1);
  api->RegisterFunction(api, "readBytes", FsReadBytes, 1);
  api->RegisterFunction(api, "writeFile", FsWriteFile, 2);
  api->RegisterFunction(api, "exists", FsExists, 1);
  api->RegisterFunction(api, "remove", FsRemove, 1);
  api->RegisterFunction(api, "rename", FsRename, 2);
  api->RegisterFunction(api, "copy", FsCopy, 2);
  api->RegisterFunction(api, "mkDir", FsMkdir, 1);
  api->RegisterFunction(api, "rmDir", FsRmdir, 1);
  api->RegisterFunction(api, "listDir", FsListdir, 1);
  api->RegisterFunction(api, "isDir", FsIsdir, 1);
  api->RegisterFunction(api, "isFile", FsIsfile, 1);
  api->RegisterFunction(api, "size", FsSize, 1);
  api->RegisterFunction(api, "realpath", FsRealpath, 1);

  return 0;
}