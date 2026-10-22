#include "fs_adapter.h"
#include "fs_context.h"
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Sweep async-dispatch contexts orphaned by the completion-vs-exit race at
  // VM shutdown (ReleaseAll).
  api->RegisterObjectMethod(api, api->namespaceObj, "__finalize", FsAsyncShutdownSweep, 0);

  api->RegisterFunction(api, "open", FsOpen, 2);
  api->RegisterFunction(api, "readFile", FsReadFile, 1);
  api->RegisterFunction(api, "readBytes", FsReadBytes, 1);
  api->RegisterFunction(api, "writeFile", FsWriteFile, 2);
  api->RegisterFunction(api, "writeBytes", FsWriteBytes, 2);
  api->RegisterFunction(api, "appendFile", FsAppendFile, 2);
  api->RegisterFunction(api, "exists", FsExists, 1);
  api->RegisterFunction(api, "removeFile", FsRemove, 1);
  api->RegisterFunction(api, "removeTree", FsRemoveTree, 1);
  api->RegisterFunction(api, "rename", FsRename, 2);
  api->RegisterFunction(api, "copyFile", FsCopy, 2);
  api->RegisterFunction(api, "copyTree", FsCopyTree, 2);
  // mkDir(path, recursive=false, existOk=false) -- keyword-arg enabled
  {
    static const char *names[] = {"path", "recursive", "existOk"};
    api->RegisterFunctionN(api, "mkDir", FsMkdir, 3, names);
  }
  api->RegisterFunction(api, "removeDir", FsRmdir, 1);
  api->RegisterFunction(api, "listDir", FsListdir, 1);
  api->RegisterFunction(api, "scandir", FsScandir, 1);
  api->RegisterFunction(api, "walk", FsWalk, 1);
  api->RegisterFunction(api, "isDir", FsIsdir, 1);
  api->RegisterFunction(api, "isFile", FsIsfile, 1);
  api->RegisterFunction(api, "isLink", FsIslink, 1);
  api->RegisterFunction(api, "isWritable", FsIsWritable, 1);
  api->RegisterFunction(api, "size", FsSize, 1);
  api->RegisterFunction(api, "stat", FsStat, 1);
  api->RegisterFunction(api, "realpath", FsRealpath, 1);
  api->RegisterFunction(api, "chmod", FsChmod, 2);
  api->RegisterFunction(api, "touch", FsTouch, 1);

  return 0;
}