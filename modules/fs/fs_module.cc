#include "fs_adapter.h"
#include "fs_context.h"
#include "fs_watch.h"
#include "lang_module.h"
#include "blocking_queue.h"

static LangSlot ObjSlot(void *obj) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  s.value.objVal = obj;
  return s;
}

static LangSlot NewFn(LangModuleApi *api, LangNativeFunc func, void *data, int argCount, const char *const *argNames) {
  LangSlot out = api->MakeVoid(api);
  if (api->NewFunction(api, func, data, argCount, argNames, &out) != LANG_OK) {
    return api->MakeVoid(api);
  }
  return out;
}

static const char *const kFsCopyArgNames[] = {"src", "dst", "preserveMeta"};
static const char *const kFsCopyTreeArgNames[] = {"src", "dst", "followLinks"};
static const char *const kFsMkdirArgNames[] = {"path", "recursive", "existOk", "mode"};
static const LangFunctionReg kFsFunctions[] = {
  {"open", FsOpen, nullptr, 2, nullptr},
  {"readFile", FsReadFile, nullptr, 1, nullptr},
  {"readBytes", FsReadBytes, nullptr, 1, nullptr},
  {"writeFile", FsWriteFile, nullptr, 2, nullptr},
  {"writeBytes", FsWriteBytes, nullptr, 2, nullptr},
  {"appendFile", FsAppendFile, nullptr, 2, nullptr},
  {"exists", FsExists, nullptr, 1, nullptr},
  {"removeFile", FsRemove, nullptr, 1, nullptr},
  {"removeTree", FsRemoveTree, nullptr, 1, nullptr},
  {"rename", FsRename, nullptr, 2, nullptr},
  // copyFile(src, dst, preserveMeta=false) -- keyword-arg enabled
  {"copyFile", FsCopy, nullptr, 3, kFsCopyArgNames},
  // copyTree(src, dst, followLinks=false) -- keyword-arg enabled
  {"copyTree", FsCopyTree, nullptr, 3, kFsCopyTreeArgNames},
  // mkDir(path, recursive=false, existOk=false, mode=0o755) -- keyword-arg enabled
  {"mkDir", FsMkdir, nullptr, 4, kFsMkdirArgNames},
  {"removeDir", FsRmdir, nullptr, 1, nullptr},
  {"listDir", FsListdir, nullptr, 1, nullptr},
  {"scanDir", FsScanDir, nullptr, 1, nullptr},
  {"walk", FsWalk, nullptr, 1, nullptr},
  {"isDir", FsIsdir, nullptr, 1, nullptr},
  {"isFile", FsIsfile, nullptr, 1, nullptr},
  {"isLink", FsIslink, nullptr, 1, nullptr},
  {"isWritable", FsIsWritable, nullptr, 1, nullptr},
  {"size", FsSize, nullptr, 1, nullptr},
  {"stat", FsStat, nullptr, 1, nullptr},
  {"watch", FsWatch, nullptr, 1, nullptr},
  {"waitChange", FsWaitChange, nullptr, 2, nullptr},
  {"unwatch", FsUnwatch, nullptr, 1, nullptr},
  {"realpath", FsRealpath, nullptr, 1, nullptr},
  {"chmod", FsChmod, nullptr, 2, nullptr},
  {"touch", FsTouch, nullptr, 1, nullptr},
  {nullptr, nullptr, nullptr, 0, nullptr},
};

AL_API int LangModuleInit(LangModuleApi *api) {
  if (api->version != LANG_MODULE_API_VERSION) {
    return -1;
  }

  // Domain-table readiness: this module reads the coroutine table (Park /
  // Wake / CancelWake). A VM built against an older header has a shorter
  // table; refuse to load instead of reading entries it never set.
  if (!LangTableReady(api->Coro(api), sizeof(LangCoroApi))) {
    return 1;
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
  api->Set(api, ObjSlot(api->Module(api)), api->MakeString(api, "__finalize", strlen("__finalize")),
           NewFn(api, FsAsyncShutdownSweep, nullptr, 0, nullptr), LANG_SET_PUT);

  api->RegisterFunctions(api, kFsFunctions);

  return 0;
}