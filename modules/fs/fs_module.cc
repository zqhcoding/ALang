#include "fs_adapter.h"
#include "fs_context.h"
#include "lang_module.h"
#include "blocking_queue.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Register the native wait-point hooks on this module copy of the work
  // queue: the saturation fallback runs work items inline on the
  // submitting executor, and those blocking syscalls must be registered
  // quiescent for the GC safepoint quorum (no-op on pool worker threads).
  if (api->BeginNativeWait != nullptr && api->EndNativeWait != nullptr) {
    BlockingWorkQueue::Instance().SetWaitPointHooks(
      [](void *a) { static_cast<LangModuleApi *>(a)->BeginNativeWait(static_cast<LangModuleApi *>(a)); },
      [](void *a) { static_cast<LangModuleApi *>(a)->EndNativeWait(static_cast<LangModuleApi *>(a)); }, api);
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
  // copyFile(src, dst, preserveMeta=false) -- keyword-arg enabled
  {
    static const char *copyNames[] = {"src", "dst", "preserveMeta"};
    api->RegisterFunctionN(api, "copyFile", FsCopy, 3, copyNames);
  }
  api->RegisterFunction(api, "copyTree", FsCopyTree, 2);
  // mkDir(path, recursive=false, existOk=false, mode=0o755) -- keyword-arg enabled
  {
    static const char *names[] = {"path", "recursive", "existOk", "mode"};
    api->RegisterFunctionN(api, "mkDir", FsMkdir, 4, names);
  }
  api->RegisterFunction(api, "removeDir", FsRmdir, 1);
  api->RegisterFunction(api, "listDir", FsListdir, 1);
  api->RegisterFunction(api, "scanDir", FsScanDir, 1);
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