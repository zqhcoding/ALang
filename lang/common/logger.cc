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

// Implementation of the unified logging core declared in common/logger.h.
// See the header comment there for the public API; environment variables are
// documented in A_LANG_SPECIFICATION.md section 24.

#include "common/logger.h"

#include <chrono>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

#include <sys/stat.h>
#include <sys/types.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

namespace lang::log {

// Backing state for the inline fast gate in logger.h. Statically initialized
// to the default config so disabled log sites never wait for initialization.
// Packing: bits [3:0] = threshold + 2 (8 encodes Level::Off), bit 4 = overrides present.
std::atomic<uint32_t> g_gate{4u};  // Info (2) + 2

// Packed module-override table (see logger.h for the layout). Empty by
// default; ApplyConfig republishes the whole table under the logger mutex.
std::atomic<uint64_t> g_overrideSlots[lang::log::kMaxPackedOverrides] = {};
std::atomic<uint32_t> g_overrideCount{0};

namespace {

// ---------------------------------------------------------------------------
// Global state
// ---------------------------------------------------------------------------

struct AsyncLine {
  Level level;
  std::string line;
};

struct State {
  std::mutex mu;

  // Active configuration. Replaced only by Init()/SetLevel(), which are
  // expected to run before concurrent logging starts.
  Config cfg;

  // Fast-gate mirror for ModuleOverrideAllows(); authoritative copy lives in
  // g_threshold / g_hasOverrides (see logger.h).
  std::map<std::string, Level> overrides;  // guarded by mu

  // File sink (guarded by mu). Opened lazily on the first file write.
  FILE *file = nullptr;
  std::string fileBase;  // cfg.filePath with the .log extension ensured
  std::string fileDir;
  std::string fileStem;
  std::string fileExt;
  size_t fileBytes = 0;
  int lastDay = 0;  // YYYYMMDD of the open daily file

  // Async worker (guarded by mu).
  std::thread worker;
  std::deque<AsyncLine> queue;
  bool stopWorker = false;
  bool idle = true;
  uint64_t dropped = 0;
  std::condition_variable cv;      // wakes the worker
  std::condition_variable cvIdle;  // wakes Flush()
};

// Intentionally leaked: log calls must stay safe from other static
// destructors during process exit. Shutdown() is triggered by ShutdownGuard.
State &S() {
  static State *s = new State();
  return *s;
}

struct ShutdownGuard {
  ~ShutdownGuard() { Shutdown(); }
};

void EnsureShutdownGuard() { static ShutdownGuard guard; }

// ---------------------------------------------------------------------------
// Small parsing / string helpers
// ---------------------------------------------------------------------------

// Returns the value of an environment variable, or nullptr when unset/empty.
const char *GetEnv(const char *name) {
  const char *v = std::getenv(name);
  return (v != nullptr && *v != '\0') ? v : nullptr;
}

bool EqualsCI(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

std::string Trim(std::string_view s) {
  size_t b = 0;
  size_t e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) {
    ++b;
  }
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) {
    --e;
  }
  return std::string(s.substr(b, e - b));
}

// Accepts verbose/debug/info/warning(warn)/error/fatal and off/none.
bool ParseLevelToken(std::string_view v, Level &out) {
  if (EqualsCI(v, "verbose")) {
    out = Level::Verbose;
  } else if (EqualsCI(v, "debug")) {
    out = Level::Debug;
  } else if (EqualsCI(v, "info")) {
    out = Level::Info;
  } else if (EqualsCI(v, "warning") || EqualsCI(v, "warn")) {
    out = Level::Warning;
  } else if (EqualsCI(v, "error")) {
    out = Level::Error;
  } else if (EqualsCI(v, "fatal")) {
    out = Level::Fatal;
  } else if (EqualsCI(v, "off") || EqualsCI(v, "none")) {
    out = Level::Off;
  } else {
    return false;
  }
  return true;
}

// Non-negative decimal integer parse; rejects "-", garbage and overflow.
template <typename T>
bool ParseNum(const char *v, T &out) {
  if (v[0] == '-') {
    return false;
  }
  char *end = nullptr;
  unsigned long long n = std::strtoull(v, &end, 10);
  if (end == v || *end != '\0' || n > 0xffffffffULL) {
    return false;
  }
  out = static_cast<T>(n);
  return true;
}

// Appends ".log" when the last path component carries no extension.
std::string EnsureLogExt(const std::string &path) {
  size_t slash = path.find_last_of("/\\");
  std::string name = (slash == std::string::npos) ? path : path.substr(slash + 1);
  if (name.find('.') == std::string::npos) {
    return path + ".log";
  }
  return path;
}

// Splits "dir/stem.ext" (ext includes the dot; ".log" is the fallback).
void SplitLogBase(const std::string &base, std::string &dir, std::string &stem, std::string &ext) {
  size_t slash = base.find_last_of("/\\");
  dir = (slash == std::string::npos) ? std::string() : base.substr(0, slash);
  std::string name = (slash == std::string::npos) ? base : base.substr(slash + 1);
  size_t dot = name.find_last_of('.');
  if (dot != std::string::npos && dot > 0) {
    stem = name.substr(0, dot);
    ext = name.substr(dot);
  } else {
    stem = name;
    ext = ".log";
  }
}

// ---------------------------------------------------------------------------
// Filesystem helpers (POSIX + Windows)
// ---------------------------------------------------------------------------

bool FileExists(const std::string &path) {
  struct stat st;
  return ::stat(path.c_str(), &st) == 0;
}

int64_t FileMTime(const std::string &path) {
  struct stat st;
  if (::stat(path.c_str(), &st) != 0) {
    return 0;
  }
  return static_cast<int64_t>(st.st_mtime);
}

bool RemovePath(const std::string &path) { return std::remove(path.c_str()) == 0; }

// Renames from -> to, overwriting the target. POSIX rename() overwrites
// already; the Windows CRT rename() does not, so the target is removed first.
bool RenamePath(const std::string &from, const std::string &to) {
#ifdef _WIN32
  std::remove(to.c_str());
#endif
  return std::rename(from.c_str(), to.c_str()) == 0;
}

// Creates each path component, ignoring existing directories.
void MakeDirs(const std::string &dir) {
  if (dir.empty()) {
    return;
  }
  std::string cur;
  for (size_t i = 0; i <= dir.size(); ++i) {
    if (i == dir.size() || dir[i] == '/' || dir[i] == '\\') {
      if (!cur.empty() && cur.back() != ':') {  // skip drive roots ("C:")
#ifdef _WIN32
        _mkdir(cur.c_str());
#else
        ::mkdir(cur.c_str(), 0755);
#endif
      }
    }
    if (i < dir.size()) {
      cur += dir[i];
    }
  }
}

// Matches "stem.<digits>.ext" — only rotated (size or daily) log files owned
// by this sink. Files that merely share the prefix ("stemfoo.ext") or lack a
// numeric middle segment ("stem.ext") are never touched.
bool IsManagedLogName(const std::string &name, const std::string &stem, const std::string &ext) {
  const size_t minLen = stem.size() + ext.size() + 2;  // stem + '.' + digit + ext
  if (name.size() < minLen) {
    return false;
  }
  if (name.compare(0, stem.size(), stem) != 0 || name[stem.size()] != '.') {
    return false;
  }
  if (name.compare(name.size() - ext.size(), ext.size(), ext) != 0) {
    return false;
  }
  const size_t midStart = stem.size() + 1;
  const size_t midEnd = name.size() - ext.size();  // exclusive
  for (size_t i = midStart; i < midEnd; ++i) {
    if (name[i] < '0' || name[i] > '9') {
      return false;
    }
  }
  return true;
}

// Deletes rotated log files (stem.<digits>ext siblings in dir) older than keepDays.
void CleanupStaleLogs(const std::string &dir, const std::string &stem, const std::string &ext, int keepDays) {
  if (keepDays <= 0 || dir.empty()) {
    return;
  }
  int64_t cutoff = static_cast<int64_t>(std::time(nullptr)) - static_cast<int64_t>(keepDays) * 86400;
#ifdef _WIN32
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) {
    return;
  }
  do {
    std::string name = fd.cFileName;
    if (IsManagedLogName(name, stem, ext)) {
      std::string full = dir + "\\" + name;
      if (FileMTime(full) < cutoff) {
        RemovePath(full);
      }
    }
  } while (FindNextFileA(h, &fd));
  FindClose(h);
#else
  DIR *d = opendir(dir.c_str());
  if (d == nullptr) {
    return;
  }
  struct dirent *ent;
  while ((ent = readdir(d)) != nullptr) {
    std::string name = ent->d_name;
    if (IsManagedLogName(name, stem, ext)) {
      std::string full = dir + "/" + name;
      if (FileMTime(full) < cutoff) {
        RemovePath(full);
      }
    }
  }
  closedir(d);
#endif
}

// ---------------------------------------------------------------------------
// Time / identity helpers
// ---------------------------------------------------------------------------

thread_local uint64_t t_coroId = 0;

int Pid() {
#ifdef _WIN32
  return static_cast<int>(GetCurrentProcessId());
#else
  return static_cast<int>(getpid());
#endif
}

uint32_t Tid32() {
  static thread_local const uint32_t tid =
    static_cast<uint32_t>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
  return tid;
}

std::tm LocalTime(std::time_t t) {
  std::tm tmv;
#ifdef _WIN32
  localtime_s(&tmv, &t);
#else
  localtime_r(&t, &tmv);
#endif
  return tmv;
}

// Today as YYYYMMDD, for daily rotation.
int Today() {
  std::tm tmv = LocalTime(std::time(nullptr));
  return (tmv.tm_year + 1900) * 10000 + (tmv.tm_mon + 1) * 100 + tmv.tm_mday;
}

void AppendTimestamp(std::string &out, bool withDate) {
  using std::chrono::system_clock;
  auto now = system_clock::now();
  std::time_t t = system_clock::to_time_t(now);
  int ms =
    static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
  std::tm tmv = LocalTime(t);
  // 96 bytes: the withDate format can emit up to ~77 bytes for pathological
  // tm_year values, which GCC 12+ flags as -Wformat-truncation under -Werror.
  char buf[96];
  if (withDate) {
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%03d", tmv.tm_year + 1900, tmv.tm_mon + 1,
                  tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ms);
  } else {
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%03d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec, ms);
  }
  out += buf;
}

const char *LevelName(Level level) {
  switch (level) {
    case Level::Verbose:
      return "VERBOSE";
    case Level::Debug:
      return "DEBUG";
    case Level::Info:
      return "INFO";
    case Level::Warning:
      return "WARNING";
    case Level::Error:
      return "ERROR";
    case Level::Fatal:
      return "FATAL";
    default:
      return "INFO";
  }
}

const char *LevelChar(Level level) {
  switch (level) {
    case Level::Verbose:
      return "V";
    case Level::Debug:
      return "D";
    case Level::Info:
      return "I";
    case Level::Warning:
      return "W";
    case Level::Error:
      return "E";
    case Level::Fatal:
      return "F";
    default:
      return "I";
  }
}

const char *ColorFor(Level level) {
  switch (level) {
    case Level::Warning:
      return "\x1b[33m";
    case Level::Error:
      return "\x1b[31m";
    case Level::Fatal:
      return "\x1b[31;1m";
    default:
      return "";
  }
}

bool ColorEnabled(std::FILE *out, ColorMode mode) {
  if (mode == ColorMode::Off) {
    return false;
  }
  if (mode == ColorMode::On) {
    return true;
  }
#ifdef _WIN32
  return _isatty(_fileno(out)) != 0;
#else
  return isatty(fileno(out)) != 0;
#endif
}

// ---------------------------------------------------------------------------
// Line rendering
// ---------------------------------------------------------------------------

std::string_view BaseName(const char *path) {
  const char *slash = std::strrchr(path, '/');
  const char *bslash = std::strrchr(path, '\\');
  const char *last = (slash > bslash) ? slash : bslash;
  return last != nullptr ? std::string_view(last + 1) : std::string_view(path);
}

std::string RenderLine(Format format, Level level, const char *file, int line, const char *func,
                       const std::string &msg) {
  std::string out;
  switch (format) {
    case Format::Brief: {
      AppendTimestamp(out, false);
      out += ' ';
      out += LevelChar(level);
      out += " [";
      out += BaseName(file);
      out += ':';
      out += std::to_string(line);
      out += "] ";
      out += msg;
      break;
    }
    case Format::Plain: {
      out += msg;
      break;
    }
    case Format::Full:
    default: {
      AppendTimestamp(out, true);
      out += " P";
      out += std::to_string(Pid());
      out += " T";
      {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%08x", Tid32());
        out += buf;
      }
      uint64_t coro = t_coroId;
      if (coro != 0) {
        out += " C";
        out += std::to_string(coro);
      }
      out += ' ';
      out += LevelName(level);
      out += " [";
      out += BaseName(file);
      out += ':';
      out += std::to_string(line);
      out += ' ';
      out += (func != nullptr ? func : "");
      out += "] ";
      out += msg;
      break;
    }
  }
  out += '\n';
  return out;
}

// ---------------------------------------------------------------------------
// Output paths
// ---------------------------------------------------------------------------

bool NeedFlush(FlushMode mode, Level level) {
  switch (mode) {
    case FlushMode::Always:
      return true;
    case FlushMode::Never:
      return false;
    case FlushMode::Auto:
    default:
      return level >= Level::Warning;
  }
}

void WriteConsoleLine(Output output, ColorMode color, FlushMode flush, Level level, const std::string &line) {
  std::FILE *out = nullptr;
  switch (output) {
    case Output::Stderr:
      out = stderr;
      break;
    case Output::Stdout:
      out = stdout;
      break;
    case Output::Split:
      out = (level >= Level::Warning) ? stderr : stdout;
      break;
    case Output::None:
    default:
      return;
  }
  // One fprintf per line (color prefix + line + reset composed into a single
  // buffer) so concurrent threads cannot interleave half a line or split the
  // ANSI escape from its message.
  const char *c = ColorFor(level);
  if (*c != '\0' && ColorEnabled(out, color)) {
    std::string colored;
    colored.reserve(line.size() + 12);
    colored += c;
    colored += line;
    colored += "\x1b[0m";
    std::fprintf(out, "%s", colored.c_str());
  } else {
    std::fprintf(out, "%s", line.c_str());
  }
  if (NeedFlush(flush, level)) {
    std::fflush(out);
  }
}

// Requires S().mu held. Returns the rotated/cleanup'd file sink path helpers.
std::string NumName(const State &s, int n) {
  std::string name = s.fileStem + "." + std::to_string(n) + s.fileExt;
  return s.fileDir.empty() ? name : s.fileDir + "/" + name;
}

std::string DailyName(const State &s, int day) {
  std::string name = s.fileStem + "." + std::to_string(day) + s.fileExt;
  return s.fileDir.empty() ? name : s.fileDir + "/" + name;
}

void CloseFileLocked() {
  if (S().file != nullptr) {
    std::fclose(S().file);
    S().file = nullptr;
  }
}

// Requires S().mu held.
void OpenFileLocked() {
  State &s = S();
  if (s.fileBase.empty()) {
    return;
  }
  MakeDirs(s.fileDir);
  std::string path;
  if (s.cfg.rotate == RotateMode::Daily) {
    s.lastDay = Today();
    path = DailyName(s, s.lastDay);
  } else {
    path = s.fileBase;
    // Remove stale numbered files beyond the kept count (left over after
    // AL_LOG_FILE_COUNT was lowered). Rotation keeps .1..N contiguous, so the
    // scan stops at the first gap.
    for (int n = s.cfg.fileCount + 1; FileExists(NumName(s, n)); ++n) {
      RemovePath(NumName(s, n));
    }
  }
  CleanupStaleLogs(s.fileDir, s.fileStem, s.fileExt, s.cfg.keepDays);
  FILE *f = std::fopen(path.c_str(), "ab");
  if (f == nullptr) {
    return;
  }
  s.file = f;
  std::fseek(f, 0, SEEK_END);
  long end = std::ftell(f);
  s.fileBytes = end > 0 ? static_cast<size_t>(end) : 0;
}

// Requires S().mu held. Closes the current file and shifts base -> base.1 ->
// base.2 ... keeping cfg.fileCount rotated files.
void RotateSizeLocked() {
  State &s = S();
  CloseFileLocked();
  for (int i = s.cfg.fileCount - 1; i >= 1; --i) {
    std::string from = NumName(s, i);
    if (FileExists(from)) {
      RenamePath(from, NumName(s, i + 1));
    }
  }
  if (FileExists(s.fileBase)) {
    RenamePath(s.fileBase, NumName(s, 1));
  }
  s.fileBytes = 0;
}

// Requires S().mu held.
void WriteFileLocked(Level level, const std::string &line) {
  State &s = S();
  if (s.fileBase.empty()) {
    return;
  }
  if (s.cfg.rotate == RotateMode::Daily) {
    if (s.file != nullptr && Today() != s.lastDay) {
      CloseFileLocked();
    }
  } else if (s.cfg.fileMaxBytes > 0 && s.file != nullptr && s.fileBytes + line.size() > s.cfg.fileMaxBytes) {
    RotateSizeLocked();
  }
  if (s.file == nullptr) {
    OpenFileLocked();
    if (s.file == nullptr) {
      return;
    }
  }
  s.fileBytes += std::fwrite(line.data(), 1, line.size(), s.file);
  if (NeedFlush(s.cfg.flush, level)) {
    std::fflush(s.file);
  }
}

// ---------------------------------------------------------------------------
// Async worker
// ---------------------------------------------------------------------------

void WorkerLoop() {
  State &s = S();
  std::unique_lock<std::mutex> lk(s.mu);
  for (;;) {
    if (s.queue.empty()) {
      s.idle = true;
      s.cvIdle.notify_all();
      if (s.stopWorker) {
        return;
      }
      s.cv.wait(lk);
      continue;
    }
    s.idle = false;
    AsyncLine entry = std::move(s.queue.front());
    s.queue.pop_front();
    WriteFileLocked(entry.level, entry.line);
  }
}

// Requires the caller to have verified the worker is alive.
void EnqueueLine(Level level, std::string line) {
  State &s = S();
  bool notify = false;
  {
    std::lock_guard<std::mutex> lk(s.mu);
    if (s.stopWorker || !s.worker.joinable()) {
      // Async mode was disabled concurrently; fall back to a direct write.
      WriteFileLocked(level, line);
      return;
    }
    if (s.queue.size() < s.cfg.asyncMax) {
      // Summarize previously dropped lines once there is room for both the
      // summary and the new line (the queue never exceeds asyncMax). Warning
      // level so flush=auto persists it promptly.
      if (s.dropped > 0 && s.queue.size() + 2 <= s.cfg.asyncMax) {
        s.queue.push_back(
          AsyncLine{Level::Warning, "AL_LOG: dropped " + std::to_string(s.dropped) + " async messages (queue full)\n"});
        s.dropped = 0;
      }
      s.queue.push_back(AsyncLine{level, std::move(line)});
      s.idle = false;
      notify = true;
    } else {
      // Bounded queue full: drop instead of blocking the caller; a summary
      // line is emitted once the queue drains.
      ++s.dropped;
    }
  }
  if (notify) {
    S().cv.notify_one();
  }
}

// ---------------------------------------------------------------------------
// Config application
// ---------------------------------------------------------------------------

// Publishes the packed fast-gate value consumed by the inline ShouldLog(),
// plus the lock-free packed override table. Requires S().mu held.
// Release ordering: a reader that observes the overrides bit / count also
// observes the values written above (under the same mutex).
void PublishGateLocked(const Config &cfg) {
  // Level::Off maps to 8 so "everything disabled" stays a single unsigned
  // compare in the inline fast path; the threshold field occupies gate
  // bits [3:0] and the overrides-present flag lives in bit 4.
  const uint32_t thresholdBits = cfg.level == Level::Off ? 8u : static_cast<uint32_t>(static_cast<int>(cfg.level) + 2);
  const uint32_t gate = thresholdBits | (cfg.moduleOverrides.empty() ? 0u : 0x10u);

  // Republish the packed override table: slots first (relaxed), then the
  // count (release) so lock-free readers never scan a half-written slot
  // range for the new count.
  if (cfg.moduleOverrides.size() <= kMaxPackedOverrides) {
    uint32_t i = 0;
    for (const auto &kv : cfg.moduleOverrides) {
      const uint32_t packedLevel =
        kv.second == Level::Off ? 1u : static_cast<uint32_t>(static_cast<int>(kv.second) + 2);
      g_overrideSlots[i].store((static_cast<uint64_t>(Fnv1a(kv.first)) << 8) | packedLevel, std::memory_order_relaxed);
      ++i;
    }
    g_overrideCount.store(static_cast<uint32_t>(cfg.moduleOverrides.size()), std::memory_order_release);
  } else {
    g_overrideCount.store(kOverrideSpill, std::memory_order_release);
  }

  g_gate.store(gate, std::memory_order_release);
}

void ApplyConfig(const Config &cfg) {
  State &s = S();
  std::unique_lock<std::mutex> lk(s.mu);
  s.cfg = cfg;
  s.overrides = cfg.moduleOverrides;
  PublishGateLocked(cfg);

  // Reset the file sink; reopened lazily with the new settings.
  CloseFileLocked();
  // An empty path keeps the file sink disabled (the Config::filePath
  // contract); EnsureLogExt would turn it into ".log" and silently enable
  // a nameless file in the working directory.
  s.fileBase = cfg.filePath.empty() ? std::string() : EnsureLogExt(cfg.filePath);
  SplitLogBase(s.fileBase, s.fileDir, s.fileStem, s.fileExt);
  s.fileBytes = 0;
  s.lastDay = 0;

  // Async worker lifecycle.
  if (cfg.async) {
    if (!s.worker.joinable()) {
      s.stopWorker = false;
      s.idle = true;
      s.queue.clear();
      s.dropped = 0;
      s.worker = std::thread(WorkerLoop);
    }
  } else if (s.worker.joinable()) {
    s.stopWorker = true;
    std::thread w = std::move(s.worker);
    lk.unlock();
    s.cv.notify_all();
    w.join();
    lk.lock();
    // Deliver anything still queued, then reset the transient flags.
    while (!s.queue.empty()) {
      AsyncLine entry = std::move(s.queue.front());
      s.queue.pop_front();
      WriteFileLocked(entry.level, entry.line);
    }
    s.stopWorker = false;
    s.idle = true;
    s.dropped = 0;
  }
}

// Applies the environment config before main() runs, so the inline fast gate
// needs no per-call initialization check. Static-init order is safe: this
// only touches logger state and getenv().
struct EnvInitializer {
  EnvInitializer() {
    EnsureShutdownGuard();
    ApplyConfig(ConfigFromEnv());
  }
};

const EnvInitializer g_envInitializer;

}  // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

Config ConfigFromEnv() {
  Config cfg;
  if (const char *v = GetEnv("AL_LOG_LEVEL")) {
    Level lv;
    if (ParseLevelToken(v, lv)) {
      cfg.level = lv;
    }
  }
  if (const char *v = GetEnv("AL_LOG_MODULES")) {
    std::string_view sv(v);
    size_t pos = 0;
    for (;;) {
      size_t comma = sv.find(',', pos);
      size_t end = (comma == std::string_view::npos) ? sv.size() : comma;
      std::string_view seg = sv.substr(pos, end - pos);
      size_t colon = seg.find(':');
      if (colon != std::string_view::npos) {
        std::string name = Trim(seg.substr(0, colon));
        std::string val = Trim(seg.substr(colon + 1));
        Level lv;
        if (!name.empty() && ParseLevelToken(val, lv)) {
          cfg.moduleOverrides[name] = lv;
        }
      }
      if (comma == std::string_view::npos) {
        break;
      }
      pos = comma + 1;
    }
  }
  if (const char *v = GetEnv("AL_LOG_OUTPUT")) {
    if (EqualsCI(v, "stdout")) {
      cfg.output = Output::Stdout;
    } else if (EqualsCI(v, "split")) {
      cfg.output = Output::Split;
    } else if (EqualsCI(v, "none")) {
      cfg.output = Output::None;
    } else if (EqualsCI(v, "stderr")) {
      cfg.output = Output::Stderr;
    }
  }
  if (const char *v = GetEnv("AL_LOG_FILE")) {
    // A blank value (set-but-empty, or whitespace from shell accidents like
    // "set AL_LOG_FILE= ") means the sink stays off; handing it to
    // EnsureLogExt would append ".log" to the blank name and materialize a
    // stray file in the working directory on the first record.
    std::string trimmed = Trim(v);
    if (!trimmed.empty()) {
      cfg.filePath = EnsureLogExt(trimmed);
    }
  }
  if (const char *v = GetEnv("AL_LOG_ROTATE")) {
    if (EqualsCI(v, "daily")) {
      cfg.rotate = RotateMode::Daily;
    } else if (EqualsCI(v, "size")) {
      cfg.rotate = RotateMode::Size;
    }
  }
  if (const char *v = GetEnv("AL_LOG_FILE_MAX")) {
    size_t n;
    if (ParseNum(v, n)) {
      cfg.fileMaxBytes = n;
    }
  }
  if (const char *v = GetEnv("AL_LOG_FILE_COUNT")) {
    int n;
    if (ParseNum(v, n) && n >= 1) {
      cfg.fileCount = n;
    }
  }
  if (const char *v = GetEnv("AL_LOG_KEEP_DAYS")) {
    int n;
    if (ParseNum(v, n) && n >= 0) {
      cfg.keepDays = n;
    }
  }
  if (const char *v = GetEnv("AL_LOG_FORMAT")) {
    if (EqualsCI(v, "brief")) {
      cfg.format = Format::Brief;
    } else if (EqualsCI(v, "plain")) {
      cfg.format = Format::Plain;
    } else if (EqualsCI(v, "full")) {
      cfg.format = Format::Full;
    }
  }
  if (const char *v = GetEnv("AL_LOG_COLOR")) {
    if (EqualsCI(v, "on")) {
      cfg.color = ColorMode::On;
    } else if (EqualsCI(v, "off")) {
      cfg.color = ColorMode::Off;
    } else if (EqualsCI(v, "auto")) {
      cfg.color = ColorMode::Auto;
    }
  }
  if (const char *v = GetEnv("AL_LOG_FLUSH")) {
    if (EqualsCI(v, "always")) {
      cfg.flush = FlushMode::Always;
    } else if (EqualsCI(v, "never")) {
      cfg.flush = FlushMode::Never;
    } else if (EqualsCI(v, "auto")) {
      cfg.flush = FlushMode::Auto;
    }
  }
  if (const char *v = GetEnv("AL_LOG_ASYNC")) {
    if (EqualsCI(v, "on") || EqualsCI(v, "1") || EqualsCI(v, "true")) {
      cfg.async = true;
    } else if (EqualsCI(v, "off") || EqualsCI(v, "0") || EqualsCI(v, "false")) {
      cfg.async = false;
    }
  }
  if (const char *v = GetEnv("AL_LOG_ASYNC_MAX")) {
    size_t n;
    if (ParseNum(v, n) && n > 0) {
      cfg.asyncMax = n;
    }
  }
  return cfg;
}

void Init(const Config &cfg) {
  EnsureShutdownGuard();
  ApplyConfig(cfg);
}

void SetLevel(Level level) {
  std::lock_guard<std::mutex> lk(S().mu);
  S().cfg.level = level;
  PublishGateLocked(S().cfg);
}

// Mutex-protected exact-match override lookup. Slow path used by the
// string-based ShouldLog() and by the LOG_* fast path when more than
// kMaxPackedOverrides overrides are configured (kOverrideSpill).
bool ModuleOverrideAllows(Level level, std::string_view module) {
  State &s = S();
  std::lock_guard<std::mutex> lk(s.mu);
  auto it = s.overrides.find(std::string(module));
  if (it != s.overrides.end()) {
    return it->second != Level::Off && static_cast<int>(level) >= static_cast<int>(it->second);
  }
  // No entry for this module: fall back to the global threshold. Level::Off
  // (-1) needs an explicit guard because every level compares >= -1.
  return s.cfg.level != Level::Off && static_cast<int>(level) >= static_cast<int>(s.cfg.level);
}

void Write(Level level, std::string_view module, const char *file, int line, const char *func, const std::string &msg) {
  (void)module;  // consumed by ShouldLog(); not rendered into the line
  State &s = S();
  Format format;
  Output output;
  ColorMode color;
  FlushMode flush;
  bool async;
  bool workerLive;
  {
    std::lock_guard<std::mutex> lk(s.mu);
    format = s.cfg.format;
    output = s.cfg.output;
    color = s.cfg.color;
    flush = s.cfg.flush;
    async = s.cfg.async;
    workerLive = s.worker.joinable() && !s.stopWorker;
  }
  std::string rendered = RenderLine(format, level, file, line, func, msg);
  WriteConsoleLine(output, color, flush, level, rendered);
  if (async && workerLive && level < Level::Error) {
    // Errors and above take the synchronous bypass so they survive a crash.
    EnqueueLine(level, std::move(rendered));
  } else {
    std::lock_guard<std::mutex> lk(s.mu);
    WriteFileLocked(level, rendered);
  }
  if (level == Level::Fatal) {
    Flush();
    std::abort();
  }
}

void Flush() {
  State &s = S();
  std::unique_lock<std::mutex> lk(s.mu);
  if (s.worker.joinable() && !s.stopWorker) {
    s.cv.notify_all();
    s.cvIdle.wait(lk, [&s] { return s.idle; });
  }
  if (s.file != nullptr) {
    std::fflush(s.file);
  }
  std::fflush(stdout);
  std::fflush(stderr);
}

void Shutdown() {
  State &s = S();
  std::thread w;
  {
    std::lock_guard<std::mutex> lk(s.mu);
    if (s.worker.joinable()) {
      s.stopWorker = true;
      w = std::move(s.worker);
    }
  }
  if (w.joinable()) {
    s.cv.notify_all();
    w.join();  // drains the remaining queue before returning
  }
  std::lock_guard<std::mutex> lk(s.mu);
  CloseFileLocked();
  std::fflush(stdout);
  std::fflush(stderr);
}

void SetCoroutineId(uint64_t id) { t_coroId = id; }

uint64_t GetCoroutineId() { return t_coroId; }

#ifdef _WIN32
// Windows function gate (see logger.h): the inline fast path cannot read the
// gate data cross-module, so these exported functions carry the state access.
uint32_t LangLogGate() { return g_gate.load(std::memory_order_relaxed); }

bool LangLogOverrideAllows(Level level, uint32_t moduleHash, const char *file) {
  const uint32_t count = g_overrideCount.load(std::memory_order_acquire);
  if (count <= kMaxPackedOverrides) {
    for (uint32_t i = 0; i < count; ++i) {
      const uint64_t slot = g_overrideSlots[i].load(std::memory_order_relaxed);
      if (static_cast<uint32_t>(slot >> 8) == moduleHash) {
        const uint32_t packed = static_cast<uint32_t>(slot & 0xFFu);
        return packed > 1 && static_cast<uint32_t>(static_cast<int>(level) + 2) >= packed;
      }
    }
    return ShouldLogFastGate(level, g_gate.load(std::memory_order_relaxed));
  }
  return ModuleOverrideAllows(level, ModuleName(file));
}
#endif

Sink::Sink(Level level, const char *file, int line, const char *func)
    : level_(level), file_(file), line_(line), func_(func) {}

Sink::~Sink() { Write(level_, ModuleName(file_), file_, line_, func_, buf_.str()); }

}  // namespace lang::log
