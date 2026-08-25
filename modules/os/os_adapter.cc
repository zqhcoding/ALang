#include "os_adapter.h"
#include "os_context.h"
#include "blocking_queue.h"
#include "coro_completion.h"
#include "utf8_util.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <mutex>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#define getcwd _getcwd
#define chdir _chdir
#else
#include <unistd.h>
#include <sys/utsname.h>
#include <sys/ioctl.h>
#endif

// Per-call cleanup passed to CoroBlockWithCleanup. VM shutdown invokes this
// for HeapFrames abandoned in CORO_WAITING state, freeing the OsAsyncContext
// that would otherwise leak at process exit.
static void OsCoroContextCleanup(void *ctx) { OsAsyncContextFree(static_cast<OsAsyncContext *>(ctx)); }

#ifdef _WIN32
// Console input mode is shared kernel state across every process attached to
// the console: any child we spawn (_popen / system -> cmd.exe, powershell.exe,
// ...) rewrites it during its own startup, which silently breaks the parent's
// raw-mode input for the rest of the session - the parent's "raw mode on"
// bookkeeping cannot see external writers. Save the mode before spawning and
// restore it once the child exits so every spawn self-heals. The mutex is held
// for the guard's whole lifetime: two overlapping children would otherwise
// each save an already-clobbered mode and resurrect it on exit.
static std::mutex g_spawnConsoleMutex;

class ConsoleModeGuard {
 public:
  ConsoleModeGuard() : lock_(g_spawnConsoleMutex) {
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode)) {
      // Piped/redirected stdin: the real console (if any) is reachable via
      // CONIN$. Detached processes / services have no console - skip.
      h = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                      OPEN_EXISTING, 0, nullptr);
      opened_ = h != INVALID_HANDLE_VALUE;
    }
    if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode)) {
      handle_ = h;
      saved_ = mode;
      armed_ = true;
    }
  }
  ~ConsoleModeGuard() {
    if (armed_) {
      SetConsoleMode(handle_, saved_);
    }
    if (opened_) {
      CloseHandle(handle_);
    }
  }
  ConsoleModeGuard(const ConsoleModeGuard &) = delete;
  ConsoleModeGuard &operator=(const ConsoleModeGuard &) = delete;

 private:
  std::lock_guard<std::mutex> lock_;  // declared first => destroyed last (unlock after restore)
  HANDLE handle_ = INVALID_HANDLE_VALUE;
  DWORD saved_ = 0;
  bool armed_ = false;
  bool opened_ = false;
};
#endif

LangSlot OsGetenv(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeString("");
  }
  const char *val = getenv(args[0].value.strVal);
  if (val == nullptr) {
    return api->MakeString("");
  }
  return api->MakeString(val);
}

LangSlot OsSetenv(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
#ifdef _WIN32
  return api->MakeBool(_putenv_s(args[0].value.strVal, args[1].value.strVal) == 0);
#else
  return api->MakeBool(setenv(args[0].value.strVal, args[1].value.strVal, 1) == 0);
#endif
}

LangSlot OsUnsetenv(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
#ifdef _WIN32
  return api->MakeBool(_putenv_s(args[0].value.strVal, "") == 0);
#else
  return api->MakeBool(unsetenv(args[0].value.strVal) == 0);
#endif
}

LangSlot OsSystem(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: extract result and return
  if (api->resumeContext != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->resumeContext;
    LangSlot result = api->MakeInt(ctx->resultInt);
    if (ctx->errorMsg != nullptr) {
      api->ThrowError(api, ctx->errorMsg);
    }
    OsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeInt(-1);
  }

  // Not in coroutine context - synchronous fallback
  if (api->heapFrame == nullptr) {
    int result;
#ifdef _WIN32
    ConsoleModeGuard consoleModeGuard;
#endif
    result = system(args[0].value.strVal);
    return api->MakeInt(static_cast<long>(result));
  }

  // First call: create context, dispatch to background thread, yield
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->cmd = strdup(args[0].value.strVal);
  ctx->resultInt = -1;

  CoroCompletionHub::Instance().Initialize(api);

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
#ifdef _WIN32
        ConsoleModeGuard consoleModeGuard;
#endif
        oc->resultInt = static_cast<long>(system(oc->cmd));
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            api->CoroUnblock(api, oc->langCoro, oc);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, ctx, OsCoroContextCleanup);
  return api->MakeInt(-1);
}

LangSlot OsPopen(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: extract result string and return (strict UTF-8 validated)
  if (api->resumeContext != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->resumeContext;
    if (ctx->errorMsg != nullptr) {
      api->ThrowError(api, ctx->errorMsg);
      OsAsyncContextFree(ctx);
      return api->MakeString("");
    }
    LangSlot result;
    if (ctx->resultStr != nullptr) {
      if (!lang::common::IsValidUtf8(ctx->resultStr, static_cast<size_t>(ctx->resultStrLen))) {
        OsAsyncContextFree(ctx);
        api->ThrowError(api, "popen: command output contains invalid UTF-8 bytes");
        return api->MakeString("");
      }
      result = api->MakeString(ctx->resultStr);
    } else {
      result = api->MakeString("");
    }
    OsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeString("");
  }

  // Not in coroutine context - synchronous fallback
  if (api->heapFrame == nullptr) {
#ifdef _WIN32
    ConsoleModeGuard consoleModeGuard;
#endif
    FILE *fp = popen(args[0].value.strVal, args[1].value.strVal);
    if (fp == nullptr) {
      return api->MakeString("");
    }
    std::string output;
    char buf[4096];
    while (fgets(buf, sizeof(buf), fp) != nullptr) {
      output += buf;
    }
    pclose(fp);
    if (!lang::common::IsValidUtf8(output.data(), output.size())) {
      api->ThrowError(api, "popen: command output contains invalid UTF-8 bytes");
      return api->MakeString("");
    }
    return api->MakeString(output.c_str());
  }

  // First call: create context, dispatch to background thread, yield
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->cmd = strdup(args[0].value.strVal);
  ctx->mode = strdup(args[1].value.strVal);
  ctx->resultStr = nullptr;
  ctx->resultStrLen = 0;

  CoroCompletionHub::Instance().Initialize(api);

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
#ifdef _WIN32
        ConsoleModeGuard consoleModeGuard;
#endif
        FILE *fp = popen(oc->cmd, oc->mode);
        if (fp == nullptr) {
          oc->errorMsg = strdup("popen failed");
          return;
        }
        std::string output;
        char buf[4096];
        while (fgets(buf, sizeof(buf), fp) != nullptr) {
          output += buf;
        }
        oc->resultInt = static_cast<long>(pclose(fp));
        oc->resultStrLen = static_cast<int>(output.size());
        oc->resultStr = (char *)malloc(output.size() + 1);
        memcpy(oc->resultStr, output.c_str(), output.size());
        oc->resultStr[output.size()] = '\0';
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            api->CoroUnblock(api, oc->langCoro, oc);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, ctx, OsCoroContextCleanup);
  return api->MakeString("");
}

LangSlot OsPopenBytes(LangModuleApi *api, LangSlot *args, int argc) {
  // Resume: extract raw bytes and return (no decode)
  if (api->resumeContext != nullptr) {
    OsAsyncContext *ctx = (OsAsyncContext *)api->resumeContext;
    if (ctx->errorMsg != nullptr) {
      api->ThrowError(api, ctx->errorMsg);
      OsAsyncContextFree(ctx);
      return api->MakeBytes(api, "", 0);
    }
    LangSlot result;
    if (ctx->resultStr != nullptr) {
      result = api->MakeBytes(api, ctx->resultStr, static_cast<size_t>(ctx->resultStrLen));
    } else {
      result = api->MakeBytes(api, "", 0);
    }
    OsAsyncContextFree(ctx);
    return result;
  }

  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    return api->MakeBytes(api, "", 0);
  }

  // Not in coroutine context - synchronous fallback
  if (api->heapFrame == nullptr) {
#ifdef _WIN32
    ConsoleModeGuard consoleModeGuard;
#endif
    FILE *fp = popen(args[0].value.strVal, args[1].value.strVal);
    if (fp == nullptr) {
      return api->MakeBytes(api, "", 0);
    }
    std::string output;
    char buf[4096];
    while (fgets(buf, sizeof(buf), fp) != nullptr) {
      output += buf;
    }
    pclose(fp);
    return api->MakeBytes(api, output.data(), output.size());
  }

  // First call: create context, dispatch to background thread, yield
  OsAsyncContext *ctx = OsAsyncContextNew();
  ctx->langCoro = api->heapFrame;
  ctx->langApi = api;
  ctx->cmd = strdup(args[0].value.strVal);
  ctx->mode = strdup(args[1].value.strVal);
  ctx->resultStr = nullptr;
  ctx->resultStrLen = 0;

  CoroCompletionHub::Instance().Initialize(api);

  BlockingWorkQueue::Instance().Submit({
    .func =
      [](void *c) {
        auto *oc = (OsAsyncContext *)c;
#ifdef _WIN32
        ConsoleModeGuard consoleModeGuard;
#endif
        FILE *fp = popen(oc->cmd, oc->mode);
        if (fp == nullptr) {
          oc->errorMsg = strdup("popen failed");
          return;
        }
        std::string output;
        char buf[4096];
        while (fgets(buf, sizeof(buf), fp) != nullptr) {
          output += buf;
        }
        oc->resultInt = static_cast<long>(pclose(fp));
        oc->resultStrLen = static_cast<int>(output.size());
        oc->resultStr = (char *)malloc(output.size() + 1);
        memcpy(oc->resultStr, output.c_str(), output.size());
        oc->resultStr[output.size()] = '\0';
      },
    .ctx = ctx,
    .onComplete =
      [](void *c) {
        CoroCompletionHub::Instance().PostCompletion(
          [](void *c2) {
            auto *oc = (OsAsyncContext *)c2;
            auto *api = (LangModuleApi *)oc->langApi;
            api->CoroUnblock(api, oc->langCoro, oc);
          },
          c);
      },
  });

  api->CoroBlockWithCleanup(api, ctx, OsCoroContextCleanup);
  return api->MakeString("");
}

LangSlot OsGetcwd(LangModuleApi *api, LangSlot *args, int argc) {
  char buf[4096];
  if (getcwd(buf, sizeof(buf)) == nullptr) {
    return api->MakeString("");
  }
  return api->MakeString(buf);
}

LangSlot OsChdir(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    return api->MakeBool(0);
  }
  return api->MakeBool(chdir(args[0].value.strVal) == 0);
}

LangSlot OsUname(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot dict = api->MakeDict(api);
#ifdef _WIN32
  api->DictPut(api, &dict, api->MakeString("sysname"), api->MakeString("Windows"));
  wchar_t computerName[MAX_COMPUTERNAME_LENGTH + 1];
  DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
  if (GetComputerNameW(computerName, &size)) {
    // Worst case: MAX_COMPUTERNAME_LENGTH (15) wide chars, each expanding to
    // 4 UTF-8 bytes, plus the null terminator WideCharToMultiByte writes. The
    // old 16-byte buffer overflowed for 15-char ASCII hostnames (len includes
    // the null, so buf[len] wrote 1 byte past the end) and for any non-ASCII
    // hostname (UTF-8 expands 2-4x).
    char buf[MAX_COMPUTERNAME_LENGTH * 4 + 1];
    int len = WideCharToMultiByte(CP_UTF8, 0, computerName, -1, buf, static_cast<int>(sizeof(buf)), nullptr, nullptr);
    if (len > 0 && len < static_cast<int>(sizeof(buf))) {
      api->DictPut(api, &dict, api->MakeString("nodename"), api->MakeString(buf));
    } else {
      fprintf(stderr, "[OsUname] WideCharToMultiByte failed or truncated: len=%d bufSize=%d err=%lu\n", len,
              static_cast<int>(sizeof(buf)), static_cast<unsigned long>(GetLastError()));
      api->DictPut(api, &dict, api->MakeString("nodename"), api->MakeString(""));
    }
  } else {
    fprintf(stderr, "[OsUname] GetComputerNameW failed: err=%lu\n", static_cast<unsigned long>(GetLastError()));
    api->DictPut(api, &dict, api->MakeString("nodename"), api->MakeString(""));
  }
  OSVERSIONINFOW osvi;
  ZeroMemory(&osvi, sizeof(osvi));
  osvi.dwOSVersionInfoSize = sizeof(osvi);
#pragma warning(push)
#pragma warning(disable : 4996)
  if (GetVersionExW(&osvi)) {
#pragma warning(pop)
    // Largest formatted value is "4294967295.4294967295" (21 chars) plus the
    // null terminator snprintf writes, so 32 bytes is sufficient.
    char buf[32];
    snprintf(buf, sizeof(buf), "%lu.%lu", osvi.dwMajorVersion, osvi.dwMinorVersion);
    api->DictPut(api, &dict, api->MakeString("release"), api->MakeString(buf));
    snprintf(buf, sizeof(buf), "%lu", osvi.dwBuildNumber);
    api->DictPut(api, &dict, api->MakeString("version"), api->MakeString(buf));
  } else {
    api->DictPut(api, &dict, api->MakeString("release"), api->MakeString(""));
    api->DictPut(api, &dict, api->MakeString("version"), api->MakeString(""));
  }
  SYSTEM_INFO si;
  GetSystemInfo(&si);
  const char *arch = "unknown";
  switch (si.wProcessorArchitecture) {
    case PROCESSOR_ARCHITECTURE_AMD64:
      arch = "x86_64";
      break;
    case PROCESSOR_ARCHITECTURE_INTEL:
      arch = "x86";
      break;
    case PROCESSOR_ARCHITECTURE_ARM64:
      arch = "aarch64";
      break;
    case PROCESSOR_ARCHITECTURE_ARM:
      arch = "arm";
      break;
  }
  api->DictPut(api, &dict, api->MakeString("machine"), api->MakeString(arch));
#else
  struct utsname info;
  if (uname(&info) != 0) {
    return dict;
  }
  api->DictPut(api, &dict, api->MakeString("sysname"), api->MakeString(info.sysname));
  api->DictPut(api, &dict, api->MakeString("nodename"), api->MakeString(info.nodename));
  api->DictPut(api, &dict, api->MakeString("release"), api->MakeString(info.release));
  api->DictPut(api, &dict, api->MakeString("version"), api->MakeString(info.version));
  api->DictPut(api, &dict, api->MakeString("machine"), api->MakeString(info.machine));
#endif
  return dict;
}

LangSlot OsPid(LangModuleApi *api, LangSlot *args, int argc) { return api->MakeInt(static_cast<long>(getpid())); }

LangSlot OsPpid(LangModuleApi *api, LangSlot *args, int argc) {
#ifdef _WIN32
  return api->MakeInt(-1);
#else
  return api->MakeInt(static_cast<long>(getppid()));
#endif
}

LangSlot OsGetTermSize(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot dict = api->MakeDict(api);
#ifdef _WIN32
  CONSOLE_SCREEN_BUFFER_INFO csbi;
  HANDLE hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
  if (hConsole != INVALID_HANDLE_VALUE && GetConsoleScreenBufferInfo(hConsole, &csbi)) {
    api->DictPut(api, &dict, api->MakeString("cols"),
                 api->MakeInt(static_cast<long>(csbi.srWindow.Right - csbi.srWindow.Left + 1)));
    api->DictPut(api, &dict, api->MakeString("rows"),
                 api->MakeInt(static_cast<long>(csbi.srWindow.Bottom - csbi.srWindow.Top + 1)));
  } else {
    api->DictPut(api, &dict, api->MakeString("cols"), api->MakeInt(80));
    api->DictPut(api, &dict, api->MakeString("rows"), api->MakeInt(24));
  }
#else
  struct winsize ws;
  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == -1) {
    api->DictPut(api, &dict, api->MakeString("cols"), api->MakeInt(80));
    api->DictPut(api, &dict, api->MakeString("rows"), api->MakeInt(24));
    return dict;
  }
  api->DictPut(api, &dict, api->MakeString("cols"), api->MakeInt(static_cast<long>(ws.ws_col)));
  api->DictPut(api, &dict, api->MakeString("rows"), api->MakeInt(static_cast<long>(ws.ws_row)));
#endif
  return dict;
}
