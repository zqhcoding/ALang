#include "sys_adapter.h"

#include <cstdlib>
#include <string>
#include <cstdlib>
#ifndef _WIN32
#include <unistd.h>
#include <sys/utsname.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#else
#include <windows.h>
#endif

LangSlot SysSetTrace(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    // SPEC sec.12.3.12: TypeError when the argument is not a function (a
    // generic RuntimeError is not catchable as `catch e : TypeError`).
    api->ThrowTypedError(api, "TypeError", "sys.setTrace expects a function argument");
    return api->MakeVoid();
  }
  api->SetTraceHook(api, args[0]);
  return api->MakeVoid();
}

LangSlot SysClearTrace(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot voidSlot = api->MakeVoid();
  api->SetTraceHook(api, voidSlot);
  return api->MakeVoid();
}

LangSlot SysFrame(LangModuleApi *api, LangSlot *args, int argc) {
  // SPEC sec.12.3.12: depth must be an int when provided (TypeError), a
  // depth past the bottom clamps to the bottom frame, and depth < 0 returns
  // void.
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID && args[0].type != LANG_SLOT_INT) {
    api->ThrowTypedError(api, "TypeError", "sys.frame: depth must be an int");
    return api->MakeVoid();
  }
  int skip = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    skip = static_cast<int>(args[0].value.intVal);
  }
  if (skip < 0) {
    // SPEC sec.12.3.12: depth < 0 -> void.
    return api->MakeVoid();
  }
  int totalDepth = api->GetFrameDepth(api);
  if (totalDepth <= 0) {
    return api->MakeVoid();
  }
  int frameIndex = totalDepth - 1 - skip;
  if (frameIndex < 0) {
    frameIndex = 0;
  }
  return api->GetFrameInfo(api, frameIndex);
}

LangSlot SysExit(LangModuleApi *api, LangSlot *args, int argc) {
  // SPEC: throws SystemExit carrying .code; uncaught -> process exits with code
  int code = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    code = static_cast<int>(args[0].value.intVal);
  }
  LangSlot codeVal = api->MakeInt(code);
  const char *names[] = {"code"};
  api->ThrowTypedErrorEx(api, "SystemExit", "sys.exit", names, &codeVal, 1);
  return api->MakeVoid();  // unreachable
}

// sys.coroId() - current coroutine id for log correlation (0 outside a
// coroutine). Backed by the VM via the module API tail (GetCoroutineId).
LangSlot SysCoroId(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  if (api->GetCoroutineId == nullptr) {
    return api->MakeInt(0);
  }
  return api->MakeInt(static_cast<long long>(api->GetCoroutineId()));
}

// sys.tid() - per-process-stable thread id for log correlation.
LangSlot SysTid(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  if (api->GetThreadId == nullptr) {
    return api->MakeInt(0);
  }
  return api->MakeInt(static_cast<long long>(api->GetThreadId()));
}

// sys.modules() — list of loaded module names
LangSlot SysModules(LangModuleApi *api, LangSlot *args, int argc) {
  if (api->GetLoadedModules != nullptr) {
    return api->GetLoadedModules(api);
  }
  return api->MakeList(api);
}

// sys.executable — interpreter binary path
LangSlot SysExecutable(LangModuleApi *api, LangSlot *args, int argc) {
  char buf[4096];
#ifdef _WIN32
  DWORD len = GetModuleFileNameA(nullptr, buf, sizeof(buf));
  if (len > 0) {
    return api->MakeString(buf);
  }
#elif defined(__APPLE__)
  uint32_t size = sizeof(buf);
  if (_NSGetExecutablePath(buf, &size) == 0) {
    return api->MakeString(buf);
  }
#else
  ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (len > 0) {
    buf[len] = '\0';
    return api->MakeString(buf);
  }
#endif
  return api->MakeString("");
}

// sys.path - module search path list (AL_PATH + exe-relative lib dirs)
LangSlot SysPath(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot list = api->MakeList(api);
  // AL_PATH entries (colon-separated on POSIX, semicolon on Windows)
  const char *alangPath = std::getenv("AL_PATH");
  if (alangPath != nullptr) {
    std::string paths(alangPath);
    size_t start = 0;
    while (start <= paths.size()) {
      size_t end = paths.find_first_of(
#ifdef _WIN32
        ";"
#else
        ":"
#endif
        ,
        start);
      std::string entry = (end == std::string::npos) ? paths.substr(start) : paths.substr(start, end - start);
      if (!entry.empty()) {
        api->ListAppend(api, &list, api->MakeString(entry.c_str()));
      }
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
  }
  // Default: executable-relative lib directory when no AL_PATH is set
  if (list.type == LANG_SLOT_OBJECT) {
    LangSlot exe = SysExecutable(api, nullptr, 0);
    if (exe.type == LANG_SLOT_STRING && exe.value.strVal != nullptr) {
      std::string exeDir = std::string(exe.value.strVal);
      // Find the last path separator (/ on POSIX, \ on Windows, or /)
      size_t slash = exeDir.find_last_of("/\\");
      if (slash != std::string::npos) {
        exeDir = exeDir.substr(0, slash) + "/../lib";
        api->ListAppend(api, &list, api->MakeString(exeDir.c_str()));
      }
    }
  }
  return list;
}