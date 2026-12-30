// Capability gate implementation: policy checks for the native-module call
// boundary and the gated builtins (design/ai_safety_plan.md). Deny entries
// always win over allow entries; audit mode records a violation line on
// stderr instead of throwing. All checks short-circuit to Allow when the
// policy is disabled (normal runs pay one branch).

#include "vm/capability.h"
#include "vm/vm.h"
#include "common/spell.h"
#include "common/json_escape.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>

#if !defined(_WIN32)
#include <unistd.h>
#include <pwd.h>
#include <sys/stat.h>
#endif

namespace lang {
namespace vm {

namespace {

// Canonical, symlink-resolved form used for every path comparison. Paths are
// resolved as far as they exist (weakly_canonical) so a deny rule on a not-
// yet-created file inside a denied directory still matches.
// u8string() yields std::u8string under the MSVC C++20 arm and std::string
// under the POSIX C++17 arm; the iterator-pair copy normalizes both to a
// narrow UTF-8 buffer.
static std::string PathU8Bytes(const std::filesystem::path &p) {
  const auto bytes = p.u8string();
  return std::string(bytes.begin(), bytes.end());
}

// Expand a leading ~ or ~user exactly the way the fs module resolves paths,
// so a gate rule and the operation it guards judge the same path string. A
// script-supplied "~/x" must not canonicalize into a literal tilde directory
// under the process cwd while the actual write lands in the real home: that
// mismatch let a grant covering the cwd authorize (and a deny rule covering
// the home fail to block) writes delivered through the tilde spelling.
// Unresolvable forms (HOME unset, unknown user) keep the literal spelling,
// which both layers then treat identically.
static void ExpandTildePrefix(std::string &path) {
  if (path.empty() || path[0] != '~') {
    return;
  }
  size_t slashPos = path.find('/');
#ifdef _WIN32
  size_t altSlash = path.find('\\');
  if (slashPos == std::string::npos || (altSlash != std::string::npos && altSlash < slashPos)) {
    slashPos = altSlash;
  }
#endif
  std::string tildePart = (slashPos == std::string::npos) ? path.substr(1) : path.substr(1, slashPos - 1);
  std::string homeDir;
  if (tildePart.empty()) {
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (home == nullptr) {
      home = getenv("USERPROFILE");
    }
#endif
    if (home != nullptr) {
      homeDir = home;
    }
  } else {
#if !defined(_WIN32)
    struct passwd pw;
    struct passwd *pwResult = nullptr;
    char buf[16384];
    if (getpwnam_r(tildePart.c_str(), &pw, buf, sizeof(buf), &pwResult) == 0 && pwResult != nullptr) {
      homeDir = pw.pw_dir;
    }
#endif
  }
  if (!homeDir.empty()) {
    path = (slashPos == std::string::npos) ? homeDir : homeDir + path.substr(slashPos);
  }
}

// Case-insensitive filesystems accept every casing of an existing path, so a
// deny rule spelled in one case must also match an operation path spelled in
// another (otherwise the rule is bypassable on macOS/Windows volumes). The
// sensitivity of the volume holding a path is probed by stat-ing the path and
// a case-flipped variant and comparing identity; the probe result is cached
// per existing directory to keep the gate path cheap.
static std::mutex g_caseProbeMutex;
static std::map<std::string, bool> g_caseInsensitiveDirs;

static std::string CaseFlip(const std::string &s) {
  std::string out = s;
  for (char &c : out) {
    unsigned char u = static_cast<unsigned char>(c);
    if (std::isalpha(u)) {
      c = std::islower(u) ? static_cast<char>(std::toupper(u)) : static_cast<char>(std::tolower(u));
    }
  }
  return out;
}

static bool DirIsCaseInsensitive(const std::string &dir) {
  {
    std::lock_guard<std::mutex> lock(g_caseProbeMutex);
    auto it = g_caseInsensitiveDirs.find(dir);
    if (it != g_caseInsensitiveDirs.end()) {
      return it->second;
    }
  }
  bool insensitive = false;
#ifdef _WIN32
  // Windows volume paths resolve case-insensitively (NTFS default).
  insensitive = true;
#else
  std::string variant = CaseFlip(dir);
  if (variant != dir) {
    struct stat orig = {};
    struct stat flipped = {};
    if (::stat(dir.c_str(), &orig) == 0 && ::stat(variant.c_str(), &flipped) == 0 && orig.st_dev == flipped.st_dev &&
        orig.st_ino == flipped.st_ino) {
      insensitive = true;
    }
  }
#endif
  std::lock_guard<std::mutex> lock(g_caseProbeMutex);
  if (g_caseInsensitiveDirs.size() > 256) {
    g_caseInsensitiveDirs.clear();
  }
  g_caseInsensitiveDirs[dir] = insensitive;
  return insensitive;
}

// Nearest existing ancestor directory of a canonical path (the probe and the
// cache key work on directories that actually exist; a path whose tail does
// not exist inherits the sensitivity of its existing prefix).
static std::string ExistingAncestorDir(const std::filesystem::path &p) {
  std::filesystem::path cur = p;
  for (int hops = 0; hops < 16 && !cur.empty(); ++hops) {
    std::error_code ec;
    if (std::filesystem::exists(cur, ec) && !ec) {
      return PathU8Bytes(cur);
    }
    std::filesystem::path parent = cur.parent_path();
    if (parent == cur) {
      break;
    }
    cur = parent;
  }
  return std::string();
}

// Fold a canonical path to lowercase when the volume holding it resolves
// paths case-insensitively. Both operation paths and stored rules run through
// this, so gate comparisons stay consistent on either volume kind.
static void FoldCaseIfInsensitive(const std::string &canonical, std::string *out) {
  if (out->empty()) {
    return;
  }
  std::string dir = ExistingAncestorDir(std::filesystem::u8path(canonical));
  if (!dir.empty() && DirIsCaseInsensitive(dir)) {
    for (char &c : *out) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
  }
}

std::string CanonicalizePath(const std::string &path) {
  if (path.empty()) {
    return path;
  }
  // Tilde expansion first, matching the fs module's path resolution: every
  // gate comparison (operation paths and stored rules) sees the same
  // expanded string the filesystem layer will act on.
  std::string expanded = path;
  ExpandTildePrefix(expanded);
  std::error_code ec;
  std::filesystem::path input = std::filesystem::u8path(expanded);
  // libstdc++'s weakly_canonical keeps a relative input relative (libc++
  // resolves it against the cwd), which breaks every prefix match against
  // the stored absolute allow/deny dirs. Resolve relative inputs against
  // the process cwd explicitly so both standard libraries agree.
  if (input.is_relative()) {
    std::error_code cwdEc;
    auto cwd = std::filesystem::current_path(cwdEc);
    if (!cwdEc) {
      input = cwd / input;
    }
  }
  auto canonical = std::filesystem::weakly_canonical(input, ec);
  std::string out;
  if (ec) {
    out = PathU8Bytes(input.lexically_normal());
  } else {
    out = PathU8Bytes(canonical);
  }
  // Directory prefixes compare with a trailing separator so /data does not
  // match /database.
  if (!out.empty() && out.back() != std::filesystem::path::preferred_separator) {
    out += std::filesystem::path::preferred_separator;
  }
  FoldCaseIfInsensitive(out, &out);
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
  // Resolve outside the lock: canonicalization does filesystem syscalls.
  const std::string canonical = CanonicalizePath(path);
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  const CapabilityPolicy &policy = capabilityPolicy_;
  // Revocation list first: a revoke narrows ungated runs too.
  for (const auto &deny : policy.fsDenyPaths) {
    if (PathPrefixMatch(canonical, deny)) {
      return CapabilityDecision::Deny;
    }
  }
  if (IsToggleRevokedUnlocked(write ? CapabilityKind::FsWrite : CapabilityKind::FsRead)) {
    return CapabilityDecision::Deny;
  }
  if (!policy.enabled || policy.allowAll || policy.doorsOpen) {
    return CapabilityDecision::Allow;
  }
  if (policy.fsAll || (write ? policy.fsWriteAll : policy.fsReadAll)) {
    return CapabilityDecision::Allow;
  }
  const auto &allowPaths = write ? policy.fsWritePaths : policy.fsReadPaths;
  for (const auto &allow : allowPaths) {
    if (PathPrefixMatch(canonical, allow)) {
      return CapabilityDecision::Allow;
    }
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

CapabilityDecision VM::CheckNetHost(const std::string &host, bool listen) {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  const CapabilityPolicy &policy = capabilityPolicy_;
  // Revocation list first.
  for (const auto &rule : policy.netDenyHosts) {
    if (HostMatch(host, rule)) {
      return CapabilityDecision::Deny;
    }
  }
  if (IsToggleRevokedUnlocked(listen ? CapabilityKind::NetListen : CapabilityKind::NetConnect)) {
    return CapabilityDecision::Deny;
  }
  if (!policy.enabled || policy.allowAll || policy.doorsOpen) {
    return CapabilityDecision::Allow;
  }
  if (policy.netAll || (listen ? policy.netListenAll : policy.netConnectAll)) {
    return CapabilityDecision::Allow;
  }
  const auto &allowHosts = listen ? policy.netListenHosts : policy.netConnectHosts;
  for (const auto &rule : allowHosts) {
    if (HostMatch(host, rule)) {
      return CapabilityDecision::Allow;
    }
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

CapabilityDecision VM::CheckUnixSocketPath(const std::string &path) {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  const CapabilityPolicy &policy = capabilityPolicy_;
  // Revocation list first.
  for (const auto &rule : policy.netDenyHosts) {
    if (rule == path) {
      return CapabilityDecision::Deny;
    }
  }
  if (IsToggleRevokedUnlocked(CapabilityKind::NetConnect)) {
    return CapabilityDecision::Deny;
  }
  if (!policy.enabled || policy.allowAll || policy.doorsOpen) {
    return CapabilityDecision::Allow;
  }
  if (policy.netAll || policy.netConnectAll) {
    return CapabilityDecision::Allow;
  }
  for (const auto &rule : policy.netConnectHosts) {
    if (rule == path) {
      return CapabilityDecision::Allow;
    }
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

// A bare-name executable rule matches the basename exactly. On Windows the
// executable name lookup ignores the .exe extension, so a rule that names the
// program without it admits the same program (cmd admits cmd.exe); file
// names are case-insensitive there.
static bool ExecutableNameMatches(const std::string &baseName, const std::string &rule) {
  if (baseName == rule) {
    return true;
  }
#ifdef _WIN32
  if (baseName.size() == rule.size() + 4 && _stricmp(baseName.c_str(), (rule + ".exe").c_str()) == 0) {
    return true;
  }
  return _stricmp(baseName.c_str(), rule.c_str()) == 0;
#else
  return false;
#endif
}

CapabilityDecision VM::CheckSpawn(const std::string &executable) {
  // Resolve the rule side to the same canonical spelling the call boundary
  // supplies: an executable path rule is canonicalized, a bare name rule
  // compares the basename.
  std::string resolved = executable;
  std::string baseName = executable;
  {
    std::error_code ec;
    std::filesystem::path p = std::filesystem::u8path(executable);
    if (!p.is_absolute()) {
      // PATH resolution for bare names is best-effort here; the gate caller
      // resolves the real executable where the OS search is available.
    }
    auto canon = std::filesystem::weakly_canonical(p, ec);
    if (!ec) {
      resolved = PathU8Bytes(canon);
    }
    baseName = p.filename().string();
  }
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  const CapabilityPolicy &policy = capabilityPolicy_;
  for (const auto &rule : policy.runDenyPaths) {
    if (PathPrefixMatch(CanonicalizePath(resolved), rule) ||
        PathU8Bytes(std::filesystem::u8path(resolved)) == PathU8Bytes(std::filesystem::u8path(rule))) {
      return CapabilityDecision::Deny;
    }
  }
  for (const auto &rule : policy.runDenyNames) {
    if (ExecutableNameMatches(baseName, rule) || resolved == rule) {
      return CapabilityDecision::Deny;
    }
  }
  if (IsToggleRevokedUnlocked(CapabilityKind::Spawn)) {
    return CapabilityDecision::Deny;
  }
  if (!policy.enabled || policy.allowAll || policy.doorsOpen) {
    return CapabilityDecision::Allow;
  }
  if (policy.spawnAllow) {
    return CapabilityDecision::Allow;
  }
  const std::string canonicalExe = CanonicalizePath(resolved);
  for (const auto &rule : policy.runAllowPaths) {
    if (PathPrefixMatch(canonicalExe, rule)) {
      return CapabilityDecision::Allow;
    }
  }
  for (const auto &rule : policy.runAllowNames) {
    if (ExecutableNameMatches(baseName, rule) || resolved == rule || executable == rule) {
      return CapabilityDecision::Allow;
    }
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

CapabilityDecision VM::CheckEnvName(const std::string &name, bool write) {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  const CapabilityPolicy &policy = capabilityPolicy_;
  // Revocation list first.
  for (const auto &rule : policy.envDenyNames) {
    if (rule == name) {
      return CapabilityDecision::Deny;
    }
  }
  if (IsToggleRevokedUnlocked(write ? CapabilityKind::EnvWrite : CapabilityKind::EnvRead)) {
    return CapabilityDecision::Deny;
  }
  if (!policy.enabled || policy.allowAll || policy.doorsOpen) {
    return CapabilityDecision::Allow;
  }
  if (policy.envAll || (write ? policy.envWriteAll : policy.envReadAll)) {
    return CapabilityDecision::Allow;
  }
  const auto &allowNames = write ? policy.envWriteNames : policy.envReadNames;
  for (const auto &rule : allowNames) {
    if (rule == name) {
      return CapabilityDecision::Allow;
    }
  }
  return policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny;
}

bool VM::MayInheritEnv(const std::string &name) {
  const CapabilityPolicy policy = SnapshotCapabilityPolicy();
  if (!policy.enabled || policy.allowAll || policy.doorsOpen || policy.auditMode) {
    return true;
  }
  if (CheckEnvName(name, false) != CapabilityDecision::Allow) {
    return false;
  }
  // An inherited variable is a value leaving the run, so an attached
  // broker judges it like an env.read; a lost broker fails closed.
  return BrokerDecide("env.read", name) != 1;
}

bool VM::IsToggleRevoked(CapabilityKind kind) const {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  return IsToggleRevokedUnlocked(kind);
}

bool VM::IsToggleRevokedUnlocked(CapabilityKind kind) const {
  for (CapabilityKind revoked : capabilityPolicy_.revokedToggles) {
    if (revoked == kind) {
      return true;
    }
  }
  return false;
}

void VM::SetCapabilityPolicy(const CapabilityPolicy &policy) {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  capabilityPolicy_ = policy;
}

CapabilityPolicy VM::SnapshotCapabilityPolicy() const {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  return capabilityPolicy_;
}

bool VM::CapabilityGateEnabled() const {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  return capabilityPolicy_.enabled && !capabilityPolicy_.allowAll;
}

bool VM::CapabilityGateActive() const {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  if (capabilityPolicy_.enabled && !capabilityPolicy_.allowAll) {
    return true;
  }
  if (maxFsWriteBytes_.load(std::memory_order_relaxed) > 0) {
    return true;
  }
  return !capabilityPolicy_.fsDenyPaths.empty() || !capabilityPolicy_.netDenyHosts.empty() ||
         !capabilityPolicy_.envDenyNames.empty() || !capabilityPolicy_.nativeDenyModules.empty() ||
         !capabilityPolicy_.revokedToggles.empty();
}

// Runtime governance setters: narrow-only, CAS-monotonic so concurrent
// lowerings from separate M:N workers can never resurrect a higher value.

bool VM::NarrowQuota(RuntimeQuota which, long ceiling) {
  std::atomic<long> *target = nullptr;
  switch (which) {
    case RuntimeQuota::OutputBytes:
      target = &maxOutputBytes_;
      break;
    case RuntimeQuota::FsWriteBytes:
      target = &maxFsWriteBytes_;
      break;
    case RuntimeQuota::Coroutines:
      target = &maxCoroutines_;
      break;
    case RuntimeQuota::HeapBytes:
      target = &maxHeapBytes_;
      break;
  }
  long current = target->load(std::memory_order_relaxed);
  for (;;) {
    if (ceiling < 1 || (current > 0 && ceiling >= current)) {
      return false;
    }
    if (target->compare_exchange_weak(current, ceiling, std::memory_order_relaxed, std::memory_order_relaxed)) {
      return true;
    }
  }
}

void VM::ShortenRunBudget(long ms) {
  const auto next = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  auto current = runBudgetDeadline_.load(std::memory_order_relaxed);
  for (;;) {
    const auto candidate = (current == std::chrono::steady_clock::time_point{} || next < current) ? next : current;
    if (runBudgetDeadline_.compare_exchange_weak(current, candidate, std::memory_order_relaxed,
                                                 std::memory_order_relaxed)) {
      return;
    }
  }
}

bool VM::LowerSliceBudget(int ms) {
  int current = coroSliceBudgetMs_.load(std::memory_order_relaxed);
  for (;;) {
    if (ms < 1 || ms >= current) {
      return false;
    }
    if (coroSliceBudgetMs_.compare_exchange_weak(current, ms, std::memory_order_relaxed, std::memory_order_relaxed)) {
      return true;
    }
  }
}

long VM::RuntimeQuotaCeiling(RuntimeQuota which) const {
  switch (which) {
    case RuntimeQuota::OutputBytes:
      return maxOutputBytes_.load(std::memory_order_relaxed);
    case RuntimeQuota::FsWriteBytes:
      return maxFsWriteBytes_.load(std::memory_order_relaxed);
    case RuntimeQuota::Coroutines:
      return maxCoroutines_.load(std::memory_order_relaxed);
    case RuntimeQuota::HeapBytes:
      return maxHeapBytes_.load(std::memory_order_relaxed);
  }
  return 0;
}

// capability.revoke backend: irreversible policy narrowing.
void VM::RevokeCapability(CapabilityKind kind, const std::string &resource) {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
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
      // Deny-list form: the module is denied even when the blanket
      // nativeAll flag or a whitelist entry would allow it (deny wins,
      // same ordering as the fs/net/env revocations). Toggle form (empty
      // resource) denies every native load.
      if (!resource.empty()) {
        capabilityPolicy_.nativeDenyModules.push_back(resource);
      } else {
        capabilityPolicy_.revokedToggles.push_back(kind);
      }
      capabilityPolicy_.enabled = true;
      break;
    default:
      capabilityPolicy_.revokedToggles.push_back(kind);
      capabilityPolicy_.enabled = true;
      break;
  }
}

CapabilityDecision VM::CheckToggle(CapabilityKind kind) {
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  const CapabilityPolicy &policy = capabilityPolicy_;
  // Revocation first: narrows ungated runs too.
  if (IsToggleRevokedUnlocked(kind)) {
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
  std::lock_guard<std::mutex> lock(capabilityMutex_);
  const CapabilityPolicy &policy = capabilityPolicy_;
  // Revocation first: the toggle form denies every native load, the
  // module-name form denies that module even when the blanket nativeAll
  // flag (or a whitelist entry) would allow it.
  if (IsToggleRevokedUnlocked(CapabilityKind::NativeLoad)) {
    return CapabilityDecision::Deny;
  }
  for (const auto &rule : policy.nativeDenyModules) {
    if (rule == moduleName) {
      return CapabilityDecision::Deny;
    }
  }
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
               CapabilityKindName(kind), JsonEscape(resource).c_str(), GetCurrentLineno());
  std::fflush(stderr);
  const std::string details = std::string("{\"capability\":\"") + CapabilityKindName(kind) + "\",\"resource\":\"" +
                              JsonEscape(resource) + "\",\"line\":" + std::to_string(GetCurrentLineno()) +
                              ",\"file\":\"" + JsonEscape(GetCurrentFileName()) + "\"}";
  EmitEvent("capability_audit", details);
}

void VM::EnforceCapability(CapabilityDecision decision, CapabilityKind kind, const std::string &resource,
                           bool spawnEvent) {
  if (decision == CapabilityDecision::Allow) {
    const std::string capName = CapabilityKindName(kind);
    const int broker = BrokerDecide(capName, resource);
    if (broker == 0) {
      return;
    }
    if (broker == 2) {
      AuditCapability(kind, resource);
      return;
    }
    decision = CapabilityDecision::Deny;
  }
  if (decision == CapabilityDecision::Audit) {
    AuditCapability(kind, resource);
    return;
  }
  const std::string capName = CapabilityKindName(kind);
  {
    const std::string details = std::string("{\"capability\":\"") + capName + "\",\"resource\":\"" +
                                JsonEscape(resource) + "\",\"line\":" + std::to_string(GetCurrentLineno()) +
                                ",\"file\":\"" + JsonEscape(GetCurrentFileName()) + "\"}";
    EmitEvent("capability_denied", details);
    if (kind == CapabilityKind::Spawn && spawnEvent) {
      EmitEvent("process_spawn_denied",
                std::string("{\"capability\":\"run.spawn\",\"resource\":\"") + JsonEscape(resource) +
                  "\",\"errorCode\":\"PROCESS_SPAWN_DENIED\",\"line\":" + std::to_string(GetCurrentLineno()) +
                  ",\"file\":\"" + JsonEscape(GetCurrentFileName()) + "\"}");
    }
  }
  throw CapabilityError(
    "capability '" + capName + "' denied for '" + resource + "' (run with the matching --allow flag)",
    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(), capName, resource);
}

// Strip a URL scheme and path, keeping host[:port]; also handles bare
// "host:port" forms. The authority may carry a userinfo prefix
// ("user:pass@host"), which is stripped before the port split: cutting the
// last colon of an unstripped authority would misread "name:pass@real-host"
// as the host "name" and authorize the connection against a host the
// transport never dials.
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
  // Userinfo is everything before the last '@' of the authority (a raw '@'
  // inside userinfo is not allowed, so the last one is the delimiter).
  const auto atPos = rest.rfind('@');
  if (atPos != std::string::npos) {
    rest = rest.substr(atPos + 1);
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

// True for the positions a process-options argument may occupy: the third
// argument of os.spawnProcess, or any of the three optional trailing
// arguments of pty.spawn (rows, cols, options).
static bool IsProcessOptionsIndex(const NativeFuncExt *ext, size_t index) {
  if (ext->capModule == "os" && ext->capFunc == "spawnProcess") {
    return index == 2;
  }
  return ext->capModule == "pty" && ext->capFunc == "spawn" && index >= 1 && index <= 3;
}

// The program an explicit shell option runs.
static std::string ShellExecutable() {
#ifdef _WIN32
  return "cmd.exe";
#else
  return "/bin/sh";
#endif
}

// Placeholder a process-options argument is rendered as when it asks for a
// shell (see ProcessOptionsAskShell).
static const char *const kShellOptionMarker = "shell";

void VM::AppendGateArg(const NativeFuncExt *ext, const Slot &arg, size_t index, std::vector<std::string> &out) {
  if (IsProcessOptionsIndex(ext, index) && ProcessOptionsAskShell(arg)) {
    out.push_back(kShellOptionMarker);
    return;
  }
  if (ext->capModule == "fs" && ext->capFunc == "watch") {
    AppendWatchGateArgs(arg, out);
    return;
  }
  const bool isArgvSpawn =
    (ext->capModule == "pty" && ext->capFunc == "spawn") || (ext->capModule == "os" && ext->capFunc == "spawn");
  if (isArgvSpawn && index == 0 && arg.IsObject() && arg.GetObject() != nullptr &&
      arg.GetObject()->listData != nullptr) {
    // The argv list contributes its executable.
    Object *obj = arg.GetObject();
    ContainerGuard containerGuard(*this);
    obj->listData->FlushIntElements();
    out.push_back(obj->listData->elements.empty() ? std::string() : ToString(obj->listData->elements[0]));
    return;
  }
  out.push_back(ToString(arg));
}

bool VM::ProcessOptionsAskShell(const Slot &options) const {
  if (!options.IsObject()) {
    return false;
  }
  Object *obj = options.GetObject();
  if (obj == nullptr || obj->dictData == nullptr) {
    return false;
  }
  VM *vm = const_cast<VM *>(this);
  ContainerGuard containerGuard(*vm);
  const Slot key = Slot::InternedString(vm->stringPool_.Intern("shell"));
  const Slot *found = obj->dictData->entries.Find(key);
  return found != nullptr && found->IsBool() && found->GetBool();
}

// Gate one native call: map (module, function) onto the capability checks.
// Args are the call's positional arguments in declaration order (keyword
// calls pass the reordered vector), rendered as strings. Unknown
// modules/functions are ungated.
void VM::GateNativeCallStr(const NativeFuncExt *ext, const std::vector<std::string> &args) {
  // The per-call write-size quota (--max-fs-bytes) is enforced by the fs
  // module itself via GetQuota("fs") right before each side effect, so one
  // implementation covers every content write: the namespace write family,
  // handle writes, and whole-tree copies. The gate layer handles
  // authorization only.
  if (ext == nullptr) {
    return;
  }
  // The gate layer runs only when a decision is possible (gate active,
  // revocation lists active, or the fs write-size quota set); the Check*
  // helpers consult the deny lists before their own enabled early-returns.
  if (!CapabilityGateActive() && !FaultActive()) {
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
  auto faultTargetAndOp = [&](std::string *op) {
    std::string target = argStr(0);
    if (mod == "fs") {
      if (fn == "open") {
        const std::string mode = argStr(1);
        const bool writeMode = mode.find('w') != std::string::npos || mode.find('a') != std::string::npos ||
                               mode.find('x') != std::string::npos || mode.find('+') != std::string::npos;
        *op = writeMode ? "fs.write" : "fs.read";
      } else {
        static const char *const kWriteFns2[] = {"writeFile",  "writeBytes", "appendFile", "removeFile",
                                                 "removeTree", "rename",     "copyFile",   "copyTree",
                                                 "mkDir",      "removeDir",  "chmod",      "touch"};
        const bool isWrite = std::find(std::begin(kWriteFns2), std::end(kWriteFns2), fn) != std::end(kWriteFns2);
        *op = isWrite ? "fs.write" : "fs.read";
      }
    } else if (mod == "socket") {
      *op = (fn == "tcpListen" || fn == "udpBind") ? "socket.listen" : "socket.connect";
    } else {
      *op = fn == "server" ? "http.listen" : "http.request";
    }
    return target;
  };
  auto injectFault = [&]() {
    if (!FaultActive()) {
      return;
    }
    if (!(mod == "fs" || mod == "socket" || mod == "http")) {
      return;
    }
    std::string op;
    const std::string target = faultTargetAndOp(&op);
    const int err = FaultCheck(op, target);
    if (err == 0) {
      return;
    }
    RuntimeError ex(std::string("injected fault (") + std::strerror(err) + ") for '" + target + "'",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    const char *className = "OSError";
    if (err == ENOENT) {
      className = "FileNotFoundError";
    } else if (err == EACCES || err == EPERM || err == EROFS) {
      className = "PermissionError";
    }
    ex.setClassName(className);
    ex.setExtAttr("errno", ExceptionAttrValue::FromInt(err));
    throw ex;
  };
  if (CapabilityGateActive() && HasEventSink()) {
    const std::string details = "{\"module\":\"" + JsonEscape(mod) + "\",\"function\":\"" + JsonEscape(fn) +
                                "\",\"file\":\"" + JsonEscape(GetCurrentFileName()) +
                                "\",\"line\":" + std::to_string(GetCurrentLineno()) + "}";
    EmitEvent("native_call_resident", details);
  }
  if (mod == "fs") {
    if (fn == "open") {
      // open is read OR write depending on the mode string: "w"/"a"/"x"
      // mutate (create/truncate/append), "r" reads, "+" modes do both. The
      // returned file handle's write methods carry no capability metadata of
      // their own, so the mode classification here is the authorization
      // point: classifying open as a plain read let a gated run holding only
      // fs.read write through the handle.
      const std::string path = argStr(0);
      const std::string mode = argStr(1);
      const bool writeMode = mode.find('w') != std::string::npos || mode.find('a') != std::string::npos ||
                             mode.find('x') != std::string::npos || mode.find('+') != std::string::npos;
      const bool readMode = mode.find('r') != std::string::npos || mode.find('+') != std::string::npos;
      if (writeMode) {
        EnforceCapability(CheckFsPath(path, true), CapabilityKind::FsWrite, path);
      }
      if (!writeMode || readMode) {
        EnforceCapability(CheckFsPath(path, false), CapabilityKind::FsRead, path);
      }
      injectFault();
      return;
    }
    // watch authorizes every root it registers (a string argument is one
    // path, a list argument expands into its elements - the expansion
    // happens in GateNativeCall before this dispatcher sees the args), so
    // every rendered argument is one root path. waitChange/unwatch touch no
    // paths.
    if (fn == "watch") {
      for (const std::string &path : args) {
        if (path.empty()) {
          continue;
        }
        EnforceCapability(CheckFsPath(path, false), CapabilityKind::FsRead, path);
      }
      injectFault();
      return;
    }
    static const char *const kReadFns[] = {"readFile", "readBytes",  "exists", "isDir", "isFile",
                                           "isLink",   "isWritable", "size",   "stat",  "realpath",
                                           "listDir",  "scanDir",    "walk"};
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
    injectFault();
    return;
  }
  if (mod == "os") {
    if (fn == "system" || fn == "popen" || fn == "popenBytes") {
      const std::string cmd = argStr(0);
      EnforceCapability(CheckSpawn(ShellExecutable()), CapabilityKind::Spawn, ShellExecutable());
      (void)cmd;
    } else if (fn == "spawn" || fn == "spawnProcess") {
      const std::string exe = argStr(0);
      EnforceCapability(CheckSpawn(exe), CapabilityKind::Spawn, exe);
      // An explicit shell option runs the command through the shell, so the
      // shell executable is judged like every other spawned program.
      if (fn == "spawnProcess" && argStr(2) == kShellOptionMarker) {
        EnforceCapability(CheckSpawn(ShellExecutable()), CapabilityKind::Spawn, ShellExecutable());
      }
    } else if (fn == "kill") {
      const std::string target = argStr(0);
      const std::string sigStr = argStr(1);
      long long sigVal = 15;
      if (!sigStr.empty()) {
        try {
          sigVal = std::stoll(sigStr);
        } catch (...) {
          sigVal = 15;
        }
      }
      long long pidVal = LLONG_MAX;
      try {
        pidVal = std::stoll(target);
      } catch (...) {
        pidVal = LLONG_MAX;
      }
      // A run may probe processes (signal 0) but never signal the interpreter
      // itself: a self-targeted real signal kills the VM and every gate-side
      // defense along with it. The refusal is structural and holds under every
      // grant and in audit mode.
      if (sigVal != 0 && pidVal == static_cast<long long>(getpid())) {
        EnforceCapability(CapabilityDecision::Deny, CapabilityKind::Spawn, "kill self", false);
      }
      // Under an enforcing capability policy a real signal, and any
      // process-group form, reaches only the child processes this run created
      // and still supervises; a pid never matches an executable rule, so the
      // managed-child check replaces the rules for that case. A signal-0
      // probe of any other process follows the executable rules like every
      // other run.spawn use. Without an enforcing policy (ordinary runs,
      // quota-only runs, doors-open mode) the executable rules alone apply.
      const CapabilityPolicy policy = SnapshotCapabilityPolicy();
      const bool enforcing = policy.enabled && !policy.allowAll && !policy.doorsOpen;
      const long long namedPid = pidVal < 0 ? -pidVal : pidVal;
      const bool managedChild =
        enforcing && namedPid > 0 && namedPid <= INT32_MAX && IsManagedProcess(static_cast<long>(namedPid));
      if (!managedChild) {
        if (enforcing && (sigVal != 0 || pidVal < 0)) {
          EnforceCapability(policy.auditMode ? CapabilityDecision::Audit : CapabilityDecision::Deny,
                            CapabilityKind::Spawn, target, false);
        } else {
          EnforceCapability(CheckSpawn(target), CapabilityKind::Spawn, target, false);
        }
      }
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
    // tmpDir/mkTmpDir/mkTmpFile stay outside the gate by contract: the
    // system scratch area is the runtime's own infrastructure zone (the
    // packer's self-extract and the crash-dump resolver use it ungated), it
    // is per-user isolated (owner-only mode on POSIX, the profile-temp ACL
    // on Windows), and the entry names cannot escape it (path separators
    // are rejected in the prefix). Gating them as fs.write would demand a
    // machine-specific allow path from every gated run.
    return;
  }
  if (mod == "socket") {
    if (fn == "tcpConnect" || fn == "dnsResolve") {
      const std::string host = HostFromEndpoint(argStr(0));
      EnforceCapability(CheckNetHost(host, false), CapabilityKind::NetConnect, host);
    } else if (fn == "unixConnect") {
      // The guarded resource is the socket path. A Unix-domain connect is
      // judged under net.connect like every other outbound connection, with
      // an exact path comparison so a path grant cannot widen into another
      // spelling on case-sensitive filesystems.
      EnforceCapability(CheckUnixSocketPath(argStr(0)), CapabilityKind::NetConnect, argStr(0));
    } else if (fn == "udpSendTo") {
      // udpSendTo(handle, data, host, port): the guarded resource is the
      // destination host in slot 2, not the bound handle in slot 0. Judging
      // the handle let destination-specific grants never match (every gated
      // send denied) and --deny-net=<host> slip through under a broad allow.
      const std::string host = HostFromEndpoint(argStr(2));
      EnforceCapability(CheckNetHost(host, false), CapabilityKind::NetConnect, host);
    } else if (fn == "tcpListen" || fn == "udpBind") {
      const std::string host = HostFromEndpoint(argStr(0));
      EnforceCapability(CheckNetHost(host.empty() ? "0.0.0.0" : host, true), CapabilityKind::NetListen,
                        host.empty() ? "0.0.0.0" : host);
    }
    injectFault();
    return;
  }
  if (mod == "http") {
    // Client verbs connect out; the judged host is the URL's host. The
    // static file helper performs no network I/O - its fs.read enforcement
    // lives at the served path inside the http module (the module computes
    // the resource from the URL, so the boundary gate cannot judge it).
    static const char *const kHttpVerbs[] = {"get", "post", "put", "delete", "patch", "head", "options"};
    if (std::find(std::begin(kHttpVerbs), std::end(kHttpVerbs), fn) != std::end(kHttpVerbs)) {
      const std::string host = HostFromEndpoint(argStr(0));
      EnforceCapability(CheckNetHost(host, false), CapabilityKind::NetConnect, host);
    } else if (fn == "server") {
      const std::string host = argStr(0);
      EnforceCapability(CheckNetHost(host.empty() ? "0.0.0.0" : host, true), CapabilityKind::NetListen,
                        host.empty() ? "0.0.0.0" : host);
    }
    injectFault();
    return;
  }
  if (mod == "pty") {
    if (fn == "spawn") {
      const std::string exe = argStr(0);
      EnforceCapability(CheckSpawn(exe), CapabilityKind::Spawn, exe);
      // The options argument follows the optional rows and cols, so the
      // shell marker may sit in any of the three positions.
      for (size_t i = 1; i <= 3; ++i) {
        if (argStr(i) == kShellOptionMarker) {
          EnforceCapability(CheckSpawn(ShellExecutable()), CapabilityKind::Spawn, ShellExecutable());
        }
      }
    }
    return;
  }
  if (mod == "signal") {
    if (fn == "enableSignals" || fn == "waitSignal") {
      // Enforce only: the signal module judges each signal name and records
      // the audit event per signal (a more precise resource than the
      // function name), so an audit-mode call logs one structured event per
      // signal instead of an extra function-name line.
      CapabilityDecision decision = CheckToggle(CapabilityKind::Signal);
      if (decision == CapabilityDecision::Deny) {
        EnforceCapability(decision, CapabilityKind::Signal, fn);
      }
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
void VM::AppendWatchGateArgs(const Slot &arg, std::vector<std::string> &out) {
  if (arg.IsObject()) {
    auto *obj = static_cast<Object *>(arg.GetPtr());
    if (obj->listData != nullptr) {
      // A list argument registers every element as its own root: expand so
      // the gate authorizes each path. Same lock discipline as the
      // interpreter's element reads.
      ContainerGuard containerGuard(*this);
      obj->listData->FlushIntElements();
      for (const Slot &elem : obj->listData->elements) {
        out.push_back(ToString(elem));
      }
      return;
    }
  }
  out.push_back(ToString(arg));
}

void VM::GateNativeCall(const NativeFuncExt *ext, const Slot *args, size_t argc) {
  if (ext == nullptr || args == nullptr) {
    return;
  }
  std::vector<std::string> strs;
  strs.reserve(argc);
  for (size_t i = 0; i < argc; ++i) {
    AppendGateArg(ext, args[i], i, strs);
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
    if (s.type == LANG_SLOT_OBJECT && s.value.ptrVal != nullptr) {
      ContainerGuard containerGuard(*this);
      Slot objSlot = Slot::MakeObject(static_cast<Object *>(s.value.ptrVal));
      AppendGateArg(ext, objSlot, static_cast<size_t>(i), strs);
      continue;
    }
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
