#include "sys_adapter.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <cstdlib>
#ifndef _WIN32
#include <unistd.h>
#include <sys/utsname.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <libproc.h>
#endif
#else
#include <windows.h>
#include <psapi.h>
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
// sys.processMemory(pid) - live memory footprint of a process, in KB.
// Linux reads /proc/<pid>/status (VmRSS/VmData/VmSize); macOS queries
// proc_pidinfo (resident size only); Windows uses GetProcessMemoryInfo
// (working set only). Returns {rssKb, dataKb, sizeKb}; dataKb/sizeKb are 0
// where the platform does not expose them. Throws OSError when the process
// cannot be queried (missing pid, permission).
LangSlot SysProcessMemory(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    api->ThrowTypedError(api, "TypeError", "processMemory expects an integer pid");
    return api->MakeVoid();
  }
  const long pid = static_cast<long>(args[0].value.intVal);
  if (pid <= 0) {
    api->ThrowTypedError(api, "TypeError", "processMemory: pid must be positive");
    return api->MakeVoid();
  }

  long rssKb = 0;
  long dataKb = 0;
  long sizeKb = 0;
  bool ok = false;
#if defined(__linux__)
  {
    std::string path = "/proc/" + std::to_string(pid) + "/status";
    std::ifstream in(path.c_str());
    if (!in.is_open()) {
      ok = false;
    } else {
      std::string line;
      while (std::getline(in, line)) {
        long kb = 0;
        if (line.rfind("VmRSS:", 0) == 0) {
          if (std::sscanf(line.c_str(), "VmRSS: %ld kB", &kb) == 1) {
            rssKb = kb;
          }
        } else if (line.rfind("VmData:", 0) == 0) {
          if (std::sscanf(line.c_str(), "VmData: %ld kB", &kb) == 1) {
            dataKb = kb;
          }
        } else if (line.rfind("VmSize:", 0) == 0) {
          if (std::sscanf(line.c_str(), "VmSize: %ld kB", &kb) == 1) {
            sizeKb = kb;
          }
        }
      }
      ok = true;
    }
  }
#elif defined(__APPLE__)
  {
    struct proc_taskinfo ti;
    memset(&ti, 0, sizeof(ti));
    const int ret = proc_pidinfo(static_cast<int>(pid), PROC_PIDTASKINFO, 0, &ti, sizeof(ti));
    if (ret > 0) {
      rssKb = static_cast<long>(ti.pti_resident_size / 1024);
      ok = true;
    }
  }
#else
  {
    HANDLE handle = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, static_cast<DWORD>(pid));
    if (handle != nullptr) {
      PROCESS_MEMORY_COUNTERS counters;
      memset(&counters, 0, sizeof(counters));
      counters.cb = sizeof(counters);
      if (GetProcessMemoryInfo(handle, &counters, sizeof(counters))) {
        rssKb = static_cast<long>(counters.WorkingSetSize / 1024);
        ok = true;
      }
      CloseHandle(handle);
    }
  }
#endif
  if (!ok) {
    const std::string errMsg = "processMemory: cannot query process " + std::to_string(pid);
    api->ThrowTypedError(api, "OSError", errMsg.c_str());
    return api->MakeVoid();
  }

  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("rssKb"), api->MakeInt(rssKb));
  api->DictPut(api, &dict, api->MakeString("dataKb"), api->MakeInt(dataKb));
  api->DictPut(api, &dict, api->MakeString("sizeKb"), api->MakeInt(sizeKb));
  return dict;
}

LangSlot SysModules(LangModuleApi *api, LangSlot *args, int argc) {
  if (api->GetLoadedModules != nullptr) {
    return api->GetLoadedModules(api);
  }
  return api->MakeList(api);
}

// Interpreter binary path as a plain C++ string. Shared by SysExecutable
// (which wraps it in an owned MakeString slot for the caller) and SysPath
// (which only reads it locally) - SysPath must NOT go through MakeString for
// a value it never hands to the VM: an unconverted MakeString slot's strdup
// buffer has no owner and leaks (module-init runs on every import sys).
static std::string SysExecutablePath() {
  char buf[4096];
#ifdef _WIN32
  DWORD len = GetModuleFileNameA(nullptr, buf, sizeof(buf));
  if (len > 0) {
    return std::string(buf);
  }
#elif defined(__APPLE__)
  uint32_t size = sizeof(buf);
  if (_NSGetExecutablePath(buf, &size) == 0) {
    return std::string(buf);
  }
#else
  ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
  if (len > 0) {
    buf[len] = '\0';
    return std::string(buf);
  }
#endif
  return std::string("");
}

// sys.executable - interpreter binary path
LangSlot SysExecutable(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  return api->MakeString(SysExecutablePath().c_str());
}

// sys.isPacked() - true when the interpreter binary carries the self-
// extracting single-file trailer (spec section 25.5): the last 96 bytes of
// the executable start with the "ALANGSFX" magic. The trailer format is
// fixed, so the module can check it independently of the CLI layer.
LangSlot SysIsPacked(LangModuleApi *api, LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  static const char kSfxMagic[8] = {'A', 'L', 'A', 'N', 'G', 'S', 'F', 'X'};
  static const uint32_t kSfxTrailerSize = 96;
  std::string exe = SysExecutablePath();
  if (exe.empty()) {
    return api->MakeBool(0);
  }
  std::ifstream f(exe.c_str(), std::ios::binary);
  if (!f) {
    return api->MakeBool(0);
  }
  f.seekg(-static_cast<std::streamoff>(kSfxTrailerSize), std::ios::end);
  char trailer[96] = {0};
  f.read(trailer, kSfxTrailerSize);
  if (!f || f.gcount() != static_cast<std::streamsize>(kSfxTrailerSize)) {
    return api->MakeBool(0);
  }
  bool packed = std::memcmp(trailer, kSfxMagic, sizeof(kSfxMagic)) == 0;
  return api->MakeBool(packed ? 1 : 0);
}

// sys.path - module search path list (AL_MODULE_PATH + exe-relative lib dirs)
LangSlot SysPath(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot list = api->MakeList(api);
  // AL_MODULE_PATH entries (colon-separated on POSIX, semicolon on Windows)
  const char *alangPath = std::getenv("AL_MODULE_PATH");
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
  // Default: executable-relative lib directory when no AL_MODULE_PATH is set
  if (list.type == LANG_SLOT_OBJECT) {
    std::string exeDir = SysExecutablePath();
    // Find the last path separator (/ on POSIX, \ on Windows, or /)
    size_t slash = exeDir.find_last_of("/\\");
    if (slash != std::string::npos) {
      exeDir = exeDir.substr(0, slash) + "/../lib";
      api->ListAppend(api, &list, api->MakeString(exeDir.c_str()));
    }
  }
  return list;
}