#include "fs_adapter.h"
#include "fs_context.h"
#include "fs_watch.h"
#include "lang_module.h"
#include "blocking_queue.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // The file-change watcher threads check shutdown through this probe (the
  // module API's IsVmShuttingDown with this api captured) before touching VM
  // state during teardown.
  fswatch::SetShutdownProbe(api->IsVmShuttingDown, api);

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
  api->RegisterObjectMethod(api, api->namespaceObj, "__finalize", FsAsyncShutdownSweep, 0, nullptr);

  api->RegisterFunction(api, "open", FsOpen, 2, nullptr);
  api->RegisterFunction(api, "readFile", FsReadFile, 1, nullptr);
  api->RegisterFunction(api, "readBytes", FsReadBytes, 1, nullptr);
  api->RegisterFunction(api, "writeFile", FsWriteFile, 2, nullptr);
  api->RegisterFunction(api, "writeBytes", FsWriteBytes, 2, nullptr);
  api->RegisterFunction(api, "appendFile", FsAppendFile, 2, nullptr);
  api->RegisterFunction(api, "exists", FsExists, 1, nullptr);
  api->RegisterFunction(api, "removeFile", FsRemove, 1, nullptr);
  api->RegisterFunction(api, "removeTree", FsRemoveTree, 1, nullptr);
  api->RegisterFunction(api, "rename", FsRename, 2, nullptr);
  // copyFile(src, dst, preserveMeta=false) -- keyword-arg enabled
  {
    static const char *copyNames[] = {"src", "dst", "preserveMeta"};
    api->RegisterFunction(api, "copyFile", FsCopy, 3, copyNames);
  }
  // copyTree(src, dst, followLinks=false) -- keyword-arg enabled
  {
    static const char *treeNames[] = {"src", "dst", "followLinks"};
    api->RegisterFunction(api, "copyTree", FsCopyTree, 3, treeNames);
  }
  // mkDir(path, recursive=false, existOk=false, mode=0o755) -- keyword-arg enabled
  {
    static const char *names[] = {"path", "recursive", "existOk", "mode"};
    api->RegisterFunction(api, "mkDir", FsMkdir, 4, names);
  }
  api->RegisterFunction(api, "removeDir", FsRmdir, 1, nullptr);
  api->RegisterFunction(api, "listDir", FsListdir, 1, nullptr);
  api->RegisterFunction(api, "scanDir", FsScanDir, 1, nullptr);
  api->RegisterFunction(api, "walk", FsWalk, 1, nullptr);
  api->RegisterFunction(api, "isDir", FsIsdir, 1, nullptr);
  api->RegisterFunction(api, "isFile", FsIsfile, 1, nullptr);
  api->RegisterFunction(api, "isLink", FsIslink, 1, nullptr);
  api->RegisterFunction(api, "isWritable", FsIsWritable, 1, nullptr);
  api->RegisterFunction(api, "size", FsSize, 1, nullptr);
  api->RegisterFunction(api, "stat", FsStat, 1, nullptr);
  api->RegisterFunction(api, "watch", FsWatch, 1, nullptr);
  api->RegisterFunction(api, "waitChange", FsWaitChange, 2, nullptr);
  api->RegisterFunction(api, "unwatch", FsUnwatch, 1, nullptr);
  api->RegisterFunction(api, "realpath", FsRealpath, 1, nullptr);
  api->RegisterFunction(api, "chmod", FsChmod, 2, nullptr);
  api->RegisterFunction(api, "touch", FsTouch, 1, nullptr);

  return 0;
}