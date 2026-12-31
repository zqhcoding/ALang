#ifndef __PROCESS_OPTIONS_H__
#define __PROCESS_OPTIONS_H__

#include "lang_module.h"

#include <cstring>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <cwchar>
#else
#include <sys/resource.h>
#endif

struct ProcessLaunchOptions {
  bool clearEnv{false};
  bool newProcessGroup{true};
  bool shell{false};
  int timeoutMs{-1};
  std::string cwd;
  std::string stderrFile;
  std::vector<std::pair<std::string, std::string>> env;
};

inline std::string ProcessSlotToText(LangModuleApi *api, const LangSlot &s) {
  switch (s.type) {
    case LANG_SLOT_STRING:
      return std::string(s.value.strVal != nullptr ? s.value.strVal : "", s.strLen != 0 ? s.strLen : 0);
    case LANG_SLOT_INT:
      return std::to_string(s.value.intVal);
    case LANG_SLOT_FLOAT:
      return std::to_string(s.value.floatVal);
    case LANG_SLOT_BOOL:
      return s.value.boolVal ? "true" : "false";
    default:
      return "";
  }
}

inline LangSlot ProcessKeySlot(LangModuleApi *api, const char *key) { return api->MakeString(api, key, strlen(key)); }

inline bool ParseProcessOptions(LangModuleApi *api, const LangSlot &optsSlot, ProcessLaunchOptions *out) {
  if (optsSlot.type == LANG_SLOT_VOID || optsSlot.type == LANG_SLOT_INVALID) {
    return true;
  }
  if (optsSlot.type != LANG_SLOT_OBJECT) {
    LangErrorInfo info{};
    info.structSize = sizeof(LangErrorInfo);
    info.typeName = "TypeError";
    info.msg = "process options must be an object/dict";
    api->RaiseError(api, &info);
    return false;
  }
  LangSlot v = api->Get(api, optsSlot, ProcessKeySlot(api, "clearEnv"), 0);
  if (v.type == LANG_SLOT_BOOL) {
    out->clearEnv = v.value.boolVal != 0;
  }
  v = api->Get(api, optsSlot, ProcessKeySlot(api, "newProcessGroup"), 0);
  if (v.type == LANG_SLOT_BOOL) {
    out->newProcessGroup = v.value.boolVal != 0;
  }
  v = api->Get(api, optsSlot, ProcessKeySlot(api, "shell"), 0);
  if (v.type == LANG_SLOT_BOOL) {
    out->shell = v.value.boolVal != 0;
  }
  v = api->Get(api, optsSlot, ProcessKeySlot(api, "timeoutMs"), 0);
  if (v.type == LANG_SLOT_INT && v.value.intVal > 0) {
    out->timeoutMs = static_cast<int>(v.value.intVal);
  }
  v = api->Get(api, optsSlot, ProcessKeySlot(api, "cwd"), 0);
  if (v.type == LANG_SLOT_STRING && v.value.strVal != nullptr) {
    out->cwd = std::string(v.value.strVal, v.strLen != 0 ? v.strLen : strlen(v.value.strVal));
  }
  v = api->Get(api, optsSlot, ProcessKeySlot(api, "stderrFile"), 0);
  if (v.type == LANG_SLOT_STRING && v.value.strVal != nullptr) {
    out->stderrFile = std::string(v.value.strVal, v.strLen != 0 ? v.strLen : strlen(v.value.strVal));
  }
  v = api->Get(api, optsSlot, ProcessKeySlot(api, "env"), 0);
  if (v.type == LANG_SLOT_OBJECT) {
    LangSlot iter = api->Iter(api, v, 0);
    LangSlot key{};
    LangSlot val{};
    key.type = LANG_SLOT_VOID;
    val.type = LANG_SLOT_VOID;
    while (api->Next(api, iter, &key, &val)) {
      if (key.type == LANG_SLOT_STRING && key.value.strVal != nullptr) {
        const std::string name(key.value.strVal, key.strLen != 0 ? key.strLen : strlen(key.value.strVal));
        if (val.type == LANG_SLOT_VOID) {
          continue;
        }
        std::string value = ProcessSlotToText(api, val);
        out->env.emplace_back(name, value);
      }
    }
  }
  return true;
}

// The inherited policy channel: a run under an enforcing capability policy
// publishes its control options in this environment variable, and every
// interpreter it starts reads them back as a locked baseline. The process
// adapters keep the variable in a child environment, so an explicit
// environment map (a clean environment included) can neither drop nor
// replace the baseline.
// The inheritance verdict of the current run, or an empty function when the
// run hands its whole environment to every child (no policy, audit mode). A
// governed run withholds each variable its env.read rules deny, so a child
// never receives more of the host environment than the run may read.
inline std::function<bool(const std::string &)> MakeEnvInheritFilter(LangModuleApi *api) {
  const LangPolicyApi *vmApi = api != nullptr ? api->policy : nullptr;
  if (vmApi == nullptr || vmApi->MayInheritEnv == nullptr || vmApi->IsGovernedRun == nullptr ||
      vmApi->IsGovernedRun(api) == 0) {
    return nullptr;
  }
  return [api, vmApi](const std::string &name) { return vmApi->MayInheritEnv(api, name.c_str()) != 0; };
}

// Drops the inherited entries the verdict withholds. The caller appends the
// explicit environment map afterwards, so explicit entries are never
// filtered. Returns true when at least one entry was dropped.
inline bool FilterInheritedEnv(std::vector<std::string> &envStrings,
                               const std::function<bool(const std::string &)> &mayInherit) {
  if (!mayInherit) {
    return false;
  }
  std::vector<std::string> kept;
  bool filtered = false;
  for (const std::string &entry : envStrings) {
    const size_t eq = entry.find('=');
    if (eq == std::string::npos || mayInherit(entry.substr(0, eq))) {
      kept.push_back(entry);
    } else {
      filtered = true;
    }
  }
  if (filtered) {
    envStrings.swap(kept);
  }
  return filtered;
}

// Variables the platform itself needs in every child environment, whatever
// the run's env.read rules say about them. Windows resolves its system
// directories and loads Winsock through SystemRoot; an interpreter started
// without it cannot bring up its event loop, and every blocking native
// call then stalls. The Windows shell components derive the location of
// ProgramData from SystemDrive; a process started without it resolves that
// location to the literal text "%SystemDrive%\ProgramData" and writes a
// directory of that name under its working directory.
inline bool IsPlatformRequiredEnv(const std::string &name) {
#ifdef _WIN32
  return _stricmp(name.c_str(), "SystemRoot") == 0 || _stricmp(name.c_str(), "SystemDrive") == 0;
#else
  (void)name;
  return false;
#endif
}

#ifdef _WIN32
// Adds the platform-required variables to a rebuilt environment when the
// inherited set did not carry them (a clean environment, or a governed run
// whose rules withhold them).
inline void KeepPlatformRequiredEnv(std::vector<std::wstring> &envEntries) {
  for (const char *name : {"SystemRoot", "SystemDrive"}) {
    const char *value = std::getenv(name);
    if (value == nullptr || value[0] == '\0') {
      continue;
    }
    const std::string narrowName(name);
    const std::string narrowValue(value);
    std::wstring prefix(narrowName.begin(), narrowName.end());
    prefix += L'=';
    bool present = false;
    for (const std::wstring &entry : envEntries) {
      if (entry.size() > prefix.size() && _wcsnicmp(entry.c_str(), prefix.c_str(), prefix.size()) == 0) {
        present = true;
        break;
      }
    }
    if (!present) {
      std::wstring entry = prefix;
      entry.insert(entry.end(), narrowValue.begin(), narrowValue.end());
      envEntries.push_back(entry);
    }
  }
}
#endif

#ifndef _WIN32
// The file-size limit a managed child inherits from the fs-write quota of
// the run, or 0 when the run has no quota. The limit is the OS form of the
// quota for a program the run starts: no single file it writes may exceed
// the quota. Applied in the forked child before exec.
inline rlim_t ChildFsSizeLimit(LangModuleApi *api) {
  if (api == nullptr || api->policy->GetQuota == nullptr) {
    return 0;
  }
  const long budget = api->policy->GetQuota(api, "fs");
  return budget > 0 ? static_cast<rlim_t>(budget) : 0;
}

// Lowers the file-size limit in the forked child. A limit that cannot be
// applied must not leave the child without it, so the caller exits.
inline bool ApplyChildFsSizeLimit(rlim_t limit) {
  if (limit == 0) {
    return true;
  }
  struct rlimit rl{};
  rl.rlim_cur = limit;
  rl.rlim_max = limit;
  return setrlimit(RLIMIT_FSIZE, &rl) == 0;
}
#endif

inline const char *kInheritedPolicyEnvName = "AL_INHERITED_OPTIONS";

inline void KeepInheritedPolicyEnv(std::vector<std::string> &envStrings) {
  const char *inherited = std::getenv(kInheritedPolicyEnvName);
  if (inherited == nullptr || inherited[0] == '\0') {
    return;
  }
  const std::string prefix = std::string(kInheritedPolicyEnvName) + "=";
  bool present = false;
  for (std::string &entry : envStrings) {
    if (entry.compare(0, prefix.size(), prefix) == 0) {
      entry = prefix + inherited;
      present = true;
    }
  }
  if (!present) {
    envStrings.push_back(prefix + inherited);
  }
}

#endif
