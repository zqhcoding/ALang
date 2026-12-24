#include "fs_adapter.h"
#include "fs_context.h"
#include "fs_watch.h"
#include "lang_module.h"
#include "blocking_queue.h"
static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  LangFunctionReg reg = LANG_FUNC("", func, data, argCount, argNames);
  if (api->NewFunction(api, &reg, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}
static const char *const kFsCopyArgNames[] = {"src", "dst", "preserveMeta"};
static const char *const kFsCopyTreeArgNames[] = {"src", "dst", "followLinks"};
static const char *const kFsMkdirArgNames[] = {"path", "recursive", "existOk", "mode"};
static const LangFunctionReg kFsFunctions[] = {
  LANG_FUNC("open", FsOpen, nullptr, 2, nullptr),
  LANG_FUNC("readFile", FsReadFile, nullptr, 1, nullptr),
  LANG_FUNC("readBytes", FsReadBytes, nullptr, 1, nullptr),
  LANG_FUNC("writeFile", FsWriteFile, nullptr, 2, nullptr),
  LANG_FUNC("writeBytes", FsWriteBytes, nullptr, 2, nullptr),
  LANG_FUNC("appendFile", FsAppendFile, nullptr, 2, nullptr),
  LANG_FUNC("exists", FsExists, nullptr, 1, nullptr),
  LANG_FUNC("removeFile", FsRemove, nullptr, 1, nullptr),
  LANG_FUNC("removeTree", FsRemoveTree, nullptr, 1, nullptr),
  LANG_FUNC("rename", FsRename, nullptr, 2, nullptr),
  // copyFile(src, dst, preserveMeta=false) -- keyword-arg enabled
  LANG_FUNC("copyFile", FsCopy, nullptr, 3, kFsCopyArgNames),
  // copyTree(src, dst, followLinks=false) -- keyword-arg enabled
  LANG_FUNC("copyTree", FsCopyTree, nullptr, 3, kFsCopyTreeArgNames),
  // mkDir(path, recursive=false, existOk=false, mode=0o755) -- keyword-arg enabled
  LANG_FUNC("mkDir", FsMkdir, nullptr, 4, kFsMkdirArgNames),
  LANG_FUNC("removeDir", FsRmdir, nullptr, 1, nullptr),
  LANG_FUNC("listDir", FsListdir, nullptr, 1, nullptr),
  LANG_FUNC("scanDir", FsScanDir, nullptr, 1, nullptr),
  LANG_FUNC("walk", FsWalk, nullptr, 1, nullptr),
  LANG_FUNC("isDir", FsIsdir, nullptr, 1, nullptr),
  LANG_FUNC("isFile", FsIsfile, nullptr, 1, nullptr),
  LANG_FUNC("isLink", FsIslink, nullptr, 1, nullptr),
  LANG_FUNC("isWritable", FsIsWritable, nullptr, 1, nullptr),
  LANG_FUNC("size", FsSize, nullptr, 1, nullptr),
  LANG_FUNC("stat", FsStat, nullptr, 1, nullptr),
  LANG_FUNC("watch", FsWatch, nullptr, 1, nullptr),
  LANG_FUNC("waitChange", FsWaitChange, nullptr, 2, nullptr),
  LANG_FUNC("unwatch", FsUnwatch, nullptr, 1, nullptr),
  LANG_FUNC("realpath", FsRealpath, nullptr, 1, nullptr),
  LANG_FUNC("chmod", FsChmod, nullptr, 2, nullptr),
  LANG_FUNC("touch", FsTouch, nullptr, 1, nullptr),
  LANG_FUNC_END,
};
static int ModuleInit(LangModuleApi *api) {
  // The file-change watcher threads check shutdown through this probe (the
  // module API's IsVmShuttingDown with this api captured) before touching VM
  // state during teardown.
  fswatch::SetShutdownProbe(api->vm->IsVmShuttingDown, api);
  // Register the native wait-point hooks on this module copy of the work
  // queue: the saturation fallback runs work items inline on the
  // submitting executor, and those blocking syscalls must be registered
  // quiescent for the GC safepoint quorum (no-op on pool worker threads).
  if (api->vm->BeginNativeWait != nullptr && api->vm->EndNativeWait != nullptr) {
    BlockingWorkQueue::Instance().SetWaitPointHooks(
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->vm->BeginNativeWait(api);
      },
      [](void *a) {
        auto *api = static_cast<LangModuleApi *>(a);
        api->vm->EndNativeWait(api);
      },
      api);
  }
  // Sweep async-dispatch contexts orphaned by the completion-vs-exit race at
  // VM shutdown (ReleaseAll).
  api->Set(api, api->Module(api), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, FsAsyncShutdownSweep, nullptr, 0, nullptr), LANG_SET_PUT);
  if (LANG_REGISTER_FUNCTIONS(api, kFsFunctions)) {
    return 1;
  }
  return 0;
}
LANG_MODULE_ENTRY(ModuleInit);
