#include "fs_adapter.h"
#include "fs_context.h"
#include "fs_watch.h"
#include "lang_module.h"
#include "blocking_queue.h"

static const char *const kFsCopyArgNames[] = {"src", "dst", "preserveMeta"};
static const char *const kFsCopyTreeArgNames[] = {"src", "dst", "followLinks"};
static const char *const kFsMkdirArgNames[] = {"path", "recursive", "existOk", "mode"};
static const LangFunctionReg kFsFunctions[] = {
  {"open", FsOpen, 2, nullptr},
  {"readFile", FsReadFile, 1, nullptr},
  {"readBytes", FsReadBytes, 1, nullptr},
  {"writeFile", FsWriteFile, 2, nullptr},
  {"writeBytes", FsWriteBytes, 2, nullptr},
  {"appendFile", FsAppendFile, 2, nullptr},
  {"exists", FsExists, 1, nullptr},
  {"removeFile", FsRemove, 1, nullptr},
  {"removeTree", FsRemoveTree, 1, nullptr},
  {"rename", FsRename, 2, nullptr},
  // copyFile(src, dst, preserveMeta=false) -- keyword-arg enabled
  {"copyFile", FsCopy, 3, kFsCopyArgNames},
  // copyTree(src, dst, followLinks=false) -- keyword-arg enabled
  {"copyTree", FsCopyTree, 3, kFsCopyTreeArgNames},
  // mkDir(path, recursive=false, existOk=false, mode=0o755) -- keyword-arg enabled
  {"mkDir", FsMkdir, 4, kFsMkdirArgNames},
  {"removeDir", FsRmdir, 1, nullptr},
  {"listDir", FsListdir, 1, nullptr},
  {"scanDir", FsScanDir, 1, nullptr},
  {"walk", FsWalk, 1, nullptr},
  {"isDir", FsIsdir, 1, nullptr},
  {"isFile", FsIsfile, 1, nullptr},
  {"isLink", FsIslink, 1, nullptr},
  {"isWritable", FsIsWritable, 1, nullptr},
  {"size", FsSize, 1, nullptr},
  {"stat", FsStat, 1, nullptr},
  {"watch", FsWatch, 1, nullptr},
  {"waitChange", FsWaitChange, 2, nullptr},
  {"unwatch", FsUnwatch, 1, nullptr},
  {"realpath", FsRealpath, 1, nullptr},
  {"chmod", FsChmod, 2, nullptr},
  {"touch", FsTouch, 1, nullptr},
  {nullptr, nullptr, 0, nullptr},
};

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
  if (api->Vm(api)->BeginNativeWait != nullptr && api->Vm(api)->EndNativeWait != nullptr) {
    BlockingWorkQueue::Instance().SetWaitPointHooks(
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->Vm(api)->BeginNativeWait(api);
      },
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->Vm(api)->EndNativeWait(api);
      },
      api);
  }

  // Sweep async-dispatch contexts orphaned by the completion-vs-exit race at
  // VM shutdown (ReleaseAll).
  api->RegisterObjectMethod(api, api->Module(api), "__finalize", FsAsyncShutdownSweep, 0, nullptr);

  api->RegisterFunctions(api, kFsFunctions);

  return 0;
}