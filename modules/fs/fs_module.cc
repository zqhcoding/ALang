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
  api->RegisterObjectMethodN(api, api->namespaceObj, "__finalize", FsAsyncShutdownSweep, 0, nullptr);

  api->RegisterFunctionN(api, "open", FsOpen, 2, nullptr);
  api->RegisterFunctionN(api, "readFile", FsReadFile, 1, nullptr);
  api->RegisterFunctionN(api, "readBytes", FsReadBytes, 1, nullptr);
  api->RegisterFunctionN(api, "writeFile", FsWriteFile, 2, nullptr);
  api->RegisterFunctionN(api, "writeBytes", FsWriteBytes, 2, nullptr);
  api->RegisterFunctionN(api, "appendFile", FsAppendFile, 2, nullptr);
  api->RegisterFunctionN(api, "exists", FsExists, 1, nullptr);
  api->RegisterFunctionN(api, "removeFile", FsRemove, 1, nullptr);
  api->RegisterFunctionN(api, "removeTree", FsRemoveTree, 1, nullptr);
  api->RegisterFunctionN(api, "rename", FsRename, 2, nullptr);
  // copyFile(src, dst, preserveMeta=false) -- keyword-arg enabled
  {
    static const char *copyNames[] = {"src", "dst", "preserveMeta"};
    api->RegisterFunctionN(api, "copyFile", FsCopy, 3, copyNames);
  }
  // copyTree(src, dst, followLinks=false) -- keyword-arg enabled
  {
    static const char *treeNames[] = {"src", "dst", "followLinks"};
    api->RegisterFunctionN(api, "copyTree", FsCopyTree, 3, treeNames);
  }
  // mkDir(path, recursive=false, existOk=false, mode=0o755) -- keyword-arg enabled
  {
    static const char *names[] = {"path", "recursive", "existOk", "mode"};
    api->RegisterFunctionN(api, "mkDir", FsMkdir, 4, names);
  }
  api->RegisterFunctionN(api, "removeDir", FsRmdir, 1, nullptr);
  api->RegisterFunctionN(api, "listDir", FsListdir, 1, nullptr);
  api->RegisterFunctionN(api, "scanDir", FsScanDir, 1, nullptr);
  api->RegisterFunctionN(api, "walk", FsWalk, 1, nullptr);
  api->RegisterFunctionN(api, "isDir", FsIsdir, 1, nullptr);
  api->RegisterFunctionN(api, "isFile", FsIsfile, 1, nullptr);
  api->RegisterFunctionN(api, "isLink", FsIslink, 1, nullptr);
  api->RegisterFunctionN(api, "isWritable", FsIsWritable, 1, nullptr);
  api->RegisterFunctionN(api, "size", FsSize, 1, nullptr);
  api->RegisterFunctionN(api, "stat", FsStat, 1, nullptr);
  api->RegisterFunctionN(api, "realpath", FsRealpath, 1, nullptr);
  api->RegisterFunctionN(api, "chmod", FsChmod, 2, nullptr);
  api->RegisterFunctionN(api, "touch", FsTouch, 1, nullptr);

  return 0;
}