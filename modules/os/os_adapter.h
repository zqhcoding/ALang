#ifndef __OS_ADAPTER_H__
#define __OS_ADAPTER_H__

#include "lang_module.h"

#include <string>
#include <vector>

LangSlot OsGetenv(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsSetenv(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsUnsetenv(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsSystem(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsPopen(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsSpawn(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsSpawnProcess(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Shared spawn argv walk: returns false after throwing TypeError for a
// non-list, non-string-element, or embedded-NUL argv. `what` names the
// entry point in the error text ("spawn" or "spawnProcess"). `allowEmpty`
// marks the exe-prepended contract (spawnProcess) where the empty list is
// the no-argument call; legacy os.spawn's list is the full argv and must
// be non-empty.
bool BuildSpawnArgv(LangModuleApi *api, const LangSlot *args, int argc, std::vector<std::string> &argv,
                    const char *what, bool allowEmpty);

// Windows spawn implementation (os_adapter_win.cc); POSIX OsSpawn dispatches
// here so the primitive's surface stays single-entry.
LangSlot OsSpawnWin(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Spawn handle method entry points (object methods on the spawn pipe
// handle); declared so the resume_free contract suite can drive the resume
// branches directly.
LangSlot OsSpawnWrite(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsSpawnWait(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Shared async-context park release callback (LangParkOpts::cleanup) handed
// by both spawn arms (declared so the Windows TU can reference it).
void OsCoroContextCleanup(LangModuleApi *api, const LangParkInfo *info);
LangSlot OsPopenBytes(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsGetcwd(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsChdir(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsTmpDir(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsMkTmpDir(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsMkTmpFile(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsUname(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsPid(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsPpid(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsGetTermSize(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsIsatty(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsConsoleOwned(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsUid(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsGid(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsChmod(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsKill(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsSleep(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsHostname(LangModuleApi *api, void *data, const LangSlot *args, int argc);
LangSlot OsOpenUrl(LangModuleApi *api, void *data, const LangSlot *args, int argc);

#ifdef _WIN32
#include <windows.h>

// Windows openUrl implementation (os_adapter_win.cc): ShellExecuteW with the
// "open" verb. The shared entry point validates the URL before dispatching.
LangSlot OsOpenUrlWin(LangModuleApi *api, void *data, const LangSlot *args, int argc);

// Kill-on-close job around one child process (os_adapter.cc): every managed
// spawn on Windows runs inside one, so the whole descendant tree dies when
// the handle closes or the job is terminated.
HANDLE OsWinCreateKillOnCloseJob(HANDLE process);
#endif

#endif  // __OS_ADAPTER_H__
