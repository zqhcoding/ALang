/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "common/common.h"

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#include <dbghelp.h>
#include <fcntl.h>
#include <io.h>
#pragma comment(lib, "dbghelp.lib")
#else
#include <csignal>
#include <cstdlib>
#include <exception>
#include <execinfo.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/resource.h>
#endif
#include "compiler/compiler.h"
#include "common/crash_stack.h"
#include "common/diagnostic.h"
#include "compiler/cache/bytecode_cache.h"
#include "compiler/cache/bundle_cache.h"
#include "app_install.h"
#include "compiler/cache/module_path.h"
#include "lexer/lexer.h"
#include "options.h"
#include "pack.h"
#include "parser/parser.h"
#include "parser/module_loader.h"
#include "capability_scan.h"
#include "run_cmd.h"
#include "verify_cmd.h"
#include "sandbox.h"
#include "self_extract.h"
#include "vm/vm.h"
#include "vm/crash_dump.h"
#include "vm/event_loop.h"
#include "native/exception.h"

#include <chrono>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <ctime>
#include <filesystem>
namespace fs = std::filesystem;

using namespace lang;

// Loaded modules result for standalone .alc/.alb execution
struct LoadedModules {
  std::vector<compiler::Code> mainCodes;
  std::string mainSourcePath;
  std::string mainModuleName;
  std::unordered_map<std::string, std::vector<compiler::Code>> moduleCodesMap;
  std::vector<std::unique_ptr<compiler::BytecodeCache>> cachePool;
};

// Load .alc file with transitive BFS walk via dependency list
LoadedModules LoadAlcWithDependencies(const std::string &alcPath, const struct arguments &args) {
  LoadedModules result;
  auto mainAlcCache = std::make_unique<compiler::BytecodeCache>();
  compiler::CachedHeader alcHeader;
  if (!mainAlcCache->IsValid(alcPath, "", true) || !mainAlcCache->Load(alcPath, result.mainCodes, alcHeader)) {
    std::cerr << "failed to load .alc file: " << alcPath << std::endl;
    exit(EXIT_FAILURE);
  }
  result.mainSourcePath = alcHeader.sourcePath;
  result.mainModuleName = alcHeader.moduleName;
  result.cachePool.push_back(std::move(mainAlcCache));

  // Dump main module if requested
  if (args.compile && !args.silent) {
    compiler::BytecodeCache::Dump(result.mainCodes, alcHeader.moduleName);
  }

  // BFS walk: load transitive module .alc caches via dependency list
  std::unordered_set<std::string> loadedModules;
  loadedModules.insert(alcHeader.moduleName);
  std::vector<std::string> loadQueue = alcHeader.dependencies;

  parser::ModuleLoader alcModuleLoader;
  while (!loadQueue.empty()) {
    std::string modName = loadQueue.back();
    loadQueue.pop_back();
    if (loadedModules.count(modName)) {
      continue;
    }
    loadedModules.insert(modName);

    // Get this module's dependencies from its .alc cache header
    std::string modAlcPath;
    auto modAlPath = alcModuleLoader.FindAlModuleFile(modName, alcHeader.sourcePath);
    if (modAlPath.empty()) {
      // Entry-escaped module: anchor under the main .alc's entry dir.
      modAlPath = compiler::ResolveEntryModuleFile(modName, fs::path(alcHeader.sourcePath).parent_path().string());
    }
    if (!modAlPath.empty()) {
      // Derive .alc path from .al source path (standard cache structure)
      std::string alcEntryDir = fs::path(alcHeader.sourcePath).parent_path().string();
      compiler::BytecodeCache pathCache;
      modAlcPath = pathCache.GetCachePath(modName, modAlPath, alcEntryDir);
    } else {
      // Try direct .alc search alongside main .alc
      modAlcPath = alcModuleLoader.FindAlcModuleFile(modName, alcPath);
    }

    auto modCache = std::make_unique<compiler::BytecodeCache>();
    std::vector<compiler::Code> modCodes;
    compiler::CachedHeader modHeader;
    if (!modAlcPath.empty() && modCache->IsValid(modAlcPath, "", true) &&
        modCache->Load(modAlcPath, modCodes, modHeader)) {
      result.moduleCodesMap[modName] = modCodes;
      // Restabilize string pointers into the copy's own stringPool
      // (the original modCodes goes out of scope, invalidating its stringPool)
      compiler::Compiler::StabilizeModuleCodes(result.moduleCodesMap[modName]);
      result.cachePool.push_back(std::move(modCache));
      for (const auto &dep : modHeader.dependencies) {
        if (!loadedModules.count(dep)) {
          loadQueue.push_back(dep);
        }
      }

      // Dump if requested
      if (args.compile && !args.silent) {
        compiler::BytecodeCache::Dump(modCodes, modName);
      }
    } else {
      std::cerr << "warning: module '" << modName << "' .alc not found" << std::endl;
    }
  }

  return result;
}

// Load bundle manifest with all module .alc files
LoadedModules LoadBundleModules(const std::string &bundleDir, const struct arguments &args) {
  LoadedModules result;
  compiler::BundleCache bundleCache;
  compiler::BundleManifest manifest;
  std::string manifestPath = bundleDir + "/manifest.alb";

  if (!bundleCache.LoadManifest(manifestPath, manifest)) {
    std::cerr << "failed to load bundle manifest: " << manifestPath << std::endl;
    exit(EXIT_FAILURE);
  }
  // Manifest entries are untrusted data (a tampered bundle must not be able
  // to point .alc loads outside the bundle/extraction root).
  for (const auto &entry : manifest.modules) {
    if (!pack::IsSafeModuleRelPath(entry.moduleName) || !pack::IsSafeModuleRelPath(entry.alcRelativePath)) {
      std::cerr << "unsafe module entry in bundle manifest: '" << entry.moduleName << "' -> '" << entry.alcRelativePath
                << "'" << std::endl;
      exit(EXIT_FAILURE);
    }
  }
  result.mainModuleName = manifest.mainModule;

  // Find main module .alc in bundle
  std::string mainAlcPath;
  for (const auto &entry : manifest.modules) {
    if (entry.moduleName == manifest.mainModule) {
      mainAlcPath = bundleDir + "/" + entry.alcRelativePath;
      break;
    }
  }
  if (mainAlcPath.empty()) {
    std::cerr << "main module '" << manifest.mainModule << "' not found in manifest" << std::endl;
    exit(EXIT_FAILURE);
  }

  // Load main module .alc
  auto mainAlcCache = std::make_unique<compiler::BytecodeCache>();
  compiler::CachedHeader mainHeader;
  if (!mainAlcCache->IsValid(mainAlcPath, "", true) || !mainAlcCache->Load(mainAlcPath, result.mainCodes, mainHeader)) {
    std::cerr << "failed to load main .alc from bundle: " << mainAlcPath << std::endl;
    exit(EXIT_FAILURE);
  }
  result.mainSourcePath = mainHeader.sourcePath;
  result.cachePool.push_back(std::move(mainAlcCache));

  // Dump main module if requested
  if (args.compile && !args.silent) {
    compiler::BytecodeCache::Dump(result.mainCodes, manifest.mainModule);
  }

  // Load all module .alc files from bundle
  for (const auto &entry : manifest.modules) {
    if (entry.moduleName == manifest.mainModule) {
      continue;
    }
    std::string alcPath = bundleDir + "/" + entry.alcRelativePath;

    auto modCache = std::make_unique<compiler::BytecodeCache>();
    std::vector<compiler::Code> modCodes;
    compiler::CachedHeader modHeader;
    if (modCache->IsValid(alcPath, "", true) && modCache->Load(alcPath, modCodes, modHeader)) {
      result.moduleCodesMap[entry.moduleName] = modCodes;
      // Restabilize string pointers into the copy's own stringPool
      // (the original modCodes goes out of scope, invalidating its stringPool)
      compiler::Compiler::StabilizeModuleCodes(result.moduleCodesMap[entry.moduleName]);
      result.cachePool.push_back(std::move(modCache));

      // Dump if requested
      if (args.compile && !args.silent) {
        compiler::BytecodeCache::Dump(modCodes, entry.moduleName);
      }
    } else {
      std::cerr << "warning: failed to load module '" << entry.moduleName << "' from bundle" << std::endl;
    }
  }

  return result;
}

// Layered capability policy assembly (granularity from coarse to fine):
//   L0 default    --permission turns the gate on with everything denied
//                by default except native module imports; --no-eval
//                additionally gates only dynamic evaluation (resource
//                gates stay open).
//   L1 grants    --allow-* (direction split for fs/net/env) plus the toggle
//                grants lift the default deny per operation.
//   L2 denials   --deny-* lists and the full --no-* family (one unconditional
//                denial per capability kind); the checks consult them first,
//                so a denial overrides every grant and even -A, and stays
//                effective in ungated runs.
//   L3 budgets   --max-* quotas and --timeout-* (quotas run ungated too).
// Order of decision: denials first, then -A, then the grants and the default
// deny. Legacy bare flags (--allow-fs/--allow-net/--allow-env with no value)
// grant the whole domain in BOTH directions. The allow-side policy is
// host-injected (os.setEnv has no reach here); afterwards script code can
// only NARROW it through the capability module -- widening stays host-only.
static void ApplyResourceQuotas(vm::VM &vm, const struct arguments &args) {
  // Resource quotas are independent of the gate (--max-* flags work on
  // ungated runs too), so they wire before the gate early-return.
  vm.SetResourceQuotas(args.maxOutputBytes, args.maxFsBytes, args.maxCoroutines, args.maxHeapBytes);
}

static vm::CapabilityPolicy BuildPolicyBase(const struct arguments &args) {
  vm::CapabilityPolicy policy;
  policy.enabled = true;
  policy.auditMode = args.capabilityAudit;
  policy.allowAll = args.allowAll;
  // --no-eval is a solo gate: resource doors stay open only when it is the
  // sole posture flag. Stacking it on an explicit gate or grant keeps that
  // gate and adds the Eval denial ("stacking a deny never reduces denial").
  policy.doorsOpen = args.noEval && !args.capabilityGateRequested;
  return policy;
}

static void ApplyPolicyDenies(vm::CapabilityPolicy &policy, const struct arguments &args) {
  policy.fsDenyPaths = args.denyFs;
  policy.netDenyHosts = args.denyNet;
  policy.envDenyNames = args.denyEnv;
  policy.nativeDenyModules = args.denyNative;
  // The --no-* family: one unconditional denial per capability kind. They
  // override -A and every grant, and (like the deny lists) they narrow
  // ungated runs too because the checks consult them before the enabled
  // gate.
  if (args.noRun) {
    policy.revokedToggles.push_back(vm::CapabilityKind::Spawn);
  }
  if (args.noFsRead) {
    policy.revokedToggles.push_back(vm::CapabilityKind::FsRead);
  }
  if (args.noFsWrite) {
    policy.revokedToggles.push_back(vm::CapabilityKind::FsWrite);
  }
  if (args.noNetConnect) {
    policy.revokedToggles.push_back(vm::CapabilityKind::NetConnect);
  }
  if (args.noNetListen) {
    policy.revokedToggles.push_back(vm::CapabilityKind::NetListen);
  }
  if (args.noEnvRead) {
    policy.revokedToggles.push_back(vm::CapabilityKind::EnvRead);
  }
  if (args.noEnvWrite) {
    policy.revokedToggles.push_back(vm::CapabilityKind::EnvWrite);
  }
  if (args.noNative) {
    policy.revokedToggles.push_back(vm::CapabilityKind::NativeLoad);
  }
  if (args.noEval) {
    policy.revokedToggles.push_back(vm::CapabilityKind::Eval);
  }
  if (args.noSignal) {
    policy.revokedToggles.push_back(vm::CapabilityKind::Signal);
  }
  if (args.noExitHandler) {
    policy.revokedToggles.push_back(vm::CapabilityKind::ExitHandler);
  }
  if (args.noTerminal) {
    policy.revokedToggles.push_back(vm::CapabilityKind::Terminal);
  }
  if (args.noGcCollect) {
    policy.revokedToggles.push_back(vm::CapabilityKind::GcCollect);
  }
}

static void ApplyPolicyGrants(vm::CapabilityPolicy &policy, const struct arguments &args) {
  // fs: legacy --allow-fs fills both direction lists; a bare value turns
  // fsAll on (both directions, whole fs). Direction flags fill their own
  // side only.
  for (const auto &p : args.allowFs) {
    if (p.empty()) {
      policy.fsAll = true;
    } else {
      policy.fsReadPaths.push_back(p);
      policy.fsWritePaths.push_back(p);
    }
  }
  for (const auto &p : args.allowFsRead) {
    if (p.empty()) {
      policy.fsReadAll = true;
    } else {
      policy.fsReadPaths.push_back(p);
    }
  }
  for (const auto &p : args.allowFsWrite) {
    if (p.empty()) {
      policy.fsWriteAll = true;
    } else {
      policy.fsWritePaths.push_back(p);
    }
  }
  // net: legacy --allow-net fills both direction lists; bare value = all.
  for (const auto &h : args.allowNet) {
    if (h.empty()) {
      policy.netAll = true;
    } else {
      policy.netConnectHosts.push_back(h);
      policy.netListenHosts.push_back(h);
    }
  }
  for (const auto &h : args.allowNetConnect) {
    if (h.empty()) {
      policy.netConnectAll = true;
    } else {
      policy.netConnectHosts.push_back(h);
    }
  }
  for (const auto &h : args.allowNetListen) {
    if (h.empty()) {
      policy.netListenAll = true;
    } else {
      policy.netListenHosts.push_back(h);
    }
  }
  // env: legacy --allow-env fills both direction lists; bare value = all.
  for (const auto &n : args.allowEnv) {
    if (n.empty()) {
      policy.envAll = true;
    } else {
      policy.envReadNames.push_back(n);
      policy.envWriteNames.push_back(n);
    }
  }
  for (const auto &n : args.allowEnvRead) {
    if (n.empty()) {
      policy.envReadAll = true;
    } else {
      policy.envReadNames.push_back(n);
    }
  }
  for (const auto &n : args.allowEnvWrite) {
    if (n.empty()) {
      policy.envWriteAll = true;
    } else {
      policy.envWriteNames.push_back(n);
    }
  }
  // Toggles. Native module loading defaults to ALLOW for import (the
  // per-function fs/net/env/spawn gates are the real boundary); --no-native
  // forbids every dlopen, and an explicit --allow-native=<mod> list turns
  // into a whitelist.
  policy.spawnAllow = args.allowRun;
  auto classifyRunRule = [](const std::string &rule, std::vector<std::string> &paths, std::vector<std::string> &names) {
    if (rule.find('/') != std::string::npos || rule.find('\\') != std::string::npos ||
        rule.find(':') != std::string::npos) {
      paths.push_back(rule);
    } else {
      names.push_back(rule);
    }
  };
  for (const auto &rule : args.allowRunRules) {
    classifyRunRule(rule, policy.runAllowPaths, policy.runAllowNames);
  }
  for (const auto &rule : args.denyRunRules) {
    classifyRunRule(rule, policy.runDenyPaths, policy.runDenyNames);
  }
  policy.nativeAll = true;
  policy.nativeModules = args.allowNative;
  if (args.noNative) {
    policy.nativeAll = false;
    policy.nativeModules.clear();
  } else if (args.allowNativeAll) {
    // Bare --allow-native: the whole native door stays open, matching the
    // default explicitly.
  } else if (!args.allowNative.empty()) {
    policy.nativeAll = false;
  }
  policy.evalAllow = args.allowEval;
  policy.signalAllow = args.signalAllow;
  // Uniform toggle behavior: every toggle defaults to denied under the gate
  // (exit handlers included), granted only by the matching --allow-* flag.
  policy.exitHandlerAllow = args.allowExitHandler;
  policy.terminalAllow = args.allowTerminal;
  policy.gcCollectAllow = args.allowGcCollect;
}

static void ApplyRunBudget(vm::VM &vm, const struct arguments &args) {
  if (args.timeoutMs > 0) {
    vm.SetTimeoutBudget(args.timeoutMs, args.timeoutHard);
  }
}

static bool ParseFaultRules(vm::VM &vm, const std::string &spec) {
  // Spec format: op:target:errno[:count] separated by ';'. target may contain
  // ':' only as port; split from the right for the numeric fields.
  if (spec.empty()) {
    return true;
  }
  size_t start = 0;
  while (start <= spec.size()) {
    size_t end = spec.find(';', start);
    std::string item = end == std::string::npos ? spec.substr(start) : spec.substr(start, end - start);
    if (!item.empty()) {
      std::vector<std::string> fields;
      size_t p = 0;
      while (p <= item.size()) {
        size_t q = item.find(':', p);
        fields.push_back(q == std::string::npos ? item.substr(p) : item.substr(p, q - p));
        if (q == std::string::npos) {
          break;
        }
        p = q + 1;
      }
      if (fields.size() < 3) {
        std::cerr << "invalid --fault-inject rule: '" << item << "' (want op:target:errno[:count[:windowMs]])"
                  << std::endl;
        return false;
      }
      auto isInt = [](const std::string &v) {
        if (v.empty()) {
          return false;
        }
        size_t i = 0;
        if (v[0] == '-' || v[0] == '+') {
          i = 1;
        }
        if (i >= v.size()) {
          return false;
        }
        for (; i < v.size(); ++i) {
          if (v[i] < '0' || v[i] > '9') {
            return false;
          }
        }
        return true;
      };
      size_t numStart = fields.size();
      while (numStart > 2 && fields.size() - numStart < 3 && isInt(fields[numStart - 1])) {
        --numStart;
      }
      const size_t numCount = fields.size() - numStart;
      if (numCount < 1) {
        std::cerr << "invalid --fault-inject rule: '" << item << "' (missing errno)" << std::endl;
        return false;
      }
      std::string op = fields[0];
      std::string target = fields[1];
      for (size_t i = 2; i < numStart; ++i) {
        target += ":" + fields[i];
      }
      int err = std::atoi(fields[numStart].c_str());
      int count = numCount >= 2 ? std::atoi(fields[numStart + 1].c_str()) : -1;
      long long windowMs = numCount >= 3 ? std::strtoll(fields[numStart + 2].c_str(), nullptr, 10) : 0;
      vm.AddFaultRule(op, target, err, count, windowMs);
    }
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  return true;
}

static void ApplyVerificationRuntime(vm::VM &vm, const struct arguments &args) {
  vm.SetTempRoot(args.tmpRoot);
  vm.SetCacheRoot(args.cacheRoot);
  if (args.eventFd >= 0) {
    vm.SetEventFd(args.eventFd);
  }
  // An inherited policy is locked by construction: the baseline cannot be
  // dropped or widened, and AL_OPTIONS is not consulted for such a run.
  vm.SetPolicyLocked(args.policyLocked || args.inheritedPolicy);
  const bool envUsed = !args.ignoreOptionsEnv && !args.policyLocked && !args.inheritedPolicy &&
                       std::getenv("AL_OPTIONS") != nullptr && std::getenv("AL_OPTIONS")[0] != '\0';
  const char *policySource = "cli";
  if (args.inheritedPolicy) {
    policySource = "inherited";
  } else if (envUsed) {
    policySource = "env+cli";
  }
  vm.SetPolicySource(policySource);
  if (!args.sandboxSummaryJson.empty()) {
    vm.SetSandboxInfo(args.sandboxSummaryJson);
  }
  if (!args.faultInject.empty()) {
    if (!ParseFaultRules(vm, args.faultInject)) {
      std::exit(EXIT_FAILURE);
    }
  }
  if (!args.watchdogDump.empty()) {
    vm.SetWatchdogDumpMode(args.watchdogDump);
  }
  if (!args.watchdogDumpPath.empty()) {
    vm.SetWatchdogDumpPath(args.watchdogDumpPath);
  }
  if (args.verifyMode) {
    vm.SetDeterministicRuntime(true);
    vm.SetVirtualClock(args.verifyEpochMs * 1000000LL, 0);
  }
  if (args.hasVerifySeed) {
    vm.SetRandomSeed(args.verifySeed);
  }
  if (!args.permissionBroker.empty()) {
    std::string brokerErr;
    if (!vm.ConnectPermissionBroker(args.permissionBroker, vm.PolicyDigest(), &brokerErr)) {
      std::fprintf(stderr, "al: --permission-broker: %s\n", brokerErr.c_str());
      // A failed handshake is a lost broker: the event type is broker_lost and
      // the status names the handshake failure.
      vm.EmitEvent("broker_lost", lang::cli::SandboxStatusJson("broker_failed", brokerErr));
      std::exit(EXIT_FAILURE);
    }
  }
}

static void ApplyCapabilityPolicy(vm::VM &vm, const struct arguments &args) {
  ApplyResourceQuotas(vm, args);
  if (!args.capabilityEnabled) {
    if (args.policyLocked || args.ignoreOptionsEnv) {
      vm.SetCapabilityPolicy(vm::CapabilityPolicy{});
    }
  } else {
    vm::CapabilityPolicy policy = BuildPolicyBase(args);
    ApplyPolicyDenies(policy, args);
    ApplyPolicyGrants(policy, args);
    ApplyRunBudget(vm, args);
    vm.SetCapabilityPolicy(policy);
    // A run under an enforcing policy hands its control options to every
    // interpreter it starts; the spawn paths keep the variable in the child
    // environment even when a script asks for a clean environment.
    if (policy.enabled && !policy.allowAll && !policy.doorsOpen && !args.policyOptions.empty()) {
      SetInheritedPolicyOptions(args.policyOptions);
    }
  }
  ApplyVerificationRuntime(vm, args);
  if (!args.expectPolicyDigest.empty() && vm.PolicyDigest() != args.expectPolicyDigest) {
    std::fprintf(stderr, "al: --expect-policy-digest: effective policy digest '%s' does not match expected '%s'\n",
                 vm.PolicyDigest().c_str(), args.expectPolicyDigest.c_str());
    vm.EmitEvent("policy_digest_mismatch",
                 "{\"expected\":\"" + args.expectPolicyDigest + "\",\"actual\":\"" + vm.PolicyDigest() + "\"}");
    std::exit(EXIT_FAILURE);
  }
  vm.EmitEvent("policy_effective", vm.EffectivePolicyJson());
}

static void ApplyCapabilityPolicy(vm::VM &vm, const struct arguments &args);

// Execute loaded modules with VM
void ExecuteLoadedModules(const LoadedModules &loaded, const std::vector<std::string> &scriptOpts,
                          const std::string &filename, const struct arguments &args) {
  auto vm = vm::VM(loaded.mainCodes, loaded.mainSourcePath);
  vm.PreLoadModules(loaded.moduleCodesMap);
  ApplyCapabilityPolicy(vm, args);
  vm.SetScriptOpts(scriptOpts);
  vm.SetScriptFilename(filename);
  vm.Run();
}

// Execute loaded modules anchored at a bundle directory (self-extract mode).
// Same as ExecuteLoadedModules, but the VM's currentFile anchors at the
// extracted bundle's main.alc instead of the pack machine's absolute source
// path (spec defect N1): module import search and native library lookup then
// resolve inside the extraction root.
void ExecuteLoadedModulesAt(const LoadedModules &loaded, const std::vector<std::string> &scriptOpts,
                            const std::string &mainAlcPath, const struct arguments &args) {
  auto vm = vm::VM(loaded.mainCodes, mainAlcPath);
  vm.PreLoadModules(loaded.moduleCodesMap);
  ApplyCapabilityPolicy(vm, args);
  vm.SetScriptOpts(scriptOpts);
  vm.SetScriptFilename(mainAlcPath);
  vm.Run();
}

// Helper to convert duration to milliseconds
template <typename Duration>
double ToMs(const Duration &d) {
  return std::chrono::duration<double, std::milli>(d).count();
}

// ========== End of native class plugin support ==========

#ifdef _WIN32
// ========== Crash diagnostics ==========
// On an unhandled exception we print as much as possible to stderr (registers,
// exception details, module list, and a best-effort symbolized stack trace via
// the PDB next to al.exe) and write a minidump so the crash can be analyzed
// offline. This is a permanent diagnostic feature: the more that lands on
// stderr / the dump file, the easier a later triage is.

// Write a minidump next to the working directory (or AL_CRASH_DUMP_DIR if set) so
// the crash site can be analyzed offline. Naming includes pid + timestamp to
// survive repeated crashes.
static void WriteMinidump(EXCEPTION_POINTERS *ep) {
  static bool written = false;
  if (written) {
    return;
  }
  written = true;

  auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tmBuf{};
#if defined(_MSC_VER)
  localtime_s(&tmBuf, &now);
#else
  localtime_r(&now, &tmBuf);
#endif
  char ts[32];
  std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tmBuf);

  std::string dir = ".";
  if (const char *envDir = std::getenv("AL_CRASH_DUMP_DIR")) {
    dir = envDir;
  }
  std::string path = dir + "/al_crash_" + ts + "_" + std::to_string(GetCurrentProcessId()) + ".dmp";
  try {
    fs::create_directories(dir);
  } catch (...) {
  }

  HANDLE hFile = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hFile == INVALID_HANDLE_VALUE) {
    // Raw fprintf, not lang::log: SEH crash context -- the logger may be
    // corrupted, mid-write, or hold a dead lock when we get here.
    fprintf(stderr, "[CRASH] failed to create minidump at %s (err=%lu)\n", path.c_str(), GetLastError());
    return;
  }

  MINIDUMP_EXCEPTION_INFORMATION mei{};
  mei.ThreadId = GetCurrentThreadId();
  mei.ExceptionPointers = ep;
  mei.ClientPointers = FALSE;

  // Include thread stack memory so the crashing thread's call stack can be
  // walked offline. MiniDumpWithIndirectlyReferencedMemory captures memory
  // referenced by the stack/registers (i.e. the call stacks); combined with
  // ThreadInfo/FullMemoryInfo this is enough for offline stack walking.
  DWORD dumpType = MiniDumpWithDataSegs | MiniDumpWithHandleData | MiniDumpWithThreadInfo |
                   MiniDumpWithUnloadedModules | MiniDumpWithFullMemoryInfo | MiniDumpWithIndirectlyReferencedMemory;
  BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), hFile, static_cast<MINIDUMP_TYPE>(dumpType),
                              &mei, nullptr, nullptr);
  CloseHandle(hFile);
  fprintf(stderr, "[CRASH] minidump %s (%s)\n", path.c_str(), ok ? "written" : "FAILED");
}
#endif

#ifdef _WIN32
// Print all general-purpose registers of the crashing thread, grouped for
// readability (arguments / callee-saved / scratch / misc).
static void PrintRegisters(CONTEXT *ctx) {
  if (ctx == nullptr) {
    fprintf(stderr, "[CRASH]   registers: (no context)\n");
    return;
  }
  fprintf(stderr, "[CRASH]   registers:\n");
  fprintf(stderr, "[CRASH]     RIP=0x%016llx  RSP=0x%016llx  RBP=0x%016llx\n", (unsigned long long)ctx->Rip,
          (unsigned long long)ctx->Rsp, (unsigned long long)ctx->Rbp);
  fprintf(stderr, "[CRASH]     RAX=0x%016llx  RBX=0x%016llx  RCX=0x%016llx  RDX=0x%016llx\n",
          (unsigned long long)ctx->Rax, (unsigned long long)ctx->Rbx, (unsigned long long)ctx->Rcx,
          (unsigned long long)ctx->Rdx);
  fprintf(stderr, "[CRASH]     RSI=0x%016llx  RDI=0x%016llx  R8 =0x%016llx  R9 =0x%016llx\n",
          (unsigned long long)ctx->Rsi, (unsigned long long)ctx->Rdi, (unsigned long long)ctx->R8,
          (unsigned long long)ctx->R9);
  fprintf(stderr, "[CRASH]     R10=0x%016llx  R11=0x%016llx  R12=0x%016llx  R13=0x%016llx\n",
          (unsigned long long)ctx->R10, (unsigned long long)ctx->R11, (unsigned long long)ctx->R12,
          (unsigned long long)ctx->R13);
  fprintf(stderr, "[CRASH]     R14=0x%016llx  R15=0x%016llx  RFLAGS=0x%08llx\n", (unsigned long long)ctx->R14,
          (unsigned long long)ctx->R15, (unsigned long long)ctx->EFlags);
}

// Print the exception record details with a human-readable code name.
static const char *ExceptionName(DWORD code) {
  switch (code) {
    case 0xC0000005:
      return "ACCESS_VIOLATION (read/write to invalid address)";
    case 0xC000001D:
      return "ILLEGAL_INSTRUCTION";
    case 0xC00000FD:
      return "STACK_OVERFLOW";
    case 0xC0000008:
      return "INVALID_HANDLE";
    case 0xC0000094:
      return "INTEGER_DIVIDE_BY_ZERO";
    case 0xC0000095:
      return "INTEGER_OVERFLOW";
    case 0xC0000096:
      return "PRIVILEGED_INSTRUCTION";
    case 0xC000001E:
      return "ARRAY_BOUNDS_EXCEEDED";
    case 0xC0000409:
      return "STACK_BUFFER_OVERRUN";
    case 0x80000003:
      return "BREAKPOINT";
    case 0xE06D7363:
      return "C++ EXCEPTION (MSVC)";
    default:
      return "UNKNOWN";
  }
}

static void PrintExceptionRecord(EXCEPTION_RECORD *er) {
  if (er == nullptr) {
    fprintf(stderr, "[CRASH]   exception record: null\n");
    return;
  }
  fprintf(stderr, "[CRASH]   code : 0x%08X  %s\n", (unsigned)er->ExceptionCode, ExceptionName(er->ExceptionCode));
  fprintf(stderr, "[CRASH]   flags: 0x%08X\n", (unsigned)er->ExceptionFlags);
  fprintf(stderr, "[CRASH]   addr : 0x%p\n", er->ExceptionAddress);
  fprintf(stderr, "[CRASH]   params: %lu\n", (unsigned long)er->NumberParameters);
  for (ULONG i = 0; i < er->NumberParameters && i < EXCEPTION_MAXIMUM_PARAMETERS; ++i) {
    const char *tag = "";
    if (er->ExceptionCode == 0xC0000005) {
      tag = (i == 0) ? " (access type)" : (i == 1) ? " (faulting address)" : "";
    }
    fprintf(stderr, "[CRASH]     param[%lu]=0x%llx%s\n", (unsigned long)i,
            (unsigned long long)er->ExceptionInformation[i], tag);
  }
}

// List loaded modules with base addresses, so an address in the dump can be
// mapped to a module/offset even when symbolization below fails. The module
// containing the faulting address is highlighted with a marker.
static void PrintLoadedModules(CONTEXT *ctx) {
  HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
  if (hSnap == INVALID_HANDLE_VALUE) {
    return;
  }
  DWORD64 faultAddr = (ctx != nullptr) ? ctx->Rip : 0;
  MODULEENTRY32 me{};
  me.dwSize = sizeof(me);
  int count = 0;
  if (Module32First(hSnap, &me)) {
    fprintf(stderr, "[CRASH]   loaded modules (%lu-bit process):\n", (unsigned long)(sizeof(void *) * 8));
    do {
      DWORD64 base = (DWORD64)me.modBaseAddr;
      bool isFault = faultAddr >= base && faultAddr < base + me.modBaseSize;
      fprintf(stderr, "[CRASH]     %s 0x%016llx  size=0x%06lx  %s\n", isFault ? ">>>" : "   ",
              (unsigned long long)me.modBaseAddr, (unsigned long)me.modBaseSize, me.szModule);
      count++;
    } while (Module32Next(hSnap, &me));
  }
  if (count == 0) {
    fprintf(stderr, "[CRASH]     (no modules enumerated)\n");
  }
  CloseHandle(hSnap);
}

// Best-effort symbolization + stack walk using the PDB next to the executable.
// All symbolizer failures are swallowed: the minidump remains the authoritative
// artifact for offline analysis. Each frame is printed with index, symbol, and
// (when PDB line info is present) source file:line.
static void PrintCrashStack(CONTEXT *ctx) {
  if (ctx == nullptr) {
    fprintf(stderr, "[CRASH]   stack trace: (no context)\n");
    return;
  }
  HANDLE proc = GetCurrentProcess();
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
  char modPath[MAX_PATH] = {0};
  GetModuleFileNameA(nullptr, modPath, MAX_PATH);
  // PDBs sit next to al.exe. Pure string truncation: the SEH filter must
  // never run code that can throw (std::filesystem conversions route
  // through the ANSI codepage and can fail on unrepresentable names).
  std::string symPath(modPath);
  size_t lastSlash = symPath.find_last_of("\\/");
  if (lastSlash != std::string::npos) {
    symPath.resize(lastSlash);
  }
  if (!SymInitialize(proc, symPath.c_str(), TRUE)) {
    fprintf(stderr, "[CRASH]   stack trace: SymInitialize failed (%lu)\n", GetLastError());
    return;
  }

  auto printAddr = [&](DWORD64 addr, int idx) {
    char modName[MAX_PATH] = {0};
    IMAGEHLP_MODULE64 mi{};
    mi.SizeOfStruct = sizeof(mi);
    if (SymGetModuleInfo64(proc, addr, &mi)) {
      strncpy_s(modName, mi.ModuleName, _TRUNCATE);
    }
    char buf[sizeof(SYMBOL_INFO) + 256] = {0};
    PSYMBOL_INFO si = (PSYMBOL_INFO)buf;
    si->SizeOfStruct = sizeof(SYMBOL_INFO);
    si->MaxNameLen = 256;
    DWORD64 disp = 0;
    if (SymFromAddr(proc, addr, &disp, si)) {
      fprintf(stderr, "[CRASH]     #%d  %s!%s+0x%llx\n", idx, modName, si->Name, disp);
    } else {
      fprintf(stderr, "[CRASH]     #%d  %s+0x%llx\n", idx, modName, addr);
    }
    IMAGEHLP_LINE64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD lineDisp = 0;
    if (SymGetLineFromAddr64(proc, addr, &lineDisp, &line)) {
      fprintf(stderr, "[CRASH]          at %s:%lu\n", line.FileName, line.LineNumber);
    }
  };

  fprintf(stderr, "[CRASH]   stack trace (crashing thread):\n");
  printAddr(ctx->Rip, 0);

  STACKFRAME64 frame{};
  frame.AddrPC.Mode = AddrModeFlat;
  frame.AddrPC.Offset = ctx->Rip;
  frame.AddrFrame.Mode = AddrModeFlat;
  frame.AddrFrame.Offset = ctx->Rbp;
  frame.AddrStack.Mode = AddrModeFlat;
  frame.AddrStack.Offset = ctx->Rsp;

  DWORD machineType = IMAGE_FILE_MACHINE_AMD64;
  for (int i = 0; i < 32; ++i) {
    BOOL ok = StackWalk64(machineType, proc, GetCurrentThread(), &frame, ctx, nullptr, SymFunctionTableAccess64,
                          SymGetModuleBase64, nullptr);
    if (!ok || frame.AddrPC.Offset == 0) {
      break;
    }
    // Avoid re-printing the same address as frame 0.
    if (i == 0 && frame.AddrPC.Offset == ctx->Rip) {
      continue;
    }
    printAddr(frame.AddrPC.Offset, i + 1);
  }
  SymCleanup(proc);
}

static LONG WINAPI HandleCrash(EXCEPTION_POINTERS *ep) {
  // Undo setRawMode first (the SEH filter runs outside atexit): the report
  // prints to a console the user still has to type in - a TUI app dying in
  // raw mode would strand their shell without echo or line discipline.
  lang::vm::CrashRestoreTerminal();
  fprintf(stderr, "[CRASH] ========== UNHANDLED EXCEPTION ==========\n");
  fprintf(stderr, "[CRASH]\n");
  fprintf(stderr, "[CRASH] process: %ws (pid=%lu)\n", GetCommandLineW(), (unsigned long)GetCurrentProcessId());
  fprintf(stderr, "[CRASH] thread : %lu\n", (unsigned long)GetCurrentThreadId());
  fprintf(stderr, "[CRASH]\n");
  fprintf(stderr, "[CRASH] --- exception ---\n");
  PrintExceptionRecord(ep->ExceptionRecord);
  fprintf(stderr, "[CRASH]\n");
  fprintf(stderr, "[CRASH] --- registers ---\n");
  PrintRegisters(ep->ContextRecord);
  fprintf(stderr, "[CRASH]\n");
  fprintf(stderr, "[CRASH] --- loaded modules ---\n");
  PrintLoadedModules(ep->ContextRecord);
  fprintf(stderr, "[CRASH]\n");
  WriteMinidump(ep);
  fprintf(stderr, "[CRASH]\n");
  fprintf(stderr, "[CRASH] --- stack trace ---\n");
  PrintCrashStack(ep->ContextRecord);
  fprintf(stderr, "[CRASH]\n");
  fprintf(stderr, "[CRASH] ========== END CRASH REPORT ==========\n");
  return EXCEPTION_CONTINUE_SEARCH;  // let the OS / WER handle it normally
}
#endif

#if !defined(_WIN32)
// Abort forensics for the parallel runtime: an uncaught C++ exception on a
// worker thread (typically std::system_error from a sync primitive hit after
// teardown) or an assertion reaches the default abort path with an EMPTY
// stderr - nothing to triage. The terminate handler and the SIGABRT handler
// print the active exception message, the failing thread id and a native
// backtrace before dying, so a one-off SIGABRT leaves actionable evidence.
using lang::vm::CrashDumpBegin;
using lang::vm::CrashDumpEnd;
using lang::vm::CrashDumpFaultAddress;
using lang::vm::CrashDumpFaultPc;
using lang::vm::EmitGcRoundCrashTrace;
using lang::vm::EmitSlabCrashTrace;
using lang::vm::EmitVmFrameCrashTrace;
using lang::vm::LastCrashDumpPath;

static void PrintAbortBacktrace(const char *why) {
  void *frames[64];
  int n = backtrace(frames, 64);
  char buf[512];
  lang::vm::CrashEmitStr("[ABORT] ========== TERMINATE ==========\n");
  std::snprintf(buf, sizeof(buf), "[ABORT] why: %s\n", why);
  lang::vm::CrashEmitStr(buf);
  std::snprintf(buf, sizeof(buf), "[ABORT] thread id: %lx\n", (unsigned long)pthread_self());
  lang::vm::CrashEmitStr(buf);
  std::snprintf(buf, sizeof(buf), "[ABORT] pid: %d\n", static_cast<int>(getpid()));
  lang::vm::CrashEmitStr(buf);
  std::exception_ptr pending = std::current_exception();
  if (pending) {
    try {
      std::rethrow_exception(pending);
    } catch (const std::exception &e) {
      std::snprintf(buf, sizeof(buf), "[ABORT] exception: %.400s\n", e.what());
    } catch (...) {
      std::snprintf(buf, sizeof(buf), "[ABORT] exception: non-standard (not derived from std::exception)\n");
    }
  } else {
    std::snprintf(buf, sizeof(buf), "[ABORT] exception: none (direct abort/assert)\n");
  }
  lang::vm::CrashEmitStr(buf);
  std::snprintf(buf, sizeof(buf), "[ABORT] --- backtrace (%d frames) ---\n", n);
  lang::vm::CrashEmitStr(buf);
  // Symbolized lines stay on stderr only (backtrace_symbols_fd writes one fd
  // and symbol resolution must not malloc beyond what backtrace already did);
  // the crash file gets the raw pc list, symbolicable offline via atos /
  // addr2line against the same binary.
  backtrace_symbols_fd(frames, n, STDERR_FILENO);
  for (int i = 0; i < n; ++i) {
    std::snprintf(buf, sizeof(buf), "[ABORT] frame[%d] pc=%p\n", i, frames[i]);
    lang::vm::CrashEmitStr(buf);
    // In-process attribution (dladdr against the exact running binary): a
    // rebuilt binary makes offline symbolization map pcs onto wrong
    // functions silently - the in-dump line can never mismatch.
    char sym[256];
    lang::vm::CrashDumpSymbolizePc(reinterpret_cast<uintptr_t>(frames[i]), sym, sizeof(sym));
    std::snprintf(buf, sizeof(buf), "[ABORT] frame[%d] sym %s\n", i, sym);
    lang::vm::CrashEmitStr(buf);
  }
  lang::vm::CrashEmitStr("[ABORT] ========== END ==========\n");
  fsync(STDERR_FILENO);
}

static void AlangTerminateHandler() {
  CrashDumpBegin("std::terminate (uncaught exception or noexcept violation)");
  PrintAbortBacktrace("std::terminate (uncaught exception or noexcept violation)");
  lang::vm::EmitAsanReportIfAny();
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  lang::vm::EmitCycleIslandCrashTrace();
  EmitVmFrameCrashTrace();
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::abort();
}

static void AlangSigAbrtHandler(int) {
  CrashDumpBegin("SIGABRT");
  PrintAbortBacktrace("SIGABRT");
  lang::vm::EmitAsanReportIfAny();
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  lang::vm::EmitCycleIslandCrashTrace();
  EmitVmFrameCrashTrace();
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::_Exit(134);
}

static void AlangSigSegvHandler(int sig, siginfo_t *info, void *uctx) {
  const char *why = sig == SIGBUS ? "SIGBUS" : "SIGSEGV";
  CrashDumpBegin(why);
  PrintAbortBacktrace(why);
  CrashDumpFaultAddress(info != nullptr ? reinterpret_cast<uintptr_t>(info->si_addr) : 0, CrashDumpFaultPc(uctx));
  lang::vm::EmitAsanReportIfAny();
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  lang::vm::EmitCycleIslandCrashTrace();
  // Mark-phase faults (stale reference reached by the collector) carry their
  // own trail: the ring's last entry is the object whose processing faulted,
  // the entries before it name the parent chain. No-op outside a mark drain.
  lang::vm::GcCollector::instance().DumpMarkTrailIfActive();
  // Ref-ring tail on every SEGV/SIGBUS: the trap-page writer (a destroy on
  // an already-freed node) recorded its ref op BEFORE the faulting free-push
  // write, so the tail's last entries name the exact slot + refcount
  // trajectory that touched the trapped object.
  lang::vm::memdbg::EmitRefRingTail();
  EmitVmFrameCrashTrace();
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::_Exit(139);
}

// Self-test of the crash-forensics plumbing (AL_CRASH_DUMP_SELFTEST=1): runs
// the full emitter chain NON-fatally at startup - a mapped stack address
// stands in for the fault address so the safe-read dump exercise real reads.
// Prints the dump-file path on stdout so tests can assert it.
static void RunCrashDumpSelfTest() {
  CrashDumpBegin("selftest (non-fatal plumbing check)");
  uintptr_t sample = reinterpret_cast<uintptr_t>(&sample);
  CrashDumpFaultAddress(sample, reinterpret_cast<uintptr_t>(&RunCrashDumpSelfTest));
  lang::vm::EmitAsanReportIfAny();
  EmitSlabCrashTrace();
  EmitGcRoundCrashTrace();
  lang::vm::EmitCycleIslandCrashTrace();
  EmitVmFrameCrashTrace();
  // Holder census smoke: exercises the raw-scan + safe-read walk against a
  // synthetic address (empty heap at startup) so the emission path stays
  // green without needing a real dead-unref.
  lang::vm::VM::DumpDeadObjectHolders(reinterpret_cast<lang::vm::GcHeader *>(sample));
  lang::LangEventLoopCrashDump();
  CrashDumpEnd();
  std::printf("[CRASH-SELFTEST] file=%s\n", LastCrashDumpPath());
  std::fflush(stdout);
}

// Installed from main before any VM work: safe because the handlers only use
// async-signal-tolerant syscalls (write via CrashEmit / backtrace_symbols_fd)
// and run at process death where ordering no longer matters.
static void InstallAbortForensics() {
  std::set_terminate(AlangTerminateHandler);
  // Reserve the main thread's alternate signal stack and deliver all fatal
  // signals on it (SA_ONSTACK): a stack-overflow fault would otherwise kill
  // the dump writer itself on the guard page (empty forensics). Worker/pool
  // threads register their own stacks via RegisterSignalAltStack (sigaltstack
  // is a per-thread property).
  lang::RegisterSignalAltStack();
  struct sigaction sa;
  sa.sa_sigaction = AlangSigSegvHandler;
  sigemptyset(&sa.sa_mask);
  // SA_SIGINFO so the handler sees si_addr - the faulting address the dump
  // prints and dumps memory around (previously discarded with sa_handler).
  sa.sa_flags = SA_RESETHAND | SA_NODEFER | SA_SIGINFO | SA_ONSTACK;
  sigaction(SIGSEGV, &sa, nullptr);
  sigaction(SIGBUS, &sa, nullptr);
  sa.sa_handler = AlangSigAbrtHandler;
  sa.sa_flags = SA_RESETHAND | SA_NODEFER | SA_ONSTACK;
  sigaction(SIGABRT, &sa, nullptr);
}
#endif

/* Command-Line Interface */
int main(int argc, char **argv) {
#if defined(_WIN32)
  // The pipe and file forms of stdout carry exactly the bytes the runtime
  // writes (LF line endings, POSIX-consistent with the other platforms):
  // the CRT's default text mode would translate every print's newline to
  // CRLF and make child-interpreter output platform-dependent. The console
  // keeps the text mode, where CRLF is what renders correctly.
  if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_CHAR) {
    _setmode(_fileno(stdout), _O_BINARY);
  }
#endif
  // The raw last token decides the no-script shape below: argp permutes argv
  // during parsing, so the original tail is captured before any rewriting.
  const std::string lastRawArg = argc > 1 ? argv[argc - 1] : "";
  std::vector<std::string> verifyStorage;
  std::vector<char *> verifyArgv;
  if (argc > 1 && strcmp(argv[1], "verify") == 0) {
    verifyStorage.emplace_back(argv[0]);
    verifyStorage.emplace_back("--verify-mode");
    bool afterScript = false;
    for (int i = 2; i < argc; ++i) {
      std::string a = argv[i];
      if (!afterScript) {
        if (a == "--") {
          verifyStorage.push_back(a);
          afterScript = true;
          continue;
        }
        if (a == "--control") {
          verifyStorage.emplace_back("--verify-control");
          if (i + 1 < argc) {
            verifyStorage.emplace_back(argv[++i]);
          }
          continue;
        }
        if (a.rfind("--control=", 0) == 0) {
          verifyStorage.emplace_back("--verify-control=" + a.substr(10));
          continue;
        }
        if (!a.empty() && a[0] != '-') {
          afterScript = true;
        }
      }
      verifyStorage.push_back(a);
    }
    verifyArgv.reserve(verifyStorage.size());
    for (auto &str : verifyStorage) {
      verifyArgv.push_back(const_cast<char *>(str.c_str()));
    }
    argc = static_cast<int>(verifyArgv.size());
    argv = verifyArgv.data();
  }
#if !defined(_WIN32)
  InstallAbortForensics();
  // Preresolve the crash-dump dir before any VM work: the signal handlers
  // read the cached path (getenv/std::filesystem inside a signal handler
  // allocate and are async-signal-unsafe).
  lang::vm::CrashDumpPreresolveDir();
  // Startup pruning keeps the crash-dump dir bounded across a long-lived
  // installation (normal context: opendir/unlink, not signal-safe - hence
  // here, not in the handlers).
  lang::vm::PruneCrashDumps(20);
  if (const char *selftest = std::getenv("AL_CRASH_DUMP_SELFTEST"); selftest != nullptr && selftest[0] == '1') {
    RunCrashDumpSelfTest();
  }
#endif
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
  HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
  if (hOut != INVALID_HANDLE_VALUE) {
    DWORD mode = 0;
    if (GetConsoleMode(hOut, &mode)) {
      mode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
      SetConsoleMode(hOut, mode);
    }
  }
  HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
  if (hErr != INVALID_HANDLE_VALUE) {
    DWORD mode = 0;
    if (GetConsoleMode(hErr, &mode)) {
      mode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
      SetConsoleMode(hErr, mode);
    }
  }
#endif
#ifdef _WIN32
  SetUnhandledExceptionFilter(HandleCrash);
#endif
  // Everything from here on runs inside a top-level envelope: startup
  // (options, SFX extraction, compile, VM construction, module preload),
  // the run itself and the scope-exit teardown. An escaping exception must
  // surface as a reported error with a clean non-zero exit - never as an
  // unhandled abort with no diagnostic.
  try {
    // Cheap probe before any dispatch: does this binary carry a self-extract
    // payload? A packed app owns its whole argument surface -- the reserved
    // interpreter words `run` and `--capability-scan` are plain app arguments
    // there (forwarded verbatim to the embedded program, per the packed-app
    // contract), so dispatching them before the probe would let
    // `myapp run /tmp/evil.al` execute an arbitrary script outside the
    // embedded bundle. Plain interpreter runs pay a 96-byte tail read and
    // dispatch the reserved words below; a packed binary that is also missing
    // a positional script argument is valid (POSIX argp would otherwise print
    // usage and exit).
    std::string sfxSelfExe = sfx::SelfExePath();
    bool isSfxBinary = sfx::DetectSfxTrailer(sfxSelfExe);
    if (!isSfxBinary) {
      // `al --capability-scan` static pre-scan: print the capability manifest
      // for the given scripts before anything runs (agent hosts generate
      // --allow-* arguments or a human reviews the list).
      if (argc > 1 && strcmp(argv[1], "--capability-scan") == 0) {
        return lang::cli::RunCapabilityScan(argc - 2, argv + 2);
      }
      // `al run` subcommand: structured execution output for agent hosts
      // (diagnostics + streams + exit code + events in one JSON envelope).
      // Dispatched before option parsing; everything after `run` belongs to
      // the subcommand.
      if (argc > 1 && strcmp(argv[1], "run") == 0) {
        return lang::cli::RunRunCommand(argc - 2, argv + 2);
      }
    }
    struct arguments args = GetOptions(argc, argv, isSfxBinary);
    if (!args.watchdogDump.empty() && args.watchdogDump != "full" && args.watchdogDump != "metadata" &&
        args.watchdogDump != "off") {
      std::fprintf(stderr, "al: --watchdog-dump: invalid mode '%s' (want full|metadata|off)\n",
                   args.watchdogDump.c_str());
      return EXIT_FAILURE;
    }
    if (!args.tmpRoot.empty()) {
      std::error_code tmpEc;
      fs::create_directories(args.tmpRoot, tmpEc);
      if (tmpEc) {
        std::fprintf(stderr, "al: --tmp-root: cannot create '%s': %s\n", args.tmpRoot.c_str(), tmpEc.message().c_str());
        return EXIT_FAILURE;
      }
    }
    if (!args.cacheRoot.empty()) {
      std::error_code cacheEc;
      fs::create_directories(args.cacheRoot, cacheEc);
      if (cacheEc) {
        std::fprintf(stderr, "al: --bytecode-cache-dir: cannot create '%s': %s\n", args.cacheRoot.c_str(),
                     cacheEc.message().c_str());
        return EXIT_FAILURE;
      }
      compiler::SetModuleCacheRoot(args.cacheRoot);
    }
#if !defined(_WIN32)
    if (args.verifyMode || !args.sandboxOs.empty()) {
      struct rlimit coreLimit;
      coreLimit.rlim_cur = 0;
      coreLimit.rlim_max = 0;
      setrlimit(RLIMIT_CORE, &coreLimit);
    }
#endif
    if (!args.sandboxOs.empty()) {
      lang::cli::SandboxPolicy sandboxPolicy;
      std::string sandboxErr;
      if (!lang::cli::LoadSandboxPolicy(args.sandboxOs, &sandboxPolicy, &sandboxErr)) {
        std::fprintf(stderr, "al: sandbox-os: %s\n", sandboxErr.c_str());
        const std::string details = lang::cli::SandboxStatusJson("sandbox_failed", sandboxErr);
        lang::cli::WriteStartupEvent(args.eventFd, "sandbox_failed", "SANDBOX_FAILED", details);
        return EXIT_FAILURE;
      }
#if defined(_WIN32)
      if (!lang::cli::IsAppContainerProcess()) {
        // A process cannot enter an AppContainer: this unsandboxed process
        // turns into the launcher, grants the policy paths and relaunches
        // the interpreter inside the container. It never runs script code,
        // so a launcher failure exits instead of falling back.
        const int childExit =
          lang::cli::RunSandboxLauncher(args.sandboxOs, args.scriptFile, args.eventFd, argc, argv, &sandboxErr);
        if (childExit < 0) {
          std::fprintf(stderr, "al: sandbox-os: %s (launcher exit %d)\n", sandboxErr.c_str(), childExit);
          const std::string failedDetails = lang::cli::SandboxStatusJson("sandbox_failed", sandboxErr);
          lang::cli::WriteStartupEvent(args.eventFd, "sandbox_failed", "SANDBOX_FAILED", failedDetails);
          return EXIT_FAILURE;
        }
        return childExit;
      }
      // Sandboxed child: the container is already enforced by the process
      // token; nothing to apply, the run publishes the summary and continues.
#else
      if (!lang::cli::ApplySandboxPolicy(sandboxPolicy, &sandboxErr)) {
        std::fprintf(stderr, "al: sandbox-os: %s\n", sandboxErr.c_str());
        const std::string details = lang::cli::SandboxStatusJson("sandbox_failed", sandboxErr);
        lang::cli::WriteStartupEvent(args.eventFd, "sandbox_failed", "SANDBOX_FAILED", details);
        return EXIT_FAILURE;
      }
#endif
      args.sandboxSummaryJson =
        lang::cli::SandboxSummaryJson(sandboxPolicy, lang::cli::SandboxBackendName(), "applied");
      const std::string details =
        lang::cli::SandboxStatusJson("applied", lang::cli::SandboxBackendName() + ":" + args.sandboxOs);
      lang::cli::WriteStartupEvent(args.eventFd, "sandbox_applied", "SANDBOX_APPLIED", details);
    }
    // Diagnostic stream valve (--stdout-diagnostics): must land before any
    // compile/cache/VM path that can render a diagnostic.
    if (args.stdoutDiagnostics) {
      lang::frontend::SetDiagOutputStream(&std::cout);
    }

    LOG_D << "scriptFile: " << args.scriptFile << ", " << args.lex << ", " << args.parse << ", " << args.compile << ", "
          << args.silent << ", " << args.interpret << ", " << args.output;

    // --- Distribution lifecycle (--install / --uninstall / --version) ---
    // Terminal actions: they never run a program or create a bundle, so they
    // dispatch before every script/branch path. The packed-app parser only
    // sets one of them and keeps every other token as an app argument, so a
    // program argument alongside the flag cannot reach this point.
    if (args.installApp || args.uninstallApp || args.versionApp) {
      if (args.installApp && args.uninstallApp) {
        std::cerr << "--install and --uninstall are mutually exclusive" << std::endl;
        return EXIT_FAILURE;
      }
      if (args.codeString != nullptr || strcmp(args.scriptFile, "?") != 0) {
        std::cerr << "--install/--uninstall take no program argument" << std::endl;
        return EXIT_FAILURE;
      }
      if (args.versionApp) {
        sfx::SfxTrailer trailer;
        std::string tag = "app";
        std::string ver = "dev";
        if (sfx::ReadSfxTrailer(sfxSelfExe, trailer)) {
          if (!trailer.appTag.empty()) {
            tag = trailer.appTag;
          }
          if (!trailer.appVersion.empty()) {
            ver = trailer.appVersion;
          }
        }
        std::cout << tag << " " << ver << std::endl;
        return EXIT_SUCCESS;
      }
      return args.installApp ? appinstall::DoInstall(sfxSelfExe) : appinstall::DoUninstall(sfxSelfExe);
    }

    // Register built-in native classes (must happen before cache check and VM construction).
    native::RegisterException();

    // --- Self-extracting single-file app branch ---
    // Runs only when the trailer is present and no script/code argument was
    // given: everything after `--` is forwarded to the embedded program as
    // script options. Validate + extract into the content-addressed cache, then
    // run the bundle from the extraction root.
    if (isSfxBinary && args.interpret && args.codeString == nullptr && strcmp(args.scriptFile, "?") == 0) {
      std::string extractRoot;
      std::string sfxErr;
      if (!sfx::ExtractIfNeeded(sfxSelfExe, extractRoot, sfxErr)) {
        std::cerr << "invalid self-extracting executable: " << sfxErr << std::endl;
        return EXIT_FAILURE;
      }
      // Re-validate ownership immediately before loading: the check-then-use
      // window on a shared cache root is narrowed to the span between this
      // check and the bundle open, and a directory swapped in by another
      // account after extraction is refused here instead of executed.
      if (!sfx::SfxCacheDirOwnedByCurrentUser(extractRoot)) {
        std::cerr << "invalid self-extracting executable: extraction cache entry is not owned by this account"
                  << std::endl;
        return EXIT_FAILURE;
      }
      // Windows: LoadLibrary does not search a dependent DLL's own directory,
      // so the extraction root must be on PATH for bundled DLL dependencies.
      sfx::PrependPathEnv(extractRoot);
      // Advertise the deployment form to the embedded program through the
      // environment: the runner injects the trailer's app tag and release
      // string so apps can tailor UI (e.g. About hints and the shown version)
      // to the packed single-file form without a dedicated runtime probe.
      // Injection overwrites any inherited value.
      sfx::SfxTrailer trailer;
      if (sfx::ReadSfxTrailer(sfxSelfExe, trailer)) {
#ifdef _WIN32
        SetEnvironmentVariableA("AL_APP_TAG", trailer.appTag.c_str());
        SetEnvironmentVariableA("AL_APP_VERSION", trailer.appVersion.c_str());
        SetEnvironmentVariableA("AL_APP_DIR", extractRoot.c_str());
#else
        setenv("AL_APP_TAG", trailer.appTag.c_str(), 1);
        setenv("AL_APP_VERSION", trailer.appVersion.c_str(), 1);
        setenv("AL_APP_DIR", extractRoot.c_str(), 1);
#endif
      }
      LOG_D << "SFX payload ready at: " << extractRoot;
      LoadedModules loaded = LoadBundleModules(extractRoot, args);
      ExecuteLoadedModulesAt(loaded, args.scriptOpts, extractRoot + "/main.alc", args);
      return 0;
    }

    // No entry program. Two shapes reach this point: the interpreter was
    // invoked with no positional token at all (start the REPL - the boot
    // every mainstream interpreter uses for a bare invocation), or a
    // value-taking option consumed the script token in its space form
    // (`--allow-net app.al` leaves no script). A real misplaced script is
    // visible as the raw last argv token ending in an existing .al path;
    // that shape keeps the placement guidance, everything else boots the
    // REPL through the code-string entry. The shipped stdlib module
    // bin/../lib/repl hosts the loop, so the boot resolves from any working
    // directory; capability gating applies unchanged (--no-eval or a gated
    // run without --allow-eval is refused by the module's own startup probe
    // with usage guidance).
    if (args.codeString == nullptr && strcmp(args.scriptFile, "?") == 0) {
      bool misplacedScript = lastRawArg.size() >= 3 && lastRawArg.compare(lastRawArg.size() - 3, 3, ".al") == 0;
      if (misplacedScript) {
        try {
          misplacedScript = fs::exists(lastRawArg);
        } catch (...) {
          misplacedScript = false;
        }
      }
      if (misplacedScript) {
        std::cerr << "al: no script given" << std::endl;
        std::cerr << "A value-taking option binds the token after it (--allow-net app.al passes app.al to the option)."
                  << std::endl;
        std::cerr << "Put the script after the last option or use the '=' form: --allow-net= app.al" << std::endl;
        std::cerr << "Try `al --help' or `al --usage' for more information." << std::endl;
        return EXIT_FAILURE;
      }
      args.codeString = "import repl/repl\nrepl.Main()\n";
    }

    // Determine input source: code string or file
    std::string filename;
    bool usingCodeString = (args.codeString != nullptr);
    if (usingCodeString) {
      filename = "<code-string>";
      StoreSource(filename, args.codeString);
    }

    // Timing instrumentation
    auto tStart = std::chrono::high_resolution_clock::now();
    auto tLexerStart = tStart;
    auto tLexerEnd = tStart;
    auto tParserStart = tStart;
    auto tParserEnd = tStart;
    auto tCompilerStart = tStart;
    auto tCompilerEnd = tStart;
    auto tVmStart = tStart;
    auto tVmEnd = tStart;
    auto tCacheStart = tStart;
    auto tCacheEnd = tStart;

    // Auto-detect: if --code not explicitly used, check if args[0] is a file
    bool isAlcFile = false;
    bool isAlbBundle = false;
    if (!usingCodeString) {
      const std::string arg0 = args.scriptFile;
      // Check for .alc bytecode cache file
      isAlcFile = (arg0.size() >= 4 && arg0.substr(arg0.size() - 4) == ".alc");
      if (args.fromCache && !isAlcFile) {
        // --from-cache forces .alc mode for any file
        isAlcFile = true;
      }
      // Check for .alb bundle directory
      if (!isAlcFile) {
        try {
          isAlbBundle = fs::is_directory(arg0) && fs::exists(fs::path(arg0) / "manifest.alb");
        } catch (...) {
          isAlbBundle = false;
        }
      }
      // If it ends with .al OR exists as a file, treat as source file
      bool isFile = (arg0.size() >= 3 && arg0.substr(arg0.size() - 3) == ".al");
      if (!isFile && !isAlcFile && !isAlbBundle) {
        try {
          isFile = fs::exists(arg0);
        } catch (...) {
          isFile = false;
        }
      }
      if (!isFile && !isAlcFile && !isAlbBundle) {
        // Treat as code string
        usingCodeString = true;
        args.codeString = args.scriptFile;
        filename = "<code-string>";
      }
    }

    // Resolve filename for file input
    if (!usingCodeString) {
      const std::string filenameArg = args.scriptFile;
      const auto path = fs::path(filenameArg);
      try {
        filename = fs::canonical(path).string();
      } catch (fs::filesystem_error &ex) {
        // Diagnostic render: the diagnostic stream (stderr by default).
        *lang::frontend::DiagOutputStream() << "wrong path: " << path << std::endl;
        exit(EXIT_FAILURE);
      }
    }

    // Extract module name from filename (for cache).
    // fs::path().stem() handles both '/' and '\' separators, so the basename is
    // the same on every platform even when filename is a Windows backslash path.
    std::string mainModuleName;
    if (!usingCodeString) {
      mainModuleName = fs::path(filename).stem().string();
    }

    // --- Standalone .alc execution ---
    if (isAlcFile && args.interpret) {
      LoadedModules loaded = LoadAlcWithDependencies(filename, args);
      ExecuteLoadedModules(loaded, args.scriptOpts, filename, args);
      return 0;
    }

    // --- Bundle execution (.alb directory) ---
    if (isAlbBundle && args.interpret) {
      LoadedModules loaded = LoadBundleModules(filename, args);
      ExecuteLoadedModules(loaded, args.scriptOpts, filename, args);
      return 0;
    }

    // Bytecode caching variables
    std::vector<compiler::Code> cachedCodes;
    std::vector<compiler::CachedDiagnostic> cachedDiagnostics;
    compiler::CachedHeader cachedHeader;
    bool useMainCache = false;
    compiler::BytecodeCache mainCache;
    std::string cachePath;

    if (!usingCodeString && args.bytecodeCache && args.interpret) {
      // Check cache BEFORE running lexer/parser/compiler
      std::string entryDir = fs::path(filename).parent_path().string();
      cachePath = mainCache.GetCachePath(mainModuleName, filename, entryDir);
      if (mainCache.IsValid(cachePath, filename, false, entryDir)) {
        tCacheStart = std::chrono::high_resolution_clock::now();
        if (mainCache.Load(cachePath, cachedCodes, cachedHeader, &cachedDiagnostics)) {
          useMainCache = true;
          tCacheEnd = std::chrono::high_resolution_clock::now();
          // Replay the compile diagnostics the fresh compile emitted:
          // a cache hit must print the same warnings the compile would have.
          // The source must be readable for the caret layout; ReportWarning's
          // own suppression env still applies.
          if (std::filesystem::exists(filename)) {
            for (const auto &diag : cachedDiagnostics) {
              ReportWarning(diag.filename, static_cast<int>(diag.line), static_cast<int>(diag.col),
                            static_cast<int>(diag.colLen), diag.message);
            }
          }
          LOG_D << "Loaded main program from cache: " << cachePath;
        }
      }
    }

    lexer::Lexer *lexer = nullptr;
    parser::Parser *parser = nullptr;
    compiler::Compiler *compiler = nullptr;

    // Compile phases (skip if using cache)
    if (!useMainCache) {
      // Lexer phase
      tLexerStart = std::chrono::high_resolution_clock::now();
      if (usingCodeString) {
        lexer = new lexer::Lexer(args.codeString);
      } else {
        lexer = new lexer::Lexer(filename);
      }

      if (args.lex && !args.silent) {
        lexer->Dump();
      }
      tLexerEnd = std::chrono::high_resolution_clock::now();

      // Parser phase
      tParserStart = tLexerEnd;
      parser = new parser::Parser(lexer);
      parser->ParseCode();
      tParserEnd = std::chrono::high_resolution_clock::now();

      if (args.parse && !args.silent) {
        parser->DumpAst();
      }

      // Compiler phase
      tCompilerStart = tParserEnd;
      // Code-string runs have no entry directory: module caches would land
      // in the process cwd and drift with it, so they run cache-less.
      compiler::Compiler::SetBytecodeCacheEnabled(args.bytecodeCache && !usingCodeString);
      compiler = new compiler::Compiler(parser);
      compiler->Compile();
      tCompilerEnd = std::chrono::high_resolution_clock::now();

      if (args.compile && !args.silent) {
        compiler->Dump();
      }

      // Save to cache (if not using cache, create new cache)
      if (!usingCodeString && args.bytecodeCache && compiler != nullptr) {
        std::string entryDir = fs::path(filename).parent_path().string();
        std::string saveCachePath = mainCache.GetCachePath(mainModuleName, filename, entryDir);
        const std::vector<compiler::Code> codesSnapshot(compiler->codes().begin(), compiler->codes().end());
        compiler::CacheDepContext depContext;
        depContext.entryDir = entryDir;
        depContext.closureEntries = &compiler->moduleClosureEntries();
        mainCache.Save(saveCachePath, codesSnapshot, mainModuleName, filename, compiler->warnings(), depContext);
        LOG_D << "Saved main program to cache: " << saveCachePath;
      }
    } else {
      // Using cache - dump cached bytecode if requested
      if (args.compile && !args.silent) {
        compiler::BytecodeCache::Dump(cachedCodes, cachedHeader.moduleName);

        // Dump transitive module caches via BFS walk using dependency list
        std::unordered_set<std::string> dumpedModules;
        dumpedModules.insert(cachedHeader.moduleName);
        std::vector<std::string> dumpQueue = cachedHeader.dependencies;

        parser::ModuleLoader moduleLoader;
        while (!dumpQueue.empty()) {
          std::string modName = dumpQueue.back();
          dumpQueue.pop_back();
          if (dumpedModules.count(modName)) {
            continue;
          }
          dumpedModules.insert(modName);

          compiler::BytecodeCache modCache;
          std::vector<compiler::Code> modCodes;
          compiler::CachedHeader modHeader;
          std::string modCachePath;
          // Find the .al source file to derive the .alc cache path
          std::string modAlPath = moduleLoader.FindAlModuleFile(modName, cachedHeader.sourcePath);
          if (modAlPath.empty()) {
            // Entry-escaped module: anchor under the cached main's entry dir.
            modAlPath =
              compiler::ResolveEntryModuleFile(modName, fs::path(cachedHeader.sourcePath).parent_path().string());
          }
          if (modAlPath.empty()) {
            continue;
          }
          modCachePath =
            modCache.GetCachePath(modName, modAlPath, fs::path(cachedHeader.sourcePath).parent_path().string());
          if (modCache.IsValid(modCachePath, modAlPath, false,
                               fs::path(cachedHeader.sourcePath).parent_path().string()) &&
              modCache.Load(modCachePath, modCodes, modHeader)) {
            compiler::BytecodeCache::Dump(modCodes, modName);
            // Add this module's dependencies to the queue
            for (const auto &dep : modHeader.dependencies) {
              if (!dumpedModules.count(dep)) {
                dumpQueue.push_back(dep);
              }
            }
          }
        }
      }
    }

    // --- Bundle creation (--bundle) ---
    // Shares the packer's BuildBundleDir (module-name validation + error
    // handling included); the old inline copy had neither.
    if (args.createBundle && compiler != nullptr) {
      std::string bundleDir = args.bundleOutput ? args.bundleOutput : (mainModuleName + ".alb");
      std::string bundleErr;
      size_t moduleCount = 0;
      if (!pack::BuildBundleDir(compiler, mainModuleName, bundleDir, bundleErr, &moduleCount)) {
        std::cerr << "" << bundleErr << std::endl;
        delete lexer;
        delete parser;
        delete compiler;
        return EXIT_FAILURE;
      }

      std::cout << "Bundle created: " << bundleDir << " (" << moduleCount << " modules)" << std::endl;

      // Clean up and exit
      delete lexer;
      delete parser;
      delete compiler;
      return EXIT_SUCCESS;
    }

    // --- Single-file app packing (--pack) ---
    // Implies bundle compilation (BuildBundleDir runs inside PackApp); the
    // packed image carries the interpreter + bundle + native-library closure.
    if (args.packApp && compiler != nullptr) {
      std::string packOutput = (args.output != nullptr && strcmp(args.output, "?") != 0) ? args.output : mainModuleName;
      int packRc = pack::PackApp(compiler, mainModuleName, filename, packOutput, args.packLibs, args.packDirs,
                                 args.silent, args.appTag == nullptr ? std::string() : std::string(args.appTag),
                                 args.appVersion == nullptr ? std::string() : std::string(args.appVersion));
      delete lexer;
      delete parser;
      delete compiler;
      return packRc;
    }

    // VM execution
    if (args.interpret) {
      tVmStart = tCompilerEnd;
      auto tVmConstructStart = tVmStart;

      // Use cachedCodes or compiler codes
      const std::vector<compiler::Code> codesToRun =
        useMainCache ? cachedCodes : std::vector<compiler::Code>(compiler->codes().begin(), compiler->codes().end());

      // Pass correct filename to VM
      std::string vmFilename = useMainCache ? cachedHeader.sourcePath : filename;
      auto vm = vm::VM(codesToRun, vmFilename);
      if (!useMainCache && compiler != nullptr) {
        vm.PreLoadModules(compiler->moduleCodesMap());
      }
      ApplyCapabilityPolicy(vm, args);
      vm.SetScriptOpts(args.scriptOpts);
      vm.SetScriptFilename(vmFilename);
      vm.SetJitEnabled(args.jitEnabled);
      vm.SetJitDump(args.jitDump);
      auto tVmConstructEnd = std::chrono::high_resolution_clock::now();
      lang::cli::VerifyControlServer verifyControl;
      if (args.verifyMode && !args.verifyControl.empty()) {
        std::string controlErr;
        if (!verifyControl.Start(&vm, args.verifyControl, &controlErr)) {
          std::fprintf(stderr, "al verify: %s\n", controlErr.c_str());
          return EXIT_FAILURE;
        }
      }
      vm.Run();
      verifyControl.Stop();
      auto tVmRunEnd = std::chrono::high_resolution_clock::now();
      tVmEnd = tVmRunEnd;

      // Refcount balance report (AL_REF_BALANCE_REPORT=1, test invariant):
      // the per-node ref ledger is final once Run returns. Print every hot
      // node whose ref and unref counts diverge - a churn node that took
      // hundreds of refs and released a different number carries a lost
      // reference (the premature-free family). The test driver spawns the
      // workload as a child with this flag and asserts an empty report.
      // Stop the workers and close the deferred-release books first: container
      // structs detached since the last drain still hold their element pins
      // (nested structures cascade one level per drain), which would otherwise
      // read as lost references.
      if (std::getenv("AL_REF_BALANCE_REPORT") != nullptr) {
        vm.PrepareRefcountLedgerReport();
        lang::vm::memdbg::DumpRefBalanceReport();
      }

      // Print detailed timing if requested
      if (args.timing) {
        auto tEnd = tVmEnd;
        double lexerMs = useMainCache ? 0.0 : ToMs(tLexerEnd - tLexerStart);
        double parserMs = useMainCache ? 0.0 : ToMs(tParserEnd - tParserStart);
        double compilerMs = useMainCache ? 0.0 : ToMs(tCompilerEnd - tCompilerStart);
        double cacheLoadMs = useMainCache ? ToMs(tCacheEnd - tCacheStart) : 0.0;
        double vmConstructMs = ToMs(tVmConstructEnd - tVmConstructStart);
        double vmRunMs = ToMs(tVmRunEnd - tVmConstructEnd);
        double vmTotalMs = ToMs(tVmEnd - tVmStart);
        double totalMs = ToMs(tEnd - tStart);
        double startupMs = ToMs(tLexerStart - tStart);

        std::cout << "\n=== Phase Timing Report ===\n";
        std::cout << "Startup (before lexer): " << startupMs << " ms (" << (startupMs / totalMs * 100) << "%)\n";
        if (useMainCache) {
          std::cout << "Cache Load:  " << cacheLoadMs << " ms (" << (cacheLoadMs / totalMs * 100) << "%)\n";
        } else {
          std::cout << "Lexer:    " << lexerMs << " ms (" << (lexerMs / totalMs * 100) << "%)\n";
          std::cout << "Parser:   " << parserMs << " ms (" << (parserMs / totalMs * 100) << "%)\n";
          std::cout << "Compiler: " << compilerMs << " ms (" << (compilerMs / totalMs * 100) << "%)\n";
        }
        std::cout << "VM Construct: " << vmConstructMs << " ms (" << (vmConstructMs / totalMs * 100) << "%)\n";
        std::cout << "VM Run:       " << vmRunMs << " ms (" << (vmRunMs / totalMs * 100) << "%)\n";
        std::cout << "VM Total:     " << vmTotalMs << " ms (" << (vmTotalMs / totalMs * 100) << "%)\n";
        std::cout << "Total:    " << totalMs << " ms\n";
        std::cout << "===========================\n";
      }
    } else if (args.timing) {
      // Print timing for non-interpret mode
      auto tEnd = tCompilerEnd;
      double lexerMs = useMainCache ? 0.0 : ToMs(tLexerEnd - tLexerStart);
      double parserMs = useMainCache ? 0.0 : ToMs(tParserEnd - tParserStart);
      double compilerMs = useMainCache ? 0.0 : ToMs(tCompilerEnd - tCompilerStart);
      double cacheLoadMs = useMainCache ? ToMs(tCacheEnd - tCacheStart) : 0.0;
      double totalMs = ToMs(tEnd - tStart);
      double startupMs = ToMs(tLexerStart - tStart);

      std::cout << "\n=== Phase Timing Report ===\n";
      std::cout << "Startup (before lexer): " << startupMs << " ms (" << (startupMs / totalMs * 100) << "%)\n";
      if (useMainCache) {
        std::cout << "Cache Load:  " << cacheLoadMs << " ms (" << (cacheLoadMs / totalMs * 100) << "%)\n";
      } else {
        std::cout << "Lexer:    " << lexerMs << " ms (" << (lexerMs / totalMs * 100) << "%)\n";
        std::cout << "Parser:   " << parserMs << " ms (" << (parserMs / totalMs * 100) << "%)\n";
        std::cout << "Compiler: " << compilerMs << " ms (" << (compilerMs / totalMs * 100) << "%)\n";
      }
      std::cout << "Total:    " << totalMs << " ms\n";
      std::cout << "===========================\n";
    }

    // Clean up (parser before lexer: some Name expressions reference Token strings)
    if (parser != nullptr) {
      delete parser;
    }
    if (lexer != nullptr) {
      delete lexer;
    }
    if (compiler != nullptr) {
      delete compiler;
    }
    return 0;
  } catch (const lang::vm::Exception &e) {
    // ALang error escaping the envelope outside Run's own handling (e.g.
    // ImportError during module preload): report in the standard shape and
    // fail cleanly - locals destruct through the unwind.
    std::string fn = !e.filename().empty() ? e.filename() : std::string("main");
    ::ReportException(fn, static_cast<int>(e.lineno()), e.colStart(), e.colLen(), e.className(), e.what());
    return EXIT_FAILURE;
  } catch (const frontend::FrontendFatal &) {
    // Containerized frontend fatal (lexer/parser/compiler): the diagnostic
    // already went to stdout at the raise site (no diagnostic sink is
    // attached in CLI mode). Mirror the historical exit(EXIT_FAILURE)
    // without a second report; must precede the std::exception arm.
    return EXIT_FAILURE;
  } catch (const std::exception &e) {
    std::fprintf(stderr, "fatal: %s\n", e.what());
    return EXIT_FAILURE;
  } catch (...) {
    std::fprintf(stderr, "fatal: unknown error\n");
    return EXIT_FAILURE;
  }
}