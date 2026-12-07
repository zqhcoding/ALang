#ifndef __OS_ADAPTER_H__
#define __OS_ADAPTER_H__

#include "lang_module.h"

#include <string>
#include <vector>

LangSlot OsGetenv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsSetenv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsUnsetenv(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsSystem(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsPopen(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsSpawn(LangModuleApi *api, LangSlot *args, int argc);

// Shared spawn argv walk (ListIter contract): returns false after throwing
// TypeError for a non-list, empty, or non-string-element argv.
bool BuildSpawnArgv(LangModuleApi *api, LangSlot *args, int argc, std::vector<std::string> &argv);

// Windows spawn implementation (os_adapter_win.cc); POSIX OsSpawn dispatches
// here so the primitive's surface stays single-entry.
LangSlot OsSpawnWin(LangModuleApi *api, LangSlot *args, int argc);

// Spawn handle method entry points (object methods on the spawn pipe
// handle); declared so the resume_free contract suite can drive the resume
// branches directly.
LangSlot OsSpawnWrite(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsSpawnWait(LangModuleApi *api, LangSlot *args, int argc);

// Shared async-context cleanup handed to CoroBlockWithCleanup by both
// spawn arms (declared so the Windows TU can reference it).
void OsCoroContextCleanup(void *ctx);
LangSlot OsPopenBytes(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsGetcwd(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsChdir(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsTmpDir(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsMkTmpDir(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsMkTmpFile(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsUname(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsPid(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsPpid(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsGetTermSize(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsIsatty(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsConsoleOwned(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsUid(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsGid(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsChmod(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsKill(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsSleep(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsHostname(LangModuleApi *api, LangSlot *args, int argc);
LangSlot OsOpenUrl(LangModuleApi *api, LangSlot *args, int argc);

#ifdef _WIN32
// Windows openUrl implementation (os_adapter_win.cc): ShellExecuteW with the
// "open" verb. The shared entry point validates the URL before dispatching.
LangSlot OsOpenUrlWin(LangModuleApi *api, LangSlot *args, int argc);
#endif

#endif  // __OS_ADAPTER_H__
