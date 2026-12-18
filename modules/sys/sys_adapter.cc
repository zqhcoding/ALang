#include "sys_adapter.h"

#include <cstdint>
#include <cstdlib>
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

// RaiseError wrappers: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}

static void RaiseErrEx(LangModuleApi *api, const char *typeName, const char *msg, const char *const *attrNames,
                       const LangSlot *attrValues, int attrCount) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  info.attrNames = attrNames;
  info.attrValues = attrValues;
  info.attrCount = attrCount;
  api->RaiseError(api, &info);
}

// NUL-terminated literal or buffer to a length-carried string slot.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, strlen(s)); }

LangSlot SysSetTrace(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_FUNCTION) {
    // TypeError when the argument is not a function (a
    // generic RuntimeError is not catchable as `catch e : TypeError`).
    RaiseErr(api, "TypeError", "sys.setTrace expects a function argument");
    return api->MakeVoid(api);
  }
  api->Debug(api)->SetTraceHook(api, args[0]);
  return api->MakeVoid(api);
}

LangSlot SysClearTrace(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot voidSlot = api->MakeVoid(api);
  api->Debug(api)->SetTraceHook(api, voidSlot);
  return api->MakeVoid(api);
}

LangSlot SysFrame(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // depth must be an int when provided (TypeError), a
  // depth past the bottom clamps to the bottom frame, and depth < 0 returns
  // void.
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID && args[0].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "sys.frame: depth must be an int");
    return api->MakeVoid(api);
  }
  int skip = 0;
  if (argc >= 1 && args[0].type == LANG_SLOT_INT) {
    // Narrow in the int64 domain first: a 64-bit depth spelling that
    // truncates through int would wrap 2^31 to a negative depth (void) and
    // 2^32 to zero (the top frame) instead of the documented clamp to the
    // bottom frame.
    long long depth = static_cast<long long>(args[0].value.intVal);
    if (depth < 0) {
      // depth < 0 -> void.
      return api->MakeVoid(api);
    }
    if (depth > INT32_MAX) {
      depth = INT32_MAX;  // clamps to the bottom frame below
    }
    skip = static_cast<int>(depth);
  }
  int totalDepth = api->Debug(api)->GetFrameDepth(api);
  if (totalDepth <= 0) {
    return api->MakeVoid(api);
  }
  int frameIndex = totalDepth - 1 - skip;
  if (frameIndex < 0) {
    frameIndex = 0;
  }
  return api->Debug(api)->GetFrameInfo(api, frameIndex);
}

LangSlot SysExit(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  // throws SystemExit carrying .code; uncaught -> process exits with code.
  // Strict int like the exit() builtin: a float code (2.0) silently
  // becoming 0 turns a deliberate failure exit into a success.
  int code = 0;
  if (argc >= 1 && args[0].type != LANG_SLOT_VOID) {
    if (args[0].type != LANG_SLOT_INT) {
      RaiseErr(api, "TypeError", "sys.exit expects an int exit code (void keeps the default 0)");
      return api->MakeVoid(api);
    }
    code = static_cast<int>(args[0].value.intVal);
  }
  LangSlot codeVal = api->MakeInt(api, code);
  const char *names[] = {"code"};
  RaiseErrEx(api, "SystemExit", "sys.exit", names, &codeVal, 1);
  return api->MakeVoid(api);  // unreachable
}

// sys.coroId() - current coroutine id for log correlation (0 outside a
// coroutine). Backed by the VM via the module API tail (GetCoroutineId).
LangSlot SysCoroId(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  if (api->Vm(api)->GetCoroutineId == nullptr) {
    return api->MakeInt(api, 0);
  }
  return api->MakeInt(api, static_cast<long long>(api->Vm(api)->GetCoroutineId(api)));
}

// sys.tid() - per-process-stable thread id for log correlation.
LangSlot SysTid(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  if (api->Vm(api)->GetThreadId == nullptr) {
    return api->MakeInt(api, 0);
  }
  return api->MakeInt(api, static_cast<long long>(api->Vm(api)->GetThreadId(api)));
}

// sys.modules() — list of loaded module names
// sys.processMemory(pid) - live memory footprint of a process, in KB.
// Linux reads /proc/<pid>/status (VmRSS/VmData/VmSize); macOS queries
// proc_pidinfo (resident size only); Windows uses GetProcessMemoryInfo
// (working set only). Returns {rssKb, dataKb, sizeKb}; dataKb/sizeKb are 0
// where the platform does not expose them. Throws OSError when the process
// cannot be queried (missing pid, permission).
LangSlot SysProcessMemory(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_INT) {
    RaiseErr(api, "TypeError", "processMemory expects an integer pid");
    return api->MakeVoid(api);
  }
  // The kernel takes a 32-bit pid; macOS proc_pidinfo narrows through int.
  // Narrowing in the int64 domain first would turn 2^32+5 into pid 5 and
  // query the WRONG process, so out-of-range spellings are refused outright.
  if (args[0].value.intVal > 2147483647LL) {
    RaiseErr(api, "TypeError", "processMemory: pid out of range (the kernel takes a 32-bit process id)");
    return api->MakeVoid(api);
  }
  const long pid = static_cast<long>(args[0].value.intVal);
  if (pid <= 0) {
    RaiseErr(api, "TypeError", "processMemory: pid must be positive");
    return api->MakeVoid(api);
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
    RaiseErr(api, "OSError", errMsg.c_str());
    return api->MakeVoid(api);
  }

  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, dict, MkStr(api, "rssKb"), api->MakeInt(api, rssKb), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "dataKb"), api->MakeInt(api, dataKb), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "sizeKb"), api->MakeInt(api, sizeKb), LANG_SET_PUT);
  return dict;
}

LangSlot SysModules(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (api->Vm(api)->GetLoadedModules != nullptr) {
    return api->Vm(api)->GetLoadedModules(api);
  }
  return api->NewContainer(api, LANG_CONTAINER_LIST);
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
LangSlot SysExecutable(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  (void)args;
  (void)argc;
  return MkStr(api, SysExecutablePath().c_str());
}

// sys.path - module search path list. Mirrors the import resolver's real
// search order: the canonical entry directory of the running script first,
// then AL_MODULE_PATH entries (colon-separated on POSIX, semicolon on
// Windows), then the interpreter-relative lib directory, then the POSIX
// system module directory. The loader owns the authoritative order; keep
// this listing in sync with it.
LangSlot SysPath(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  LangSlot list = api->NewContainer(api, LANG_CONTAINER_LIST);
  // Entry directory: the primary search root (replaces cwd so import
  // resolution does not depend on where the program is launched from).
  LangSlot entryDir = api->Vm(api)->GetEntryDirectory(api);
  if (entryDir.type == LANG_SLOT_STRING && entryDir.strLen > 0) {
    api->Set(api, list, api->MakeVoid(api), entryDir, LANG_SET_APPEND);
  }
  // AL_MODULE_PATH entries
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
        api->Set(api, list, api->MakeVoid(api), api->MakeString(api, entry.data(), entry.size()), LANG_SET_APPEND);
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
      api->Set(api, list, api->MakeVoid(api), api->MakeString(api, exeDir.data(), exeDir.size()), LANG_SET_APPEND);
    }
  }
  // POSIX system module directory (the loader appends it unconditionally)
  api->Set(api, list, api->MakeVoid(api), MkStr(api, "/usr/lib/alang"), LANG_SET_APPEND);
  return list;
}