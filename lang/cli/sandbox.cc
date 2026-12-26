#include "sandbox.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <fstream>
#include <sstream>

#if defined(__APPLE__)
#include <fcntl.h>
#include <sandbox.h>
#include <unistd.h>
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(__linux__)
#include <cstddef>
#include <cstdint>
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>
#else
#if defined(_WIN32)
#include <io.h>
#include <process.h>
#endif
#endif

namespace lang {
namespace cli {

namespace {

std::string JsonEscape(const std::string &s) {
  std::string out;
  for (char c : s) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      default:
        out += c;
        break;
    }
  }
  return out;
}

bool ParseStringArray(const std::string &text, size_t start, size_t end, std::vector<std::string> *out,
                      std::string *error) {
  size_t i = start;
  while (i < end) {
    while (i < end && (text[i] == ' ' || text[i] == '\t' || text[i] == '\n' || text[i] == '\r' || text[i] == ',')) {
      ++i;
    }
    if (i >= end || text[i] == ']') {
      return true;
    }
    if (text[i] != '"') {
      if (error != nullptr) {
        *error = "sandbox policy: expected string in array";
      }
      return false;
    }
    ++i;
    std::string item;
    while (i < end && text[i] != '"') {
      if (text[i] == '\\' && i + 1 < end) {
        ++i;
      }
      item += text[i++];
    }
    if (i >= end) {
      if (error != nullptr) {
        *error = "sandbox policy: unterminated string";
      }
      return false;
    }
    ++i;
    out->push_back(item);
  }
  return true;
}

bool ExtractKeyValue(const std::string &text, const std::string &key, size_t begin, size_t end, size_t *vstart,
                     size_t *vend) {
  const std::string needle = "\"" + key + "\"";
  size_t pos = text.find(needle, begin);
  if (pos == std::string::npos || pos >= end) {
    return false;
  }
  pos = text.find(':', pos + needle.size());
  if (pos == std::string::npos || pos >= end) {
    return false;
  }
  ++pos;
  while (pos < end && (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\n' || text[pos] == '\r')) {
    ++pos;
  }
  if (pos >= end) {
    return false;
  }
  if (text[pos] == '[' || text[pos] == '{') {
    char open = text[pos];
    char close = open == '[' ? ']' : '}';
    int depth = 0;
    bool inString = false;
    for (size_t i = pos; i < end; ++i) {
      char c = text[i];
      if (c == '"' && (i == 0 || text[i - 1] != '\\')) {
        inString = !inString;
      }
      if (inString) {
        continue;
      }
      if (c == open) {
        ++depth;
      } else if (c == close) {
        --depth;
        if (depth == 0) {
          *vstart = pos;
          *vend = i + 1;
          return true;
        }
      }
    }
    return false;
  }
  if (text[pos] == '"') {
    *vstart = pos;
    ++pos;
    while (pos < end && text[pos] != '"') {
      if (text[pos] == '\\' && pos + 1 < end) {
        ++pos;
      }
      ++pos;
    }
    if (pos >= end) {
      return false;
    }
    *vend = pos + 1;
    return true;
  }
  size_t e = pos;
  while (e < end && text[e] != ',' && text[e] != '}' && text[e] != '\n') {
    ++e;
  }
  *vstart = pos;
  *vend = e;
  return true;
}

bool ParseQuotedOrArray(const std::string &text, size_t start, size_t end, std::vector<std::string> *arr) {
  while (start < end && (text[start] == ' ' || text[start] == '\n' || text[start] == '\r' || text[start] == '\t')) {
    ++start;
  }
  if (start >= end) {
    return false;
  }
  if (text[start] == '[') {
    return ParseStringArray(text, start + 1, end - 1, arr, nullptr);
  }
  if (text[start] == '"') {
    std::string item;
    size_t i = start + 1;
    while (i < end && text[i] != '"') {
      if (text[i] == '\\' && i + 1 < end) {
        ++i;
      }
      item += text[i++];
    }
    arr->push_back(item);
    return true;
  }
  return false;
}

#if defined(__linux__)
// Denies the creation of any socket outside the Unix domain (AF_UNIX). The
// kernel returns EACCES from socket(2)/socketpair(2), so every network family
// (IPv4, IPv6, netlink, packet) becomes unavailable while Unix-socket IPC
// (the permission broker, the verify control channel) keeps working. Used
// for net=none wherever Landlock's TCP-only network rules cannot run.
bool InstallNetDenySeccomp(std::string *error) {
#if defined(__x86_64__)
  const uint32_t auditArch = AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
  const uint32_t auditArch = AUDIT_ARCH_AARCH64;
#else
  if (error != nullptr) {
    *error = "Linux network restriction is unavailable on this architecture";
  }
  return false;
#endif
  struct sock_filter insns[] = {
    // Unknown architectures must not be killed by the filter; the caller
    // already rejected unsupported architectures above.
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, auditArch, 1, 0),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socket, 1, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socketpair, 0, 4),
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, args[0])),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 1, 0),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | (EACCES & SECCOMP_RET_DATA)),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
  };
  struct sock_fprog prog{};
  prog.len = static_cast<unsigned short>(sizeof(insns) / sizeof(insns[0]));
  prog.filter = insns;
  if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
    if (error != nullptr) {
      *error = "cannot set no_new_privs for the network restriction";
    }
    return false;
  }
#ifdef SYS_seccomp
  if (static_cast<int>(syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog)) != 0) {
#else
  if (prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) != 0) {
#endif
    if (error != nullptr) {
      *error = "the seccomp network restriction could not be installed";
    }
    return false;
  }
  return true;
}
#endif

}  // namespace

bool LoadSandboxPolicy(const std::string &path, SandboxPolicy *out, std::string *error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (error != nullptr) {
      *error = "cannot open sandbox policy file";
    }
    return false;
  }
  std::stringstream ss;
  ss << in.rdbuf();
  const std::string text = ss.str();
  size_t vs = 0, ve = 0;
  if (!ExtractKeyValue(text, "version", 0, text.size(), &vs, &ve)) {
    if (error != nullptr) {
      *error = "sandbox policy: missing version";
    }
    return false;
  }
  int version = std::atoi(text.substr(vs, ve - vs).c_str());
  if (version != 1) {
    if (error != nullptr) {
      *error = "sandbox policy: unsupported version";
    }
    return false;
  }
  out->version = version;
  size_t fsS = 0, fsE = 0;
  if (ExtractKeyValue(text, "fs", 0, text.size(), &fsS, &fsE)) {
    size_t s = 0, e = 0;
    if (ExtractKeyValue(text, "read", fsS, fsE, &s, &e)) {
      ParseQuotedOrArray(text, s, e, &out->fsRead);
    }
    if (ExtractKeyValue(text, "write", fsS, fsE, &s, &e)) {
      ParseQuotedOrArray(text, s, e, &out->fsWrite);
    }
    if (ExtractKeyValue(text, "deny", fsS, fsE, &s, &e)) {
      ParseQuotedOrArray(text, s, e, &out->fsDeny);
    }
  }
  size_t s = 0, e = 0;
  if (ExtractKeyValue(text, "exec", 0, text.size(), &s, &e)) {
    ParseQuotedOrArray(text, s, e, &out->execAllow);
  }
  if (ExtractKeyValue(text, "net", 0, text.size(), &s, &e) && text[s] == '"') {
    out->net = text.substr(s + 1, e - s - 2);
  }
  if (out->net != "none" && out->net != "loopback" && out->net != "all") {
    if (error != nullptr) {
      *error = "sandbox policy: unsupported net mode '" + out->net + "'";
    }
    return false;
  }
  if (ExtractKeyValue(text, "display", 0, text.size(), &s, &e)) {
    std::string value = text.substr(s, e - s);
    size_t first = value.find_first_not_of(" \t\r\n");
    size_t last = value.find_last_not_of(" \t\r\n");
    value = first == std::string::npos ? "" : value.substr(first, last - first + 1);
    if (value == "true") {
      out->display = true;
    } else if (value == "false") {
      out->display = false;
    } else {
      if (error != nullptr) {
        *error = "sandbox policy: display must be true or false";
      }
      return false;
    }
  }
  if (out->fsRead.empty() && out->fsWrite.empty()) {
    if (error != nullptr) {
      *error = "sandbox policy: no filesystem rules";
    }
    return false;
  }
  return true;
}

std::string SandboxStatusJson(const char *status, const std::string &detail) {
  return std::string("{\"status\":\"") + JsonEscape(status) + "\",\"detail\":\"" + JsonEscape(detail) + "\"}";
}

std::string SandboxSummaryJson(const SandboxPolicy &policy, const std::string &backend, const std::string &status) {
  auto array = [](const std::vector<std::string> &items) {
    std::string out = "[";
    for (size_t i = 0; i < items.size(); ++i) {
      if (i > 0) {
        out += ",";
      }
      out += "\"" + JsonEscape(items[i]) + "\"";
    }
    out += "]";
    return out;
  };
  std::string out = "{";
  out += "\"status\":\"" + JsonEscape(status) + "\"";
  out += ",\"backend\":\"" + JsonEscape(backend) + "\"";
  out += ",\"version\":" + std::to_string(policy.version);
  out += ",\"net\":\"" + JsonEscape(policy.net) + "\"";
  out += ",\"display\":" + std::string(policy.display ? "true" : "false");
  out += ",\"fsRead\":" + array(policy.fsRead);
  out += ",\"fsWrite\":" + array(policy.fsWrite);
  out += ",\"fsDeny\":" + array(policy.fsDeny);
  out += ",\"exec\":" + array(policy.execAllow);
  out += "}";
  return out;
}

std::string SandboxBackendName() {
#if defined(__APPLE__)
  return "seatbelt";
#elif defined(__linux__)
  return "landlock";
#elif defined(_WIN32)
  return "windows-appcontainer";
#else
  return "unsupported";
#endif
}

void WriteStartupEvent(int fd, const char *type, const std::string &errorCode, const std::string &detailsJson) {
  if (fd < 0) {
    return;
  }
  const auto wallNs =
    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
  long pid = 0;
#if defined(_WIN32)
  pid = static_cast<long>(_getpid());
#else
  pid = static_cast<long>(getpid());
#endif
  std::string line = "{\"schemaVersion\":1,\"type\":\"" + JsonEscape(type != nullptr ? type : "") +
                     "\",\"phase\":\"startup\",\"wallNs\":" + std::to_string(wallNs) +
                     ",\"pid\":" + std::to_string(pid) + ",\"errorCode\":\"" + JsonEscape(errorCode) +
                     "\",\"details\":" + (detailsJson.empty() ? "null" : detailsJson) + "}\n";
#if defined(_WIN32)
  _write(fd, line.data(), static_cast<unsigned int>(line.size()));
#else
  size_t off = 0;
  while (off < line.size()) {
    ssize_t written = write(fd, line.data() + off, line.size() - off);
    if (written <= 0) {
      break;
    }
    off += static_cast<size_t>(written);
  }
#endif
}

bool ApplySandboxPolicy(const SandboxPolicy &policy, std::string *error) {
  if (policy.version != 1) {
    if (error != nullptr) {
      *error = "unsupported sandbox policy version";
    }
    return false;
  }
#if defined(__APPLE__)
  std::string profile = "(version 1)\n(deny default)\n";
  profile += "(allow process-fork)\n";
  // The runtime reclaims the child processes it started when the run is
  // terminated; without these two rules the sandbox itself would deny the
  // signals and the children would outlive the run.
  profile += "(allow signal (target children))\n";
  profile += "(allow signal (target same-sandbox))\n";
  profile += "(allow sysctl-read)\n";
  profile += "(allow mach-lookup)\n";
  if (policy.execAllow.empty()) {
    profile += "(allow process-exec)\n";
  } else {
    profile += "(allow process-exec";
    for (const auto &exe : policy.execAllow) {
      profile += " (literal \"" + JsonEscape(exe) + "\")";
    }
    profile += ")\n";
  }
  for (const auto &p : policy.fsRead) {
    profile += "(allow file-read* (subpath \"" + JsonEscape(p) + "\"))\n";
  }
  for (const auto &p : policy.fsWrite) {
    profile += "(allow file-write* (subpath \"" + JsonEscape(p) + "\"))\n";
  }
  for (const auto &p : policy.fsDeny) {
    profile += "(deny file-read* file-write* (subpath \"" + JsonEscape(p) + "\"))\n";
  }
  // Terminal infrastructure: a terminal program the host runs in a pty enters
  // raw mode through tcsetattr on the inherited tty descriptor, and a
  // sandboxed process may allocate its own pty (terminal panels). Both belong
  // to the verification contract, so the grants stay always-on and cover only
  // the pty/tty device nodes.
  profile += "(allow file-ioctl (tty))\n";
  profile += "(allow file-write* (regex #\"^/dev/(ptmx|ptc|ttys[0-9]+|pty[a-z0-9]+|tty[ps]?[0-9]*|tty)$\"))\n";
  if (!policy.display) {
    // Without the display grant the window services stay unreachable: the
    // explicit denies override the blanket mach-lookup allowance for exactly
    // the WindowServer connection names, so a GUI program without the grant
    // fails its window-server access instead of silently reaching it.
    profile += "(deny mach-lookup (global-name \"com.apple.windowserver\"))\n";
    profile += "(deny mach-lookup (global-name \"com.apple.windowserver.active\"))\n";
  }
  if (policy.net == "all") {
    profile += "(allow network*)\n";
  } else {
    // net=none keeps Unix-domain IPC working (the al verify control channel
    // and the permission broker travel over it): outbound connects and
    // listener binds on the Unix family. Which socket paths are reachable
    // is still bounded by the filesystem grants - a bind creates its node
    // inside the policy's writable subtrees, and connect to a path node
    // needs no file grant at all.
    profile += "(allow network-outbound (remote unix-socket))\n";
    profile += "(allow network-bind (local unix-socket))\n";
    if (policy.net == "loopback") {
      // Loopback-only networking: outbound connects and (bind+listen)
      // servers on the loopback addresses. The SBPL ip filter only accepts
      // "*"/"localhost"/IPv4 literals as the host, so IPv6 ::1 is not
      // expressible here (documented platform limitation). Binding the
      // wildcard address still succeeds under these rules - the kernel
      // checks network-bind against the requested address - but inbound
      // and outbound filters keep every reachable peer on the loopback.
      profile += "(allow network-outbound (remote ip \"localhost:*\"))\n";
      profile += "(allow network-bind (local ip \"localhost:*\"))\n";
      profile += "(allow network-inbound (local ip \"localhost:*\"))\n";
    }
  }
  char *errbuf = nullptr;
  int rc = sandbox_init(profile.c_str(), 0, &errbuf);
  if (rc != 0) {
    std::string msg = errbuf != nullptr ? errbuf : "sandbox_init failed";
    if (errbuf != nullptr) {
      sandbox_free_error(errbuf);
    }
    if (error != nullptr) {
      *error = msg;
    }
    return false;
  }
  return true;
#elif defined(__linux__)
  if (!policy.fsDeny.empty()) {
    if (error != nullptr) {
      *error = "Linux Landlock backend cannot subtract denied paths from allowed subtrees";
    }
    return false;
  }
  if (!policy.execAllow.empty()) {
    if (error != nullptr) {
      *error = "Linux Landlock backend cannot express an executable allowlist";
    }
    return false;
  }
  if (policy.net == "loopback") {
    // Landlock's network rules are TCP-port based and cannot scope a rule
    // to the loopback addresses, so loopback-only networking is not
    // expressible in this backend. Fail closed instead of silently widening
    // the grant to every address.
    if (error != nullptr) {
      *error =
        "Linux Landlock backend cannot scope TCP rules to the loopback "
        "addresses; run the workload inside a network namespace instead";
    }
    return false;
  }
  if (policy.net != "none" && policy.net != "all") {
    if (error != nullptr) {
      *error = "sandbox policy: unsupported net mode '" + policy.net + "'";
    }
    return false;
  }
  int abi = static_cast<int>(syscall(SYS_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION));
  if (abi < 1) {
    if (error != nullptr) {
      *error = "Landlock is unavailable on this kernel";
    }
    return false;
  }
  // The libc headers can describe ruleset fields that the running kernel
  // does not know; the syscall rejects a size larger than the kernel's own
  // struct. Size the attribute down to what this kernel's ABI defines (the
  // fields are appended at the end, so the size is ABI-ordered).
  size_t attrSize = sizeof(uint64_t);
  if (abi >= 4) {
    attrSize += sizeof(uint64_t);
  }
  if (abi >= 6) {
    attrSize += sizeof(uint64_t);
  }
  // Access rights above ABI v1 (REFER: cross-directory rename/link) are only
  // known to kernels that advertise them; naming them otherwise fails the
  // ruleset creation, so the handled set is masked per ABI.
  uint64_t referAccess = 0;
  if (abi >= 2) {
    referAccess = LANDLOCK_ACCESS_FS_REFER;
  }
  // net=none: deny every non-Unix socket family through seccomp (covers UDP
  // and everything Landlock's TCP rules miss), and additionally handle the
  // Landlock TCP rules on kernels that support them.
  if (policy.net == "none" && !InstallNetDenySeccomp(error)) {
    return false;
  }
  struct landlock_ruleset_attr attr{};
  attr.handled_access_fs = LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR | LANDLOCK_ACCESS_FS_EXECUTE |
                           LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_MAKE_REG |
                           LANDLOCK_ACCESS_FS_REMOVE_FILE | LANDLOCK_ACCESS_FS_REMOVE_DIR | referAccess;
#ifdef LANDLOCK_ACCESS_NET_CONNECT_TCP
  if (policy.net == "none" && abi >= 4) {
    attr.handled_access_net = LANDLOCK_ACCESS_NET_BIND_TCP | LANDLOCK_ACCESS_NET_CONNECT_TCP;
  }
#endif
  int ruleset = static_cast<int>(syscall(SYS_landlock_create_ruleset, &attr, attrSize, 0));
  if (ruleset < 0) {
    if (error != nullptr) {
      *error = "Landlock create_ruleset failed";
    }
    return false;
  }
  auto addRule = [&](const std::string &path, uint64_t access) -> bool {
    int fd = open(path.c_str(), O_PATH | O_CLOEXEC);
    if (fd < 0) {
      return false;
    }
    struct landlock_path_beneath_attr rule{};
    rule.allowed_access = access;
    rule.parent_fd = fd;
    int rc = static_cast<int>(syscall(SYS_landlock_add_rule, ruleset, LANDLOCK_RULE_PATH_BENEATH, &rule, 0));
    close(fd);
    return rc == 0;
  };
  const uint64_t ro = LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_READ_DIR | LANDLOCK_ACCESS_FS_EXECUTE;
  const uint64_t rw = ro | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_MAKE_REG |
                      LANDLOCK_ACCESS_FS_REMOVE_FILE | LANDLOCK_ACCESS_FS_REMOVE_DIR | referAccess;
  for (const auto &p : policy.fsRead) {
    if (!addRule(p, ro)) {
      close(ruleset);
      if (error != nullptr) {
        *error = "Landlock rule failed for read path '" + p + "'";
      }
      return false;
    }
  }
  for (const auto &p : policy.fsWrite) {
    if (!addRule(p, rw)) {
      close(ruleset);
      if (error != nullptr) {
        *error = "Landlock rule failed for read path '" + p + "'";
      }
      return false;
    }
  }
  if (policy.display) {
    // The display grant adds the display server's socket directory to the
    // readable set (X11 or Wayland, whichever the environment configures).
    // Without a configured display server the grant has no target and the
    // policy fails closed instead of granting nothing silently.
    const char *displayEnv = getenv("DISPLAY");
    const char *waylandEnv = getenv("WAYLAND_DISPLAY");
    const char *xdgRuntime = getenv("XDG_RUNTIME_DIR");
    const bool hasX11 = displayEnv != nullptr && displayEnv[0] != '\0';
    const bool hasWayland = waylandEnv != nullptr && waylandEnv[0] != '\0';
    if (!hasX11 && !hasWayland) {
      close(ruleset);
      if (error != nullptr) {
        *error = "Linux Landlock backend cannot express the display grant without a display server in the environment";
      }
      return false;
    }
    if (hasX11 && !addRule("/tmp/.X11-unix", ro)) {
      close(ruleset);
      if (error != nullptr) {
        *error = "Landlock display rule failed for the X11 socket directory";
      }
      return false;
    }
    if (hasWayland) {
      const char *waylandDir = (xdgRuntime != nullptr && xdgRuntime[0] != '\0') ? xdgRuntime : "/run/user";
      if (!addRule(waylandDir, ro)) {
        close(ruleset);
        if (error != nullptr) {
          *error = "Landlock display rule failed for the Wayland socket directory";
        }
        return false;
      }
    }
  }
  if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 ||
      static_cast<int>(syscall(SYS_landlock_restrict_self, ruleset, 0)) != 0) {
    close(ruleset);
    if (error != nullptr) {
      *error = "Landlock restrict_self failed";
    }
    return false;
  }
  close(ruleset);
  return true;
#else
  if (error != nullptr) {
    *error = "OS sandbox backend is not available on this platform";
  }
  return false;
#endif
}

}  // namespace cli
}  // namespace lang
