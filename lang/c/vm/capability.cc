// Capability gate implementation: policy checks for the native-module call
// boundary and the gated builtins (design/ai_safety_plan.md). Deny entries
// always win over allow entries; audit mode records a violation line on
// stderr instead of throwing. All checks short-circuit to Allow when the
// policy is disabled (normal runs pay one branch).

#include "vm/capability.h"
#include "vm/vm.h"
#include "common/spell.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace lang {
namespace vm {

namespace {

// Canonical, symlink-resolved form used for every path comparison. Paths are
// resolved as far as they exist (weakly_canonical) so a deny rule on a not-
// yet-created file inside a denied directory still matches.
std::string CanonicalizePath(const std::string &path) {
  if (path.empty()) {
    return path;
  }
  std::error_code ec;
  auto canonical = std::filesystem::weakly_canonical(std::filesystem::u8path(path), ec);
  if (ec) {
    return std::filesystem::path(path).lexically_normal().u8string();
  }
  std::string out = canonical.u8string();
  // Directory prefixes compare with a trailing separator so /data does not
  // match /database.
  if (!out.empty() && out.back() != std::filesystem::path::preferred_separator) {
    out += std::filesystem::path::preferred_separator;
  }
  return out;
}

bool PathPrefixMatch(const std::string &canonicalPath, const std::string &prefix) {
  if (prefix.empty()) {
    return false;
  }
  // Both sides carry the trailing separator (CanonicalizePath); the stored
  // prefix may not, so normalize here.
  std::string p = CanonicalizePath(prefix);
  return canonicalPath.compare(0, p.size(), p) == 0;
}

// Host match: exact name, or a ".suffix" entry matching any subdomain.
bool HostMatch(const std::string &host, const std::string &rule) {
  if (rule.empty()) {
    return false;
  }
  std::string h = host;
  std::string r = rule;
  for (char &c : h) {
    c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  }
  for (char &c : r) {
    c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  }
  if (h == r) {
    return true;
  }
  if (r.size() > 1 && r[0] == '.' && h.size() > r.size() && h.compare(h.size() - r.size(), r.size(), r) == 0) {
    return true;
  }
  return false;
}

}  // namespace

const char *CapabilityKindName(CapabilityKind kind) {
  switch (kind) {
    case CapabilityKind::FsRead:
      return "fs.read";
    case CapabilityKind::FsWrite:
      return "fs.write";
    case CapabilityKind::NetConnect:
      return "net.connect";
    case CapabilityKind::NetListen:
      return "net.listen";
    case CapabilityKind::EnvRead:
      return "env.read";
    case CapabilityKind::EnvWrite:
      return "env.write";
    case CapabilityKind::Spawn:
      return "run.spawn";
    case CapabilityKind::NativeLoad:
      return "native.load";
    case CapabilityKind::Eval:
      return "eval";
    case CapabilityKind::Signal:
      return "signal";
    case CapabilityKind::ExitHandler:
      return "exit.handler";
    case CapabilityKind::Terminal:
      return "terminal";
    case CapabilityKind::GcCollect:
      return "gc.collect";
  }
  return "unknown";
}

CapabilityDecision VM::CheckFsPath(const std::string &path, bool write) {
  const CapabilityPolicy &policy = capabilityPolicy_;
  const std::string canonical = CanonicalizePath(path);
  // Revocation list first: a revoke narrows ungated runs too (SPEC 27.9).
  for (const auto &deny : policy.fsDenyPaths) {
    if (PathPrefixMatch(canonical, deny)) {
      return CapabilityDecision::Deny;
    }
  }
  if (IsToggleRevoked(write ? CapabilityKind::FsWrite : CapabilityKind::FsRead)) {
    return CapabilityDecision::Deny;
  }
  if (!policy.enabled || policy.allowAll || policy.doorsOpen) {
    return CapabilityDecision::Allow;
  }
  const auto &allowPaths = write ? policy.fsWritePaths : policy.fsReadPaths;
  if (policy.fsAll) {
    return CapabilityDecision::Allow;
  }
  for (const auto &allow : allowPaths) {
    if (PathPrefixMatch(canonical, allow)) {
      return CapabilityDecision::Allow;
    }
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

CapabilityDecision VM::CheckNetHost(const std::string &host, bool listen) {
  const CapabilityPolicy &policy = capabilityPolicy_;
  // Revocation list first (SPEC 27.9).
  for (const auto &rule : policy.netDenyHosts) {
    if (HostMatch(host, rule)) {
      return CapabilityDecision::Deny;
    }
  }
  if (IsToggleRevoked(listen ? CapabilityKind::NetListen : CapabilityKind::NetConnect)) {
    return CapabilityDecision::Deny;
  }
  if (!policy.enabled || policy.allowAll || policy.doorsOpen) {
    return CapabilityDecision::Allow;
  }
  if (policy.netAll) {
    return CapabilityDecision::Allow;
  }
  for (const auto &rule : policy.netHosts) {
    if (HostMatch(host, rule)) {
      return CapabilityDecision::Allow;
    }
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

CapabilityDecision VM::CheckEnvName(const std::string &name, bool write) {
  const CapabilityPolicy &policy = capabilityPolicy_;
  // Revocation list first (SPEC 27.9).
  for (const auto &rule : policy.envDenyNames) {
    if (rule == name) {
      return CapabilityDecision::Deny;
    }
  }
  if (IsToggleRevoked(write ? CapabilityKind::EnvWrite : CapabilityKind::EnvRead)) {
    return CapabilityDecision::Deny;
  }
  if (!policy.enabled || policy.allowAll || policy.doorsOpen) {
    return CapabilityDecision::Allow;
  }
  if (policy.envAll) {
    return CapabilityDecision::Allow;
  }
  for (const auto &rule : policy.envNames) {
    if (rule == name) {
      return CapabilityDecision::Allow;
    }
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

bool VM::IsToggleRevoked(CapabilityKind kind) const {
  for (CapabilityKind revoked : capabilityPolicy_.revokedToggles) {
    if (revoked == kind) {
      return true;
    }
  }
  return false;
}

// capability.revoke backend (SPEC 27.9): irreversible policy narrowing.
void VM::RevokeCapability(CapabilityKind kind, const std::string &resource) {
  switch (kind) {
    case CapabilityKind::FsRead:
    case CapabilityKind::FsWrite:
      if (resource.empty()) {
        capabilityPolicy_.revokedToggles.push_back(kind);
      } else {
        capabilityPolicy_.fsDenyPaths.push_back(resource);
      }
      break;
    case CapabilityKind::NetConnect:
    case CapabilityKind::NetListen:
      if (resource.empty()) {
        capabilityPolicy_.revokedToggles.push_back(kind);
      } else {
        capabilityPolicy_.netDenyHosts.push_back(resource);
      }
      break;
    case CapabilityKind::EnvRead:
    case CapabilityKind::EnvWrite:
      if (resource.empty()) {
        capabilityPolicy_.revokedToggles.push_back(kind);
      } else {
        capabilityPolicy_.envDenyNames.push_back(resource);
      }
      break;
    case CapabilityKind::NativeLoad:
      capabilityPolicy_.nativeAll = false;
      if (!resource.empty()) {
        // Whitelist mode keeps only the still-allowed modules.
        auto &allowed = capabilityPolicy_.nativeModules;
        for (auto it = allowed.begin(); it != allowed.end(); ++it) {
          if (*it == resource) {
            allowed.erase(it);
            break;
          }
        }
        capabilityPolicy_.enabled = true;
      } else {
        capabilityPolicy_.revokedToggles.push_back(kind);
        capabilityPolicy_.enabled = true;
      }
      break;
    default:
      capabilityPolicy_.revokedToggles.push_back(kind);
      capabilityPolicy_.enabled = true;
      break;
  }
}

CapabilityDecision VM::CheckToggle(CapabilityKind kind) {
  const CapabilityPolicy &policy = capabilityPolicy_;
  // Revocation first (SPEC 27.9): narrows ungated runs too.
  if (IsToggleRevoked(kind)) {
    return CapabilityDecision::Deny;
  }
  if (!policy.enabled || policy.allowAll) {
    return CapabilityDecision::Allow;
  }
  // --no-eval solo mode: the resource toggles stay open, only eval is gated.
  if (policy.doorsOpen && kind != CapabilityKind::Eval) {
    return CapabilityDecision::Allow;
  }
  bool allowed = false;
  switch (kind) {
    case CapabilityKind::Spawn:
      allowed = policy.spawnAllow;
      break;
    case CapabilityKind::NativeLoad:
      allowed = policy.nativeAll;
      break;  // whitelist handled by the caller (needs the module name)
    case CapabilityKind::Eval:
      allowed = policy.evalAllow;
      break;
    case CapabilityKind::Signal:
      allowed = policy.signalAllow;
      break;
    case CapabilityKind::ExitHandler:
      allowed = policy.exitHandlerAllow;
      break;
    case CapabilityKind::Terminal:
      allowed = policy.terminalAllow;
      break;
    case CapabilityKind::GcCollect:
      allowed = policy.gcCollectAllow;
      break;
    default:
      allowed = false;
      break;
  }
  if (allowed) {
    return CapabilityDecision::Allow;
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

CapabilityDecision VM::CheckNativeModuleLoad(const std::string &moduleName) {
  const CapabilityPolicy &policy = capabilityPolicy_;
  if (!policy.enabled || policy.allowAll || policy.nativeAll || policy.doorsOpen) {
    return CapabilityDecision::Allow;
  }
  for (const auto &rule : policy.nativeModules) {
    if (rule == moduleName) {
      return CapabilityDecision::Allow;
    }
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

void VM::AuditCapability(CapabilityKind kind, const std::string &resource) {
  // One structured line per violation; agent hosts parse this stream (or the
  // al run --json events array).
  std::fprintf(stderr, "[CAPABILITY-AUDIT] {\"capability\":\"%s\",\"resource\":\"%s\",\"line\":%d}\n",
               CapabilityKindName(kind), resource.c_str(), GetCurrentLineno());
  std::fflush(stderr);
}

void VM::EnforceCapability(CapabilityDecision decision, CapabilityKind kind, const std::string &resource) {
  if (decision == CapabilityDecision::Allow) {
    return;
  }
  if (decision == CapabilityDecision::Audit) {
    AuditCapability(kind, resource);
    return;
  }
  const std::string capName = CapabilityKindName(kind);
  throw CapabilityError(
    "capability '" + capName + "' denied for '" + resource + "' (run with the matching --allow flag, spec 27)",
    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(), capName, resource);
}

// Strip a URL scheme and path, keeping host[:port]; also handles bare
// "host:port" forms.
std::string VM::HostFromEndpoint(const std::string &endpoint) {
  std::string rest = endpoint;
  const auto schemePos = rest.find("://");
  if (schemePos != std::string::npos) {
    rest = rest.substr(schemePos + 3);
  }
  const auto pathPos = rest.find_first_of("/?#");
  if (pathPos != std::string::npos) {
    rest = rest.substr(0, pathPos);
  }
  // IPv6 literal [..]: keep the bracketed form as one host token.
  if (!rest.empty() && rest[0] == '[') {
    const auto closePos = rest.find(']');
    if (closePos != std::string::npos) {
      return rest.substr(0, closePos + 1);
    }
  }
  const auto colonPos = rest.rfind(':');
  if (colonPos != std::string::npos) {
    rest = rest.substr(0, colonPos);
  }
  return rest;
}

// Gate one native call: map (module, function) onto the capability checks.
// Args are the call's positional arguments in declaration order (keyword
// calls pass the reordered vector), rendered as strings. Unknown
// modules/functions are ungated.
void VM::GateNativeCallStr(const NativeFuncExt *ext, const std::vector<std::string> &args) {
  // Per-call write-size quota (--max-fs-bytes): independent of the gate --
  // the quota applies to ungated runs too. Covers the content-carrying write
  // family (arg0 = path, arg1 = content). Oversize throws the catchable
  // BudgetExceededError (kind "fs") before any side effect.
  if (ext != nullptr && maxFsWriteBytes_ > 0 && ext->capModule == "fs") {
    static const char *const kContentFns[] = {"writeFile", "writeBytes", "appendFile"};
    const std::string &quotaFn = ext->capFunc;
    if (std::find(std::begin(kContentFns), std::end(kContentFns), quotaFn) != std::end(kContentFns) &&
        args.size() >= 2 && static_cast<long>(args[1].size()) > maxFsWriteBytes_) {
      throw BudgetExceededError("fs write size exceeds the budget (--max-fs-bytes)", GetCurrentFileName(),
                                GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(), "fs");
    }
  }
  if (ext == nullptr) {
    return;
  }
  // The gate layer runs only when a decision is possible (gate active,
  // revocation lists active, or the fs write-size quota set); the Check*
  // helpers consult the deny lists before their own enabled early-returns.
  if (!CapabilityGateActive()) {
    return;
  }
  // Re-dispatch of a yielded native call (the async-I/O completion path):
  // the capability decision was made on the first dispatch, and auditing or
  // denying the completion resume would double-count one operation.
  if (E().currentCoro_ != nullptr && E().currentCoro_->coroResumingNative) {
    return;
  }
  const std::string &mod = ext->capModule;
  const std::string &fn = ext->capFunc;
  auto argStr = [&args](size_t idx) -> std::string {
    if (idx >= args.size()) {
      return "";
    }
    return args[idx];
  };

  if (mod == "fs") {
    static const char *const kReadFns[] = {"open",     "readFile", "readBytes",  "exists", "isDir",
                                           "isFile",   "isLink",   "isWritable", "size",   "stat",
                                           "realpath", "listDir",  "scanDir",    "walk"};
    static const char *const kWriteFns[] = {"writeFile",  "writeBytes", "appendFile", "removeFile",
                                            "removeTree", "rename",     "copyFile",   "copyTree",
                                            "mkDir",      "removeDir",  "chmod",      "touch"};
    bool isRead = std::find(std::begin(kReadFns), std::end(kReadFns), fn) != std::end(kReadFns);
    bool isWrite = std::find(std::begin(kWriteFns), std::end(kWriteFns), fn) != std::end(kWriteFns);
    if (isRead) {
      const std::string path = argStr(0);
      EnforceCapability(CheckFsPath(path, false), CapabilityKind::FsRead, path);
    } else if (isWrite) {
      for (size_t i = 0; i < 2; ++i) {
        const std::string path = argStr(i);
        if (path.empty() || (fn != "rename" && fn != "copyFile" && fn != "copyTree" && i == 1)) {
          break;  // destination arg only for the two-path operations
        }
        EnforceCapability(CheckFsPath(path, true), CapabilityKind::FsWrite, path);
      }
    }
    return;
  }
  if (mod == "os") {
    if (fn == "system" || fn == "popen" || fn == "popenBytes" || fn == "spawn") {
      const std::string cmd = argStr(0);
      EnforceCapability(CheckToggle(CapabilityKind::Spawn), CapabilityKind::Spawn, cmd);
    } else if (fn == "kill") {
      const std::string target = argStr(0);
      EnforceCapability(CheckToggle(CapabilityKind::Spawn), CapabilityKind::Spawn, "kill " + target);
    } else if (fn == "setEnv" || fn == "unsetEnv") {
      const std::string name = argStr(0);
      EnforceCapability(CheckEnvName(name, true), CapabilityKind::EnvWrite, name);
    } else if (fn == "getEnv") {
      const std::string name = argStr(0);
      EnforceCapability(CheckEnvName(name, false), CapabilityKind::EnvRead, name);
    } else if (fn == "chDir" || fn == "chmod") {
      const std::string path = argStr(0);
      EnforceCapability(CheckFsPath(path, true), CapabilityKind::FsWrite, path);
    }
    return;
  }
  if (mod == "socket") {
    if (fn == "tcpConnect" || fn == "dnsResolve" || fn == "udpSendTo") {
      const std::string host = HostFromEndpoint(argStr(0));
      EnforceCapability(CheckNetHost(host, false), CapabilityKind::NetConnect, host);
    } else if (fn == "tcpListen" || fn == "udpBind") {
      const std::string host = HostFromEndpoint(argStr(0));
      EnforceCapability(CheckNetHost(host.empty() ? "0.0.0.0" : host, true), CapabilityKind::NetListen,
                        host.empty() ? "0.0.0.0" : host);
    }
    return;
  }
  if (mod == "http") {
    static const char *const kHttpVerbs[] = {"get", "post", "put", "delete", "patch", "head", "options", "staticFile"};
    if (std::find(std::begin(kHttpVerbs), std::end(kHttpVerbs), fn) != std::end(kHttpVerbs)) {
      const std::string host = HostFromEndpoint(argStr(0));
      EnforceCapability(CheckNetHost(host, false), CapabilityKind::NetConnect, host);
    } else if (fn == "server") {
      const std::string host = argStr(0);
      EnforceCapability(CheckNetHost(host.empty() ? "0.0.0.0" : host, true), CapabilityKind::NetListen,
                        host.empty() ? "0.0.0.0" : host);
    }
    return;
  }
  if (mod == "pty") {
    if (fn == "spawn") {
      const std::string cmd = argStr(0);
      EnforceCapability(CheckToggle(CapabilityKind::Spawn), CapabilityKind::Spawn, cmd);
    }
    return;
  }
  if (mod == "signal") {
    if (fn == "enableSignals" || fn == "waitSignal") {
      EnforceCapability(CheckToggle(CapabilityKind::Signal), CapabilityKind::Signal, fn);
    }
    return;
  }
  if (mod == "debug") {
    if (fn == "printExpr" || fn == "setHook") {
      EnforceCapability(CheckToggle(CapabilityKind::Eval), CapabilityKind::Eval, fn);
    }
    return;
  }
  if (mod == "gc") {
    if (fn == "collect") {
      EnforceCapability(CheckToggle(CapabilityKind::GcCollect), CapabilityKind::GcCollect, fn);
    }
    return;
  }
}

// Slot-flavored entry: render each VM slot through ToString (full fidelity
// for URLs, paths, and numbers alike).
void VM::GateNativeCall(const NativeFuncExt *ext, const Slot *args, size_t argc) {
  if (ext == nullptr || args == nullptr) {
    return;
  }
  std::vector<std::string> strs;
  strs.reserve(argc);
  for (size_t i = 0; i < argc; ++i) {
    strs.push_back(ToString(args[i]));
  }
  GateNativeCallStr(ext, strs);
}

// LangSlot-flavored entry used by the positional native call sites.
void VM::GateNativeCall(const NativeFuncExt *ext, const LangSlot *langArgs, int argc) {
  if (ext == nullptr || langArgs == nullptr) {
    return;
  }
  std::vector<std::string> strs;
  strs.reserve(static_cast<size_t>(argc));
  for (int i = 0; i < argc; ++i) {
    const LangSlot &s = langArgs[i];
    switch (s.type) {
      case LANG_SLOT_STRING:
        strs.push_back(std::string(s.value.strVal, s.strLen));
        break;
      case LANG_SLOT_INT:
        strs.push_back(std::to_string(s.value.intVal));
        break;
      case LANG_SLOT_FLOAT:
        strs.push_back(std::to_string(s.value.floatVal));
        break;
      case LANG_SLOT_BOOL:
        strs.push_back(s.value.boolVal ? "true" : "false");
        break;
      default:
        strs.push_back("");
        break;
    }
  }
  GateNativeCallStr(ext, strs);
}

}  // namespace vm
}  // namespace lang
