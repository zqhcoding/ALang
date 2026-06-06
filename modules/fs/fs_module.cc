#include "fs_adapter.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  api->RegisterFunction(api, "open", FsOpen, 2);
  api->RegisterFunction(api, "read_file", FsReadFile, 1);
  api->RegisterFunction(api, "write_file", FsWriteFile, 2);
  api->RegisterFunction(api, "exists", FsExists, 1);
  api->RegisterFunction(api, "remove", FsRemove, 1);
  api->RegisterFunction(api, "rename", FsRename, 2);
  api->RegisterFunction(api, "copy", FsCopy, 2);
  api->RegisterFunction(api, "mkdir", FsMkdir, 1);
  api->RegisterFunction(api, "rmdir", FsRmdir, 1);
  api->RegisterFunction(api, "listdir", FsListdir, 1);
  api->RegisterFunction(api, "isdir", FsIsdir, 1);
  api->RegisterFunction(api, "isfile", FsIsfile, 1);
  api->RegisterFunction(api, "size", FsSize, 1);
  api->RegisterFunction(api, "cwd", FsCwd, 0);

  return 0;
}