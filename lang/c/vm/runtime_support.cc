// Verification runtime support: host-driven clock, VM-local random source,
// verification roots, structured events, policy snapshot and fault injection.
#include "vm/vm.h"
#include "vm/event_loop.h"
#include "vm/capability.h"
#include "compiler/cache/module_path.h"
#include "common/json_escape.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>

#if defined(_WIN32)
#include <io.h>
#include <process.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

namespace lang {
namespace vm {

namespace {

std::string JsonStringArray(const std::vector<std::string> &items) {
  std::string out = "[";
  for (size_t i = 0; i < items.size(); ++i) {
    if (i > 0) {
      out += ",";
    }
    out += JsonString(items[i]);
  }
  out += "]";
  return out;
}

std::string JsonBoolArray(const std::vector<CapabilityKind> &items) {
  std::string out = "[";
  for (size_t i = 0; i < items.size(); ++i) {
    if (i > 0) {
      out += ",";
    }
    out += JsonString(CapabilityKindName(items[i]));
  }
  out += "]";
  return out;
}

bool ExtractJsonValue(const std::string &json, const std::string &key, std::string *raw) {
  const std::string needle = "\"" + key + "\"";
  size_t pos = 0;
  while ((pos = json.find(needle, pos)) != std::string::npos) {
    size_t colon = pos + needle.size();
    while (colon < json.size() && (json[colon] == ' ' || json[colon] == '\t' || json[colon] == '\n')) {
      ++colon;
    }
    if (colon >= json.size() || json[colon] != ':') {
      pos += needle.size();
      continue;
    }
    ++colon;
    while (colon < json.size() && (json[colon] == ' ' || json[colon] == '\t' || json[colon] == '\n')) {
      ++colon;
    }
    if (colon >= json.size()) {
      return false;
    }
    size_t end = colon;
    if (json[colon] == '"') {
      end = colon + 1;
      while (end < json.size()) {
        if (json[end] == '\\' && end + 1 < json.size()) {
          end += 2;
          continue;
        }
        if (json[end] == '"') {
          ++end;
          break;
        }
        ++end;
      }
      *raw = json.substr(colon, end - colon);
      return true;
    }
    if (json[colon] == '[' || json[colon] == '{') {
      char open = json[colon];
      char close = open == '[' ? ']' : '}';
      int depth = 0;
      bool inString = false;
      for (end = colon; end < json.size(); ++end) {
        char c = json[end];
        if (c == '"' && (end == 0 || json[end - 1] != '\\')) {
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
            ++end;
            break;
          }
        }
      }
      *raw = json.substr(colon, end - colon);
      return true;
    }
    while (end < json.size() && json[end] != ',' && json[end] != '}' && json[end] != ' ' && json[end] != '\n' &&
           json[end] != '\r' && json[end] != '\t') {
      ++end;
    }
    *raw = json.substr(colon, end - colon);
    return true;
  }
  return false;
}

std::string EventErrorCode(const std::string &type, const std::string &details) {
  std::string explicitCode;
  if (ExtractJsonValue(details, "errorCode", &explicitCode) && explicitCode.size() >= 2 && explicitCode[0] == '"') {
    return explicitCode;
  }
  std::string code;
  if (type == "capability_denied") {
    code = "CAPABILITY_DENIED";
  } else if (type == "capability_audit") {
    code = "CAPABILITY_AUDIT";
  } else if (type == "budget_exceeded") {
    code = "BUDGET_EXCEEDED";
  } else if (type == "fault_injected") {
    code = "FAULT_INJECTED";
  } else if (type == "process_spawn_denied") {
    code = "PROCESS_SPAWN_DENIED";
  } else if (type == "process_reap_failed") {
    code = "PROCESS_REAP_FAILED";
  } else if (type == "sandbox_failed") {
    code = "SANDBOX_FAILED";
  } else if (type == "sandbox_applied") {
    code = "SANDBOX_APPLIED";
  } else if (type == "signal_protected") {
    code = "SIGNAL_PROTECTED";
  } else if (type == "exit_forced") {
    code = "EXIT_FORCED";
  } else if (type == "exit_handler_timeout") {
    code = "EXIT_HANDLER_TIMEOUT";
  } else if (type == "watchdog_termination") {
    code = "WATCHDOG_TERMINATION";
  } else if (type == "uncaught_exception") {
    code = "UNCAUGHT_EXCEPTION";
  } else if (type == "coro_fault") {
    code = "CORO_FAULT";
  } else if (type == "broker_lost") {
    code = "BROKER_LOST";
  } else if (type == "quota_changed") {
    code = "QUOTA_CHANGED";
  } else if (type == "policy_narrowed") {
    code = "POLICY_NARROWED";
  } else {
    for (char c : type) {
      code += static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : (c == '_' ? '_' : c));
    }
  }
  return JsonString(code);
}

std::string JsonOrNull(const std::string &details, const char *key) {
  std::string value;
  if (ExtractJsonValue(details, key, &value)) {
    return value;
  }
  return "null";
}

std::string EventPhase(const std::string &type, const std::string &details) {
  std::string raw;
  if (ExtractJsonValue(details, "phase", &raw) && raw.size() >= 2 && raw[0] == '"') {
    return raw;
  }
  if (type.rfind("process_", 0) == 0) {
    return JsonString("process");
  }
  if (type == "policy_effective" || type == "sandbox_applied" || type == "sandbox_failed") {
    return JsonString("startup");
  }
  return JsonString("run");
}

std::string MakeSessionId() {
  static std::mutex mu;
  static std::mt19937_64 rng(std::random_device{}());
  static uint64_t counter = 0;
  std::lock_guard<std::mutex> lock(mu);
  char buf[64];
  uint64_t seq = ++counter;
  uint64_t r = rng();
#if defined(_WIN32)
  unsigned long pid = static_cast<unsigned long>(_getpid());
#else
  unsigned long pid = static_cast<unsigned long>(getpid());
#endif
  std::snprintf(buf, sizeof(buf), "%lx-%llx-%llx", pid, static_cast<unsigned long long>(r),
                static_cast<unsigned long long>(seq));
  return std::string(buf);
}

bool HasJsonTrue(const std::string &response, const char *key) {
  const std::string k(key);
  return response.find("\"" + k + "\":true") != std::string::npos ||
         response.find("\"" + k + "\": true") != std::string::npos;
}

bool HasJsonFalse(const std::string &response, const char *key) {
  const std::string k(key);
  return response.find("\"" + k + "\":false") != std::string::npos ||
         response.find("\"" + k + "\": false") != std::string::npos;
}

bool HasJsonString(const std::string &response, const char *key, const char *value) {
  const std::string k(key);
  const std::string v(value);
  return response.find("\"" + k + "\":\"" + v + "\"") != std::string::npos ||
         response.find("\"" + k + "\": \"" + v + "\"") != std::string::npos;
}

std::string PolicyDigestHex(const std::string &body) {
  uint64_t h = 1469598103934665603ULL;
  for (unsigned char c : body) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
  return std::string(buf);
}

}  // namespace

void VM::SetVirtualClock(int64_t wallEpochNs, int64_t monoStartNs) {
  {
    std::lock_guard<std::mutex> lock(virtualClockMutex_);
    virtualClock_ = true;
    virtualWallBaseNs_ = wallEpochNs;
    virtualMonoBaseNs_ = monoStartNs;
    virtualMonoNs_.store(monoStartNs, std::memory_order_release);
  }
  if (eventLoop_ != nullptr) {
    SetEventLoopVirtual(eventLoop_, true);
    AdvanceEventLoopVirtualTime(eventLoop_, 0);
  }
}

void VM::ClearVirtualClock() {
  {
    std::lock_guard<std::mutex> lock(virtualClockMutex_);
    virtualClock_ = false;
  }
  if (eventLoop_ != nullptr) {
    SetEventLoopVirtual(eventLoop_, false);
  }
}

int64_t VM::WallNowNs() const {
  if (virtualClock_) {
    std::lock_guard<std::mutex> lock(virtualClockMutex_);
    const int64_t mono = virtualMonoNs_.load(std::memory_order_acquire);
    return virtualWallBaseNs_ + (mono - virtualMonoBaseNs_);
  }
  return static_cast<int64_t>(
    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

int64_t VM::MonotonicNowNs() const {
  if (virtualClock_) {
    return virtualMonoNs_.load(std::memory_order_acquire);
  }
  return static_cast<int64_t>(
    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void VM::AdvanceVirtualTime(int64_t ms) {
  if (!virtualClock_ || ms <= 0) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(virtualClockMutex_);
    virtualMonoNs_.fetch_add(ms * 1000000LL, std::memory_order_acq_rel);
  }
  if (eventLoop_ != nullptr) {
    AdvanceEventLoopVirtualTime(eventLoop_, static_cast<uint64_t>(ms));
  }
  virtualClockCv_.notify_all();
}

void VM::PumpVirtual() {
  if (eventLoop_ != nullptr) {
    PumpEventLoopVirtual(eventLoop_);
  }
  {
    std::lock_guard<std::mutex> lock(virtualClockMutex_);
  }
  virtualClockCv_.notify_all();
}

void VM::WaitVirtualTime(int64_t targetMonoNs) {
  if (!virtualClock_) {
    return;
  }
  std::unique_lock<std::mutex> lock(virtualClockMutex_);
  virtualClockCv_.wait(lock,
                       [this, targetMonoNs] { return virtualMonoNs_.load(std::memory_order_acquire) >= targetMonoNs; });
}

void VM::SetRandomSeed(uint64_t seed) {
  std::lock_guard<std::mutex> lock(randomMutex_);
  rng_.seed(seed);
  randomSeeded_ = true;
}

uint64_t VM::NextRandomU64() {
  std::lock_guard<std::mutex> lock(randomMutex_);
  return rng_();
}

void VM::SetTempRoot(const std::string &root) {
  std::lock_guard<std::mutex> lock(runtimeRootsMutex_);
  tempRoot_ = root;
}

std::string VM::TempRoot() const {
  std::lock_guard<std::mutex> lock(runtimeRootsMutex_);
  return tempRoot_;
}

void VM::SetCacheRoot(const std::string &root) {
  {
    std::lock_guard<std::mutex> lock(runtimeRootsMutex_);
    cacheRoot_ = root;
  }
  compiler::SetModuleCacheRoot(root);
}

std::string VM::CacheRoot() const {
  std::lock_guard<std::mutex> lock(runtimeRootsMutex_);
  return cacheRoot_;
}

void VM::EmitEvent(const std::string &type, const std::string &detailsJson) {
  int fd = -1;
  {
    std::lock_guard<std::mutex> lock(eventMutex_);
    fd = eventFd_;
  }
  if (fd < 0) {
    return;
  }
  const int64_t wallNs = WallNowNs();
  const int64_t monoNs = MonotonicNowNs();
  long pid = 0;
#if defined(_WIN32)
  pid = static_cast<long>(_getpid());
#else
  pid = static_cast<long>(getpid());
#endif
  std::string sessionId;
  {
    std::lock_guard<std::mutex> lock(sessionMutex_);
    if (sessionId_.empty()) {
      sessionId_ = MakeSessionId();
    }
    sessionId = sessionId_;
  }
  const std::string details = detailsJson.empty() ? "null" : detailsJson;
  const std::string phase = EventPhase(type, details);
  const std::string errorCode = EventErrorCode(type, details);
  const std::string capability = JsonOrNull(details, "capability");
  const std::string resource = JsonOrNull(details, "resource");
  const std::string file = JsonOrNull(details, "file");
  const std::string line = JsonOrNull(details, "line");
  const std::string coroutineId = JsonOrNull(details, "coroutineId");
  const std::string taskSource = JsonOrNull(details, "taskSource");
  const std::string processId = JsonOrNull(details, "pid");
  std::string lineOut;
  lineOut.reserve(384);
  lineOut += "{\"schemaVersion\":1,\"type\":";
  lineOut += JsonString(type);
  lineOut += ",\"phase\":";
  lineOut += phase;
  lineOut += ",\"wallNs\":";
  lineOut += std::to_string(wallNs);
  lineOut += ",\"monotonicNs\":";
  lineOut += std::to_string(monoNs);
  lineOut += ",\"pid\":";
  lineOut += std::to_string(pid);
  lineOut += ",\"sessionId\":";
  lineOut += JsonString(sessionId);
  lineOut += ",\"errorCode\":";
  lineOut += errorCode;
  lineOut += ",\"capability\":";
  lineOut += capability;
  lineOut += ",\"resource\":";
  lineOut += resource;
  lineOut += ",\"file\":";
  lineOut += file;
  lineOut += ",\"line\":";
  lineOut += line;
  lineOut += ",\"coroutineId\":";
  lineOut += coroutineId;
  lineOut += ",\"taskSource\":";
  lineOut += taskSource;
  lineOut += ",\"processId\":";
  lineOut += processId;
  lineOut += ",\"details\":";
  lineOut += details;
  lineOut += "}\n";
#if defined(_WIN32)
  _write(fd, lineOut.data(), static_cast<unsigned int>(lineOut.size()));
#else
  size_t off = 0;
  while (off < lineOut.size()) {
    ssize_t written = write(fd, lineOut.data() + off, lineOut.size() - off);
    if (written <= 0) {
      break;
    }
    off += static_cast<size_t>(written);
  }
#endif
}

void VM::EmitExceptionEvent(const std::string &type, const std::string &className, const std::string &message,
                            const std::string &file, long line, uint64_t coroId, const std::string &taskSource) {
  std::string details = "{\"exceptionType\":" + JsonString(className) + ",\"message\":" + JsonString(message) +
                        ",\"file\":" + JsonString(file) + ",\"line\":" + std::to_string(line) +
                        ",\"coroutineId\":" + std::to_string(coroId) + ",\"taskSource\":" + JsonString(taskSource) +
                        "}";
  EmitEvent(type, details);
}

void VM::AddFaultRule(const std::string &operation, const std::string &target, int err, int count, long long windowMs) {
  std::lock_guard<std::mutex> lock(faultMutex_);
  FaultRule rule;
  rule.operation = operation;
  rule.target = target;
  rule.err = err;
  rule.remaining = count;
  rule.windowMs = windowMs;
  // The window start is taken at the first check, in the clock domain the
  // run is in by then (rules arrive on the CLI before a virtual clock is
  // injected, so a startup-time stamp would mix the real and the virtual
  // domain).
  rule.startedAtNs = -1;
  faultRules_.push_back(rule);
}

int VM::FaultCheck(const std::string &operation, const std::string &target) {
  int matchedErr = 0;
  {
    std::lock_guard<std::mutex> lock(faultMutex_);
    if (faultRules_.empty()) {
      return 0;
    }
    auto matches = [](const std::string &value, const std::string &rule) {
      if (rule.empty() || rule == "*") {
        return true;
      }
      if (rule.back() == '*') {
        return value.compare(0, rule.size() - 1, rule, 0, rule.size() - 1) == 0;
      }
      return value == rule;
    };
    const int64_t nowNs = MonotonicNowNs();
    for (auto &rule : faultRules_) {
      if (rule.remaining == 0) {
        continue;
      }
      if (rule.startedAtNs < 0) {
        rule.startedAtNs = nowNs;
      }
      if (rule.windowMs > 0 && (nowNs - rule.startedAtNs) / 1000000LL > rule.windowMs) {
        rule.remaining = 0;
        continue;
      }
      if (!matches(operation, rule.operation) || !matches(target, rule.target)) {
        continue;
      }
      if (rule.remaining > 0) {
        --rule.remaining;
      }
      matchedErr = rule.err;
      break;
    }
  }
  if (matchedErr == 0) {
    return 0;
  }
  std::string details = "{\"operation\":" + JsonString(operation) + ",\"target\":" + JsonString(target) +
                        ",\"errno\":" + std::to_string(matchedErr) + ",\"source\":\"verification\"}";
  EmitEvent("fault_injected", details);
  return matchedErr;
}

void VM::RegisterManagedProcess(long pid, long pgid) {
  if (pid <= 0) {
    return;
  }
  std::lock_guard<std::mutex> lock(managedProcessMutex_);
  managedProcesses_[pid] = pgid;
#if !defined(_WIN32)
  EnsureProcessGuardian();
  if (processGuardianFd_ >= 0) {
    NotifyProcessGuardian('+', pid, pgid);
  }
#endif
}

void VM::UnregisterManagedProcess(long pid) {
  std::lock_guard<std::mutex> lock(managedProcessMutex_);
  managedProcesses_.erase(pid);
#if !defined(_WIN32)
  if (processGuardianFd_ >= 0) {
    NotifyProcessGuardian('-', pid, 0);
  }
#endif
}

bool VM::IsManagedProcess(long pid) const {
  std::lock_guard<std::mutex> lock(managedProcessMutex_);
  return managedProcesses_.find(pid) != managedProcesses_.end();
}

long VM::ManagedProcessGroup(long pid) const {
  std::lock_guard<std::mutex> lock(managedProcessMutex_);
  auto it = managedProcesses_.find(pid);
  return it != managedProcesses_.end() ? it->second : 0;
}

void VM::ReapManagedProcesses() {
#ifndef _WIN32
  std::map<long, long> processes;
  {
    std::lock_guard<std::mutex> lock(managedProcessMutex_);
    processes.swap(managedProcesses_);
  }
  for (const auto &entry : processes) {
    const long pid = entry.first;
    const long pgid = entry.second;
    if (pgid > 0) {
      kill(static_cast<pid_t>(-pgid), SIGKILL);
    }
    if (pid > 0) {
      kill(static_cast<pid_t>(pid), SIGKILL);
    }
  }
  for (const auto &entry : processes) {
    const long pid = entry.first;
    if (pid <= 0) {
      continue;
    }
    int status = 0;
    for (int attempt = 0; attempt < 8; ++attempt) {
      pid_t r = waitpid(static_cast<pid_t>(pid), &status, WNOHANG);
      if (r == static_cast<pid_t>(pid)) {
        std::string details = "{\"pid\":" + std::to_string(pid) + ",\"exitCode\":";
        if (WIFEXITED(status)) {
          details += std::to_string(WEXITSTATUS(status));
        } else if (WIFSIGNALED(status)) {
          details += std::to_string(-WTERMSIG(status));
        } else {
          details += "-1";
        }
        details += ",\"source\":\"shutdown\"}";
        EmitEvent("process_exit", details);
        break;
      }
      if (r == -1) {
        if (errno != EINTR) {
          EmitEvent("process_reap_failed",
                    "{\"pid\":" + std::to_string(pid) + ",\"errno\":" + std::to_string(errno) + "}");
        }
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
  {
    // Every entry left the registry above; the guardian drops them too so
    // its table never holds a pid the kernel may hand out again.
    std::lock_guard<std::mutex> lock(managedProcessMutex_);
    if (processGuardianFd_ >= 0) {
      for (const auto &entry : processes) {
        NotifyProcessGuardian('-', entry.first, 0);
      }
    }
  }
#endif
}

#if !defined(_WIN32)
namespace {

// A run rarely keeps this many managed processes alive at once. A run that
// exceeds the table keeps the first entries supervised by the guardian and
// leaves the rest to the in-process reaper.
constexpr size_t kGuardianMaxEntries = 1024;

struct GuardianEntry {
  long pid;
  long pgid;
};

// Parses a non-negative decimal integer; any other input is rejected.
bool GuardianParseLong(const char *text, size_t len, long *out) {
  if (len == 0 || len > 18) {
    return false;
  }
  long value = 0;
  for (size_t i = 0; i < len; ++i) {
    const char c = text[i];
    if (c < '0' || c > '9') {
      return false;
    }
    value = value * 10 + (c - '0');
  }
  *out = value;
  return true;
}

void GuardianKill(const GuardianEntry &entry) {
  if (entry.pgid > 0) {
    kill(static_cast<pid_t>(-entry.pgid), SIGKILL);
  }
  if (entry.pid > 0) {
    kill(static_cast<pid_t>(entry.pid), SIGKILL);
  }
}

// Applies one protocol line: "+<pid> <pgid>" registers or updates an entry,
// "-<pid>" releases it.
void GuardianApply(const char *line, size_t len, GuardianEntry *entries, size_t *count) {
  if (len < 3) {
    return;
  }
  const char op = line[0];
  size_t space = 1;
  while (space < len && line[space] != ' ') {
    ++space;
  }
  long pid = 0;
  long pgid = 0;
  if (!GuardianParseLong(line + 1, space - 1, &pid)) {
    return;
  }
  if (op == '+') {
    if (space >= len || !GuardianParseLong(line + space + 1, len - space - 1, &pgid)) {
      return;
    }
    for (size_t i = 0; i < *count; ++i) {
      if (entries[i].pid == pid) {
        entries[i].pgid = pgid;
        return;
      }
    }
    if (*count < kGuardianMaxEntries) {
      entries[*count].pid = pid;
      entries[*count].pgid = pgid;
      ++*count;
    }
    return;
  }
  if (op == '-') {
    for (size_t i = 0; i < *count; ++i) {
      if (entries[i].pid == pid) {
        entries[i] = entries[*count - 1];
        --*count;
        return;
      }
    }
  }
}

// Runs in the forked guardian process. The process is a copy of a
// multi-threaded interpreter whose other threads vanished at the fork, so
// only async-signal-safe calls appear here: close, setsid, signal, read,
// kill, nanosleep and _exit. No allocator, no C++ object of dynamic storage.
//
// The guardian reads registrations until the channel reaches end-of-file,
// which happens when the interpreter exits for any reason (normal return,
// _exit, crash, SIGKILL). Every process group still registered is then
// killed, which is the reaping the interpreter itself can no longer perform.
void ProcessGuardianMain(int channelFd) {
  // A signal aimed at the interpreter's session or process group must not
  // take the guardian down with it.
  setsid();
  // Drop every inherited descriptor except the channel: an inherited write
  // end would keep a child's pipe open past its exit, and an inherited copy
  // of the channel's write end would hide the interpreter's own exit.
#ifdef SYS_close_range
  const bool swept = syscall(SYS_close_range, static_cast<unsigned>(channelFd + 1), ~0U, 0) == 0 &&
                     (channelFd == 0 || syscall(SYS_close_range, 0u, static_cast<unsigned>(channelFd - 1), 0) == 0);
#else
  const bool swept = false;
#endif
  if (!swept) {
    constexpr int kMaxSweepFd = 65536;
    long maxFd = sysconf(_SC_OPEN_MAX);
    if (maxFd <= channelFd || maxFd > kMaxSweepFd) {
      maxFd = kMaxSweepFd;
    }
    for (int fd = 0; fd < maxFd; ++fd) {
      if (fd != channelFd) {
        close(fd);
      }
    }
  }
  signal(SIGTERM, SIG_IGN);
  signal(SIGHUP, SIG_IGN);
  signal(SIGINT, SIG_IGN);
  signal(SIGQUIT, SIG_IGN);
  signal(SIGPIPE, SIG_IGN);

  GuardianEntry entries[kGuardianMaxEntries];
  size_t count = 0;
  char buf[512];
  size_t len = 0;
  for (;;) {
    const ssize_t n = read(channelFd, buf + len, sizeof(buf) - len);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    if (n == 0) {
      break;
    }
    len += static_cast<size_t>(n);
    size_t start = 0;
    for (size_t i = 0; i < len; ++i) {
      if (buf[i] == '\n') {
        GuardianApply(buf + start, i - start, entries, &count);
        start = i + 1;
      }
    }
    if (start > 0) {
      memmove(buf, buf + start, len - start);
      len -= start;
    }
    if (len == sizeof(buf)) {
      len = 0;
    }
  }
  for (size_t i = 0; i < count; ++i) {
    GuardianKill(entries[i]);
  }
  // A process in uninterruptible sleep takes the signal once it leaves that
  // state; the repeat after a grace period covers a signal the kernel
  // discarded with the first attempt.
  struct timespec pauseTime;
  pauseTime.tv_sec = 0;
  pauseTime.tv_nsec = 200L * 1000L * 1000L;
  nanosleep(&pauseTime, nullptr);
  for (size_t i = 0; i < count; ++i) {
    GuardianKill(entries[i]);
  }
  _exit(0);
}

}  // namespace

void VM::EnsureProcessGuardian() {
  // The caller holds managedProcessMutex_.
  if (processGuardianFd_ >= 0) {
    return;
  }
  int channel[2] = {-1, -1};
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, channel) != 0) {
    return;
  }
  // The close-on-exec flag keeps both ends out of every child the
  // interpreter starts later; an inherited write end would keep the channel
  // open and the guardian would never see the interpreter's exit.
  fcntl(channel[0], F_SETFD, FD_CLOEXEC);
  fcntl(channel[1], F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
  int noSigpipe = 1;
  setsockopt(channel[1], SOL_SOCKET, SO_NOSIGPIPE, &noSigpipe, sizeof(noSigpipe));
#endif
  // The intermediate process forks the guardian and leaves at once, so the
  // guardian belongs to the init process and the interpreter never holds a
  // zombie. Only async-signal-safe calls from here to _exit.
  const pid_t intermediate = fork();
  if (intermediate == 0) {
    close(channel[1]);
    const pid_t guardian = fork();
    if (guardian == 0) {
      ProcessGuardianMain(channel[0]);
    }
    _exit(0);
  }
  close(channel[0]);
  if (intermediate < 0) {
    close(channel[1]);
    return;
  }
  int status = 0;
  while (waitpid(intermediate, &status, 0) < 0 && errno == EINTR) {
  }
  processGuardianFd_ = channel[1];
}

void VM::NotifyProcessGuardian(char op, long pid, long pgid) {
  // The caller holds managedProcessMutex_.
  char line[64];
  int len = 0;
  if (op == '+') {
    len = snprintf(line, sizeof(line), "+%ld %ld\n", pid, pgid);
  } else {
    len = snprintf(line, sizeof(line), "-%ld\n", pid);
  }
  if (len <= 0 || static_cast<size_t>(len) >= sizeof(line)) {
    return;
  }
#ifdef MSG_NOSIGNAL
  const ssize_t sent = send(processGuardianFd_, line, static_cast<size_t>(len), MSG_NOSIGNAL);
#else
  const ssize_t sent = send(processGuardianFd_, line, static_cast<size_t>(len), 0);
#endif
  if (sent < 0 && (errno == EPIPE || errno == ENOTCONN || errno == EBADF)) {
    // The guardian is gone; the next registration starts a new one.
    close(processGuardianFd_);
    processGuardianFd_ = -1;
  }
}

void VM::ShutdownProcessGuardian() {
  std::lock_guard<std::mutex> lock(managedProcessMutex_);
  if (processGuardianFd_ >= 0) {
    close(processGuardianFd_);
    processGuardianFd_ = -1;
  }
}
#endif

#if defined(_WIN32)
namespace {

// Deadline of one transfer on the broker pipe. It matches the socket timeout
// of the UNIX domain transport.
constexpr DWORD kBrokerTransferTimeoutMs = 2000;

// One overlapped pipe transfer bounded by the broker deadline. Returns false
// with ERROR_TIMEOUT when the broker did not complete the transfer in time.
bool BrokerPipeTransfer(HANDLE pipe, bool writing, void *buf, DWORD size, DWORD *done) {
  OVERLAPPED ov{};
  ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (ov.hEvent == nullptr) {
    return false;
  }
  SetLastError(ERROR_SUCCESS);
  BOOL ok = writing ? WriteFile(pipe, buf, size, nullptr, &ov) : ReadFile(pipe, buf, size, nullptr, &ov);
  DWORD err = GetLastError();
  if (!ok && err != ERROR_IO_PENDING) {
    CloseHandle(ov.hEvent);
    SetLastError(err);
    return false;
  }
  if (!ok && WaitForSingleObject(ov.hEvent, kBrokerTransferTimeoutMs) != WAIT_OBJECT_0) {
    CancelIo(pipe);
    DWORD ignored = 0;
    GetOverlappedResult(pipe, &ov, &ignored, TRUE);
    CloseHandle(ov.hEvent);
    SetLastError(ERROR_TIMEOUT);
    return false;
  }
  ok = GetOverlappedResult(pipe, &ov, done, FALSE);
  err = GetLastError();
  CloseHandle(ov.hEvent);
  if (!ok) {
    SetLastError(err);
  }
  return ok;
}

}  // namespace
#endif

bool VM::ConnectPermissionBroker(const std::string &endpoint, const std::string &policyDigest, std::string *error) {
#if defined(_WIN32)
  if (endpoint.empty()) {
    return true;
  }
  // The pipe is overlapped so every transfer can be bounded by a deadline:
  // a broker that stops answering must fail the run, never hang it.
  HANDLE h = CreateFileA(endpoint.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                         FILE_FLAG_OVERLAPPED, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    if (error != nullptr) {
      *error = "cannot connect to permission broker";
    }
    return false;
  }
  std::string hello =
    "{\"type\":\"hello\",\"schemaVersion\":1,\"pid\":" + std::to_string(static_cast<long>(_getpid())) +
    ",\"policyDigest\":" + JsonString(policyDigest) + "}\n";
  DWORD written = 0;
  if (!BrokerPipeTransfer(h, true, hello.data(), static_cast<DWORD>(hello.size()), &written) ||
      written != static_cast<DWORD>(hello.size())) {
    CloseHandle(h);
    if (error != nullptr) {
      *error = "broker handshake write failed";
    }
    return false;
  }
  std::string response;
  char buf[512];
  while (response.find('\n') == std::string::npos) {
    DWORD got = 0;
    if (!BrokerPipeTransfer(h, false, buf, sizeof(buf), &got) || got == 0) {
      CloseHandle(h);
      if (error != nullptr) {
        *error = "broker handshake failed";
      }
      return false;
    }
    response.append(buf, got);
    if (response.size() > 4096) {
      CloseHandle(h);
      if (error != nullptr) {
        *error = "broker handshake response too large";
      }
      return false;
    }
  }
  if (HasJsonFalse(response, "ok") || HasJsonString(response, "decision", "deny")) {
    CloseHandle(h);
    if (error != nullptr) {
      *error = "broker rejected policy handshake";
    }
    return false;
  }
  if (!HasJsonTrue(response, "ok") && !HasJsonTrue(response, "ack") && !HasJsonString(response, "decision", "allow")) {
    CloseHandle(h);
    if (error != nullptr) {
      *error = "broker returned no handshake acknowledgement";
    }
    return false;
  }
  std::string echoed;
  if (ExtractJsonValue(response, "policyDigest", &echoed) && echoed.size() >= 2) {
    std::string value = echoed.substr(1, echoed.size() - 2);
    if (value != policyDigest) {
      CloseHandle(h);
      if (error != nullptr) {
        *error = "broker policy digest mismatch";
      }
      return false;
    }
  }
  std::lock_guard<std::mutex> lock(brokerMutex_);
  brokerHandle_ = h;
  brokerFd_ = 0;
  brokerLost_ = false;
  brokerPolicyDigest_ = policyDigest;
  return true;
#else
  if (endpoint.empty()) {
    return true;
  }
  int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) {
    if (error != nullptr) {
      *error = "cannot create broker socket";
    }
    return false;
  }
  struct sockaddr_un addr{};
  addr.sun_family = AF_UNIX;
  if (endpoint.size() >= sizeof(addr.sun_path)) {
    close(fd);
    if (error != nullptr) {
      *error = "permission broker path too long";
    }
    return false;
  }
  std::strncpy(addr.sun_path, endpoint.c_str(), sizeof(addr.sun_path) - 1);
  if (connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
    close(fd);
    if (error != nullptr) {
      *error = "cannot connect to permission broker";
    }
    return false;
  }
  struct timeval tv{};
  tv.tv_sec = 2;
  tv.tv_usec = 0;
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  std::string hello = "{\"type\":\"hello\",\"schemaVersion\":1,\"pid\":" + std::to_string(static_cast<long>(getpid())) +
                      ",\"policyDigest\":" + JsonString(policyDigest) + "}\n";
  size_t off = 0;
  while (off < hello.size()) {
    ssize_t n = write(fd, hello.data() + off, hello.size() - off);
    if (n <= 0) {
      close(fd);
      if (error != nullptr) {
        *error = "broker handshake write failed";
      }
      return false;
    }
    off += static_cast<size_t>(n);
  }
  std::string response;
  char buf[512];
  while (response.find('\n') == std::string::npos) {
    ssize_t n = read(fd, buf, sizeof(buf));
    if (n <= 0) {
      close(fd);
      if (error != nullptr) {
        *error = "broker handshake failed";
      }
      return false;
    }
    response.append(buf, static_cast<size_t>(n));
    if (response.size() > 4096) {
      close(fd);
      if (error != nullptr) {
        *error = "broker handshake response too large";
      }
      return false;
    }
  }
  if (HasJsonFalse(response, "ok") || HasJsonString(response, "decision", "deny")) {
    close(fd);
    if (error != nullptr) {
      *error = "broker rejected policy handshake";
    }
    return false;
  }
  if (!HasJsonTrue(response, "ok") && !HasJsonTrue(response, "ack") && !HasJsonString(response, "decision", "allow")) {
    close(fd);
    if (error != nullptr) {
      *error = "broker returned no handshake acknowledgement";
    }
    return false;
  }
  std::string echoed;
  if (ExtractJsonValue(response, "policyDigest", &echoed) && echoed.size() >= 2) {
    std::string value = echoed.substr(1, echoed.size() - 2);
    if (value != policyDigest) {
      close(fd);
      if (error != nullptr) {
        *error = "broker policy digest mismatch";
      }
      return false;
    }
  }
  std::lock_guard<std::mutex> lock(brokerMutex_);
  brokerFd_ = fd;
  brokerLost_ = false;
  brokerPolicyDigest_ = policyDigest;
  return true;
#endif
}

int VM::BrokerDecide(const std::string &capability, const std::string &resource) {
  std::lock_guard<std::mutex> lock(brokerMutex_);
#if defined(_WIN32)
  if (brokerHandle_ == nullptr) {
    return brokerLost_ ? 1 : 0;
  }
#else
  if (brokerFd_ < 0) {
    return brokerLost_ ? 1 : 0;
  }
#endif
  auto failClosed = [&](const char *reason) -> int {
    brokerLost_ = true;
    const std::string details = std::string("{\"capability\":") + JsonString(capability) +
                                ",\"resource\":" + JsonString(resource) + ",\"reason\":" + JsonString(reason) + "}";
    EmitEvent("broker_lost", details);
    EmitEvent("capability_denied", details);
#if defined(_WIN32)
    if (brokerHandle_ != nullptr) {
      CloseHandle(brokerHandle_);
      brokerHandle_ = nullptr;
    }
    ExitProcess(125);
#else
    if (brokerFd_ >= 0) {
      close(brokerFd_);
      brokerFd_ = -1;
    }
#endif
    // The managed child processes die with the run: the exit skips ~VM().
    ReapManagedProcesses();
#if defined(_WIN32)
    ExitProcess(125);
#else
    _exit(125);
#endif
    return 1;
  };
#if defined(_WIN32)
  if (brokerLost_ || brokerHandle_ == nullptr) {
    return failClosed("broker connection is unavailable");
  }
  std::string request = "{\"type\":\"request\",\"capability\":" + JsonString(capability) +
                        ",\"resource\":" + JsonString(resource) +
                        ",\"pid\":" + std::to_string(static_cast<long>(_getpid())) + "}\n";
  DWORD written = 0;
  if (!BrokerPipeTransfer(brokerHandle_, true, request.data(), static_cast<DWORD>(request.size()), &written) ||
      written != static_cast<DWORD>(request.size())) {
    return failClosed("broker write failed");
  }
  std::string response;
  char buf[512];
  while (response.find('\n') == std::string::npos) {
    DWORD got = 0;
    if (!BrokerPipeTransfer(brokerHandle_, false, buf, sizeof(buf), &got) || got == 0) {
      return failClosed("broker connection lost");
    }
    response.append(buf, got);
    if (response.size() > 4096) {
      return failClosed("broker response too large");
    }
  }
#else
  if (brokerLost_) {
    return failClosed("broker connection already lost");
  }
  std::string request = "{\"type\":\"request\",\"capability\":" + JsonString(capability) +
                        ",\"resource\":" + JsonString(resource) +
                        ",\"pid\":" + std::to_string(static_cast<long>(getpid())) + "}\n";
  size_t off = 0;
  while (off < request.size()) {
    ssize_t n = write(brokerFd_, request.data() + off, request.size() - off);
    if (n <= 0) {
      return failClosed("broker write failed");
    }
    off += static_cast<size_t>(n);
  }
  std::string response;
  char buf[512];
  while (response.find('\n') == std::string::npos) {
    ssize_t n = read(brokerFd_, buf, sizeof(buf));
    if (n <= 0) {
      return failClosed("broker connection lost");
    }
    response.append(buf, static_cast<size_t>(n));
    if (response.size() > 4096) {
      return failClosed("broker response too large");
    }
  }
#endif
  if (response.find("\"decision\":\"allow\"") != std::string::npos ||
      response.find("\"decision\": \"allow\"") != std::string::npos) {
    return 0;
  }
  if (response.find("\"decision\":\"audit\"") != std::string::npos ||
      response.find("\"decision\": \"audit\"") != std::string::npos) {
    return 2;
  }
  return 1;
}

std::string VM::EffectivePolicyJson() const {
  const CapabilityPolicy policy = SnapshotCapabilityPolicy();
  std::ostringstream out;
  out << "{";
  out << "\"lockState\":{\"locked\":" << (policyLocked_ ? "true" : "false")
      << ",\"source\":" << JsonString(policySource_) << "}";
  out << ",\"policy\":{";
  out << "\"enabled\":" << (policy.enabled ? "true" : "false")
      << ",\"auditMode\":" << (policy.auditMode ? "true" : "false")
      << ",\"allowAll\":" << (policy.allowAll ? "true" : "false");
  out << ",\"fs\":{\"readAll\":" << ((policy.fsAll || policy.fsReadAll) ? "true" : "false")
      << ",\"writeAll\":" << ((policy.fsAll || policy.fsWriteAll) ? "true" : "false")
      << ",\"readPaths\":" << JsonStringArray(policy.fsReadPaths)
      << ",\"writePaths\":" << JsonStringArray(policy.fsWritePaths)
      << ",\"denyPaths\":" << JsonStringArray(policy.fsDenyPaths) << "}";
  out << ",\"net\":{\"connectAll\":" << ((policy.netAll || policy.netConnectAll) ? "true" : "false")
      << ",\"listenAll\":" << ((policy.netAll || policy.netListenAll) ? "true" : "false")
      << ",\"connectHosts\":" << JsonStringArray(policy.netConnectHosts)
      << ",\"listenHosts\":" << JsonStringArray(policy.netListenHosts)
      << ",\"denyHosts\":" << JsonStringArray(policy.netDenyHosts) << "}";
  out << ",\"env\":{\"readAll\":" << ((policy.envAll || policy.envReadAll) ? "true" : "false")
      << ",\"writeAll\":" << ((policy.envAll || policy.envWriteAll) ? "true" : "false")
      << ",\"readNames\":" << JsonStringArray(policy.envReadNames)
      << ",\"writeNames\":" << JsonStringArray(policy.envWriteNames)
      << ",\"denyNames\":" << JsonStringArray(policy.envDenyNames) << "}";
  out << ",\"run\":{\"allowAll\":" << (policy.spawnAllow ? "true" : "false")
      << ",\"allowPaths\":" << JsonStringArray(policy.runAllowPaths)
      << ",\"allowNames\":" << JsonStringArray(policy.runAllowNames)
      << ",\"denyPaths\":" << JsonStringArray(policy.runDenyPaths)
      << ",\"denyNames\":" << JsonStringArray(policy.runDenyNames) << "}";
  out << ",\"native\":{\"allowAll\":" << (policy.nativeAll ? "true" : "false")
      << ",\"allowModules\":" << JsonStringArray(policy.nativeModules)
      << ",\"denyModules\":" << JsonStringArray(policy.nativeDenyModules) << "}";
  out << ",\"toggles\":{\"eval\":" << (policy.evalAllow ? "true" : "false")
      << ",\"signal\":" << (policy.signalAllow ? "true" : "false")
      << ",\"exitHandler\":" << (policy.exitHandlerAllow ? "true" : "false")
      << ",\"terminal\":" << (policy.terminalAllow ? "true" : "false")
      << ",\"gcCollect\":" << (policy.gcCollectAllow ? "true" : "false") << "}";
  out << ",\"revoked\":" << JsonBoolArray(policy.revokedToggles);
  out << "},\"quotas\":{\"output\":" << MaxOutputBytes() << ",\"fs\":" << MaxFsWriteBytes()
      << ",\"coroutines\":" << MaxCoroutines() << ",\"heap\":" << MaxHeapBytes() << "}";
  out << ",\"budget\":{\"timeoutMs\":" << TimeoutBudgetMs() << ",\"hard\":" << (TimeoutHard() ? "true" : "false")
      << "}";
  out << ",\"roots\":{\"temp\":" << JsonString(TempRoot()) << ",\"cache\":" << JsonString(CacheRoot()) << "}";
  out << ",\"deterministic\":{\"virtualClock\":" << (virtualClock_ ? "true" : "false")
      << ",\"singleExecutor\":" << (deterministicScheduler_ ? "true" : "false")
      << ",\"seeded\":" << (randomSeeded_ ? "true" : "false") << "}";
  out << ",\"sandbox\":" << sandboxInfoJson_;
  out << ",\"watchdog\":{\"dumpMode\":" << JsonString(watchdogDumpMode_)
      << ",\"dumpPath\":" << JsonString(watchdogDumpPath_) << "}";
  std::string body = out.str();
  out << ",\"digest\":" << JsonString(PolicyDigestHex(body));
  out << "}";
  return out.str();
}

std::string VM::PolicyDigest() const {
  const std::string json = EffectivePolicyJson();
  std::string digest;
  if (ExtractJsonValue(json, "digest", &digest) && digest.size() >= 2) {
    return digest.substr(1, digest.size() - 2);
  }
  return "";
}

}  // namespace vm
}  // namespace lang
