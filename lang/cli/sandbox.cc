#include "sandbox.h"

#include <cJSON.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <fstream>
#include <memory>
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
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/seccomp.h>
#include <net/if.h>
#include <sched.h>
#include <sys/mount.h>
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

// Writes one text line to a procfs file of this process.
bool WriteProcSelf(const char *file, const std::string &text) {
  const std::string path = std::string("/proc/self/") + file;
  int fd = open(path.c_str(), O_WRONLY | O_CLOEXEC);
  if (fd < 0) {
    return false;
  }
  const ssize_t written = write(fd, text.data(), text.size());
  close(fd);
  return written == static_cast<ssize_t>(text.size());
}

// Brings the loopback interface of the current network namespace up. A
// fresh namespace holds exactly one interface, lo, and it starts down; the
// request travels over rtnetlink and needs CAP_NET_ADMIN in the namespace's
// owning user namespace, which the process holds right after it created
// both.
bool BringLoopbackUp(std::string *error) {
  const int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (fd < 0) {
    if (error != nullptr) {
      *error = "cannot open the netlink socket for the loopback interface";
    }
    return false;
  }
  struct {
    nlmsghdr header;
    ifinfomsg info;
    char attrs[32];
  } request{};
  request.header.nlmsg_len = NLMSG_LENGTH(sizeof(ifinfomsg));
  request.header.nlmsg_type = RTM_NEWLINK;
  request.header.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
  request.header.nlmsg_seq = 1;
  request.info.ifi_family = AF_UNSPEC;
  request.info.ifi_index = static_cast<int>(if_nametoindex("lo"));
  request.info.ifi_flags = IFF_UP;
  request.info.ifi_change = IFF_UP;
  bool up = request.info.ifi_index != 0 &&
            send(fd, &request, request.header.nlmsg_len, 0) == static_cast<ssize_t>(request.header.nlmsg_len);
  if (up) {
    // The kernel answers with NLMSG_ERROR, whose error field is 0 on success.
    char buffer[4096];
    for (;;) {
      const ssize_t got = recv(fd, buffer, sizeof(buffer), 0);
      if (got < 0) {
        if (errno == EINTR) {
          continue;
        }
        up = false;
        break;
      }
      const auto *header = reinterpret_cast<const nlmsghdr *>(buffer);
      if (header->nlmsg_type == NLMSG_ERROR) {
        const auto *verdict = reinterpret_cast<const nlmsgerr *>(NLMSG_DATA(header));
        up = verdict->error == 0;
        break;
      }
      if ((header->nlmsg_flags & NLM_F_MULTI) == 0) {
        break;
      }
    }
  }
  close(fd);
  if (!up && error != nullptr) {
    *error = "cannot bring the loopback interface of the network namespace up";
  }
  return up;
}

// Hides the display server sockets from the process: an empty tmpfs covers
// the X11 socket directory and a non-socket file covers the Wayland socket,
// both private to the mount namespace the process just entered, so the host
// and every other process keep their view. Landlock does not mediate the
// connect on a filesystem Unix socket, which makes the mount the only way to
// keep a display-withheld program from the server.
bool HideDisplaySockets(std::string *error) {
  if (mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0) {
    if (error != nullptr) {
      *error = "cannot make the mounts private for the display-withheld sandbox";
    }
    return false;
  }
  const char *displayEnv = getenv("DISPLAY");
  if (displayEnv != nullptr && displayEnv[0] != '\0' && access("/tmp/.X11-unix", F_OK) == 0 &&
      mount("tmpfs", "/tmp/.X11-unix", "tmpfs", MS_NOSUID | MS_NODEV, "mode=0755") != 0) {
    if (error != nullptr) {
      *error = std::string("cannot hide the X11 socket directory (") + strerror(errno) + ")";
    }
    return false;
  }
  const char *waylandEnv = getenv("WAYLAND_DISPLAY");
  if (waylandEnv != nullptr && waylandEnv[0] != '\0') {
    const char *xdgRuntime = getenv("XDG_RUNTIME_DIR");
    const std::string runtimeDir = (xdgRuntime != nullptr && xdgRuntime[0] != '\0') ? xdgRuntime : "/run/user";
    const std::string socketPath = runtimeDir + "/" + waylandEnv;
    if (access(socketPath.c_str(), F_OK) == 0 &&
        mount("/dev/null", socketPath.c_str(), nullptr, MS_BIND, nullptr) != 0) {
      if (error != nullptr) {
        *error = std::string("cannot hide the Wayland socket (") + strerror(errno) + ")";
      }
      return false;
    }
  }
  return true;
}

// Moves the calling process into a user namespace plus the namespaces asked
// for: a network namespace the user namespace owns, a mount namespace, or
// both. The user namespace is what makes the others available without
// privileges; the identity maps keep the process working on its own files
// as before. Unix-domain sockets on the filesystem and the standard
// descriptors are unaffected, so the verify control channel and the
// permission broker keep working; loopback TCP and abstract Unix sockets do
// not cross a network namespace boundary.
bool EnterSandboxNamespaces(bool network, bool mounts, std::string *error) {
  // The identity has to be read before the switch: inside the fresh
  // namespace an unmapped process reports the overflow ids.
  const uid_t uid = getuid();
  const gid_t gid = getgid();
  int flags = CLONE_NEWUSER;
  if (network) {
    flags |= CLONE_NEWNET;
  }
  if (mounts) {
    flags |= CLONE_NEWNS;
  }
  if (unshare(flags) != 0) {
    if (error != nullptr) {
      *error = std::string("cannot create the sandbox namespaces (") + strerror(errno) +
               "); unprivileged user namespaces must be allowed on this host";
    }
    return false;
  }
  // The group map needs the setgroups door closed first; a kernel without
  // the file accepts the map directly.
  if (!WriteProcSelf("setgroups", "deny") && access("/proc/self/setgroups", F_OK) == 0) {
    if (error != nullptr) {
      *error = "cannot close the setgroups door of the user namespace";
    }
    return false;
  }
  if (!WriteProcSelf("uid_map", "0 " + std::to_string(static_cast<long>(uid)) + " 1") ||
      !WriteProcSelf("gid_map", "0 " + std::to_string(static_cast<long>(gid)) + " 1")) {
    if (error != nullptr) {
      *error = "cannot write the identity maps of the user namespace";
    }
    return false;
  }
  return true;
}
#endif

}  // namespace

namespace {

// RAII over a parsed cJSON document.
struct CjsonDocument {
  cJSON *root;
  explicit CjsonDocument(cJSON *parsed) : root(parsed) {}
  ~CjsonDocument() { cJSON_Delete(root); }
};

// True when two entries of the object share a key: cJSON keeps duplicates,
// and a policy that repeats a key is ambiguous, not additive.
bool HasDuplicateKeys(const cJSON *object) {
  for (const cJSON *a = object->child; a != nullptr; a = a->next) {
    for (const cJSON *b = a->next; b != nullptr; b = b->next) {
      if (a->string != nullptr && b->string != nullptr && std::strcmp(a->string, b->string) == 0) {
        return true;
      }
    }
  }
  return false;
}

// True when every key of the object is one of the known names; unknown keys
// are a fail-closed error, never ignored input.
bool HasOnlyKnownKeys(const cJSON *object, const char *const *names) {
  for (const cJSON *item = object->child; item != nullptr; item = item->next) {
    bool known = false;
    for (size_t i = 0; names[i] != nullptr; ++i) {
      if (item->string != nullptr && std::strcmp(item->string, names[i]) == 0) {
        known = true;
        break;
      }
    }
    if (!known) {
      return false;
    }
  }
  return true;
}

// One string or an array of strings: both forms name one or more paths.
bool ParseStringOrArray(const cJSON *item, std::vector<std::string> *out, const char *what, std::string *error) {
  if (cJSON_IsString(item)) {
    out->push_back(item->valuestring != nullptr ? item->valuestring : "");
    return true;
  }
  if (cJSON_IsArray(item)) {
    cJSON *entry = nullptr;
    cJSON_ArrayForEach(entry, item) {
      if (!cJSON_IsString(entry)) {
        if (error != nullptr) {
          *error = std::string("sandbox policy: ") + what + " must be an array of strings";
        }
        return false;
      }
      out->push_back(entry->valuestring != nullptr ? entry->valuestring : "");
    }
    return true;
  }
  if (error != nullptr) {
    *error = std::string("sandbox policy: ") + what + " must be a string or an array of strings";
  }
  return false;
}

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
  // The whole document must be one JSON object: a policy file with trailing
  // garbage or a truncated write is a fail-closed error, never a partial
  // run. The parse end carries the rule (the vendored parser's
  // null-termination flag mis-rejects whole-buffer documents), so trailing
  // content is rejected here past optional whitespace.
  const char *parseEnd = nullptr;
  CjsonDocument document(cJSON_ParseWithLengthOpts(text.data(), text.size(), &parseEnd, false));
  if (document.root == nullptr) {
    if (error != nullptr) {
      *error = "sandbox policy: not valid JSON (" +
               (cJSON_GetErrorPtr() != nullptr ? std::string(cJSON_GetErrorPtr()) : std::string("parse failed")) + ")";
    }
    return false;
  }
  if (parseEnd != nullptr) {
    const char *tail = parseEnd;
    while (tail < text.data() + text.size() &&
           (*tail == ' ' || *tail == '\t' || *tail == '\n' || *tail == '\r' || *tail == '\f' || *tail == '\v')) {
      ++tail;
    }
    if (tail != text.data() + text.size()) {
      if (error != nullptr) {
        *error = "sandbox policy: trailing content after the policy document";
      }
      return false;
    }
  }
  if (!cJSON_IsObject(document.root) || document.root->child == nullptr) {
    if (error != nullptr) {
      *error = "sandbox policy: the document must be a JSON object";
    }
    return false;
  }
  if (HasDuplicateKeys(document.root)) {
    if (error != nullptr) {
      *error = "sandbox policy: duplicate key";
    }
    return false;
  }
  static const char *const kTopLevelKeys[] = {"version", "fs", "exec", "net", "display", nullptr};
  if (!HasOnlyKnownKeys(document.root, kTopLevelKeys)) {
    if (error != nullptr) {
      *error = "sandbox policy: unknown key (version, fs, exec, net, display are the accepted keys)";
    }
    return false;
  }
  const cJSON *version = cJSON_GetObjectItem(document.root, "version");
  if (version == nullptr) {
    if (error != nullptr) {
      *error = "sandbox policy: missing version";
    }
    return false;
  }
  if (!cJSON_IsNumber(version) || version->valuedouble != 1.0) {
    if (error != nullptr) {
      *error = "sandbox policy: unsupported version";
    }
    return false;
  }
  out->version = 1;
  const cJSON *fs = cJSON_GetObjectItem(document.root, "fs");
  if (fs != nullptr) {
    if (!cJSON_IsObject(fs)) {
      if (error != nullptr) {
        *error = "sandbox policy: fs must be an object";
      }
      return false;
    }
    if (HasDuplicateKeys(fs)) {
      if (error != nullptr) {
        *error = "sandbox policy: duplicate key in fs";
      }
      return false;
    }
    static const char *const kFsKeys[] = {"read", "write", "deny", nullptr};
    if (!HasOnlyKnownKeys(fs, kFsKeys)) {
      if (error != nullptr) {
        *error = "sandbox policy: unknown key in fs (read, write, deny are the accepted keys)";
      }
      return false;
    }
    const cJSON *read = cJSON_GetObjectItem(fs, "read");
    if (read != nullptr && !ParseStringOrArray(read, &out->fsRead, "fs.read", error)) {
      return false;
    }
    const cJSON *write = cJSON_GetObjectItem(fs, "write");
    if (write != nullptr && !ParseStringOrArray(write, &out->fsWrite, "fs.write", error)) {
      return false;
    }
    const cJSON *deny = cJSON_GetObjectItem(fs, "deny");
    if (deny != nullptr && !ParseStringOrArray(deny, &out->fsDeny, "fs.deny", error)) {
      return false;
    }
  }
  const cJSON *exec = cJSON_GetObjectItem(document.root, "exec");
  if (exec != nullptr && !ParseStringOrArray(exec, &out->execAllow, "exec", error)) {
    return false;
  }
  const cJSON *net = cJSON_GetObjectItem(document.root, "net");
  if (net != nullptr) {
    if (!cJSON_IsString(net) || net->valuestring == nullptr) {
      if (error != nullptr) {
        *error = "sandbox policy: net must be a string";
      }
      return false;
    }
    out->net = net->valuestring;
    if (out->net != "none" && out->net != "loopback" && out->net != "all") {
      if (error != nullptr) {
        *error = "sandbox policy: unsupported net mode '" + out->net + "'";
      }
      return false;
    }
  }
  const cJSON *display = cJSON_GetObjectItem(document.root, "display");
  if (display != nullptr) {
    if (!cJSON_IsBool(display)) {
      if (error != nullptr) {
        *error = "sandbox policy: display must be true or false";
      }
      return false;
    }
    out->display = cJSON_IsTrue(display) != 0;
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
      // servers on the loopback addresses. The SBPL ip filter accepts
      // "*"/"localhost"/IPv4 literals as the host; "localhost" covers both
      // 127.0.0.1 and ::1, so the IPv6 loopback is allowed as well. Binding
      // the wildcard address still succeeds under these rules - the kernel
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
  if (policy.net != "none" && policy.net != "all" && policy.net != "loopback") {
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
  // Loopback-only networking is a network namespace that holds nothing but
  // the loopback interface: every other address is unreachable by
  // construction, where Landlock's TCP rules are port-based and cannot
  // scope a rule to the loopback addresses.
  // A withheld display hides the display server's sockets behind a mount
  // namespace. The X server also listens on an abstract Unix socket, which
  // kernels before ABI v6 cannot deny on their own; there a network
  // namespace keeps it out of reach whenever the policy does not need the
  // host network.
  const char *displayEnv = getenv("DISPLAY");
  const char *waylandEnv = getenv("WAYLAND_DISPLAY");
  const bool hasX11 = displayEnv != nullptr && displayEnv[0] != '\0';
  const bool hasWayland = waylandEnv != nullptr && waylandEnv[0] != '\0';
  const bool hideDisplay = !policy.display && (hasX11 || hasWayland);
  bool networkNamespace = policy.net == "loopback";
  bool mountNamespace = false;
  if (hideDisplay) {
    mountNamespace = true;
    if (abi < 6 && policy.net != "all") {
      networkNamespace = true;
    }
  }
  if (networkNamespace || mountNamespace) {
    if (!EnterSandboxNamespaces(networkNamespace, mountNamespace, error)) {
      return false;
    }
    if (networkNamespace && policy.net == "loopback" && !BringLoopbackUp(error)) {
      return false;
    }
    if (mountNamespace && !HideDisplaySockets(error)) {
      return false;
    }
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
  // A withheld display also closes the abstract Unix socket scope on kernels
  // that know it (ABI v6), which keeps the X server's abstract listener out
  // of reach while the host network stays available.
  struct landlock_ruleset_attr attr{};
#ifdef LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET
  if (hideDisplay && abi >= 6) {
    attr.scoped = LANDLOCK_SCOPE_ABSTRACT_UNIX_SOCKET;
  }
#endif
  // Access rights above ABI v1 (REFER: cross-directory rename/link) are only
  // known to kernels that advertise them; naming them otherwise fails the
  // ruleset creation, so the handled set is masked per ABI.
  uint64_t referAccess = 0;
  if (abi >= 2) {
    referAccess = LANDLOCK_ACCESS_FS_REFER;
  }
  // net=none: deny every non-Unix socket family through seccomp (covers UDP
  // and everything Landlock's TCP rules miss), and additionally handle the
  // Landlock TCP rules on kernels that support them. A network namespace
  // from the display withholding already leaves no interface up, so the
  // seccomp filter only adds the socket-family denial on top.
  if (policy.net == "none" && !InstallNetDenySeccomp(error)) {
    return false;
  }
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
  // Terminal infrastructure: a terminal program the host runs in a pty
  // enters raw mode through tcsetattr on the inherited tty descriptor, and
  // a sandboxed process may allocate its own pty (terminal panels). The pty
  // master device and the slave directory need read-write access in every
  // policy; without the write right the ptmx open fails and a pty cannot be
  // allocated inside the sandbox.
  // The device node is a file: Landlock rejects rights that only apply to
  // directories or executables on it, so the node gets read and write only.
  const uint64_t rwFile = LANDLOCK_ACCESS_FS_READ_FILE | LANDLOCK_ACCESS_FS_WRITE_FILE;
  for (const char *ptyPath : {"/dev/pts", "/dev/ptmx"}) {
    const bool isDirectory = strcmp(ptyPath, "/dev/pts") == 0;
    if (access(ptyPath, F_OK) == 0 && !addRule(ptyPath, isDirectory ? rw : rwFile)) {
      close(ruleset);
      if (error != nullptr) {
        *error = std::string("Landlock rule failed for the pty device path '") + ptyPath + "'";
      }
      return false;
    }
  }
  if (policy.display) {
    // The display grant adds the display server's socket directory to the
    // readable set (X11 or Wayland, whichever the environment configures).
    // Without a configured display server the grant has no target and the
    // policy fails closed instead of granting nothing silently.
    const char *xdgRuntime = getenv("XDG_RUNTIME_DIR");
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
