// Unit tests for the unified logging core (lang/common/logger.{h,cc}).
//
// Assert style, aligned with tests/ut/event_loop. The logger is a process-wide
// singleton, so every section re-applies its own config via Init() and runs
// sequentially. FATAL abort semantics are verified with fork/waitpid on POSIX
// and skipped on Windows.

#include "common/logger.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>
#include <vector>

#include <sys/stat.h>
#include <sys/types.h>

#ifdef _WIN32
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include <sys/utime.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utime.h>
#endif

using lang::log::Config;
using lang::log::Format;
using lang::log::Level;
using lang::log::Output;
using lang::log::RotateMode;

// ---------------------------------------------------------------------------
// Small portability helpers
// ---------------------------------------------------------------------------

static void SetEnvVar(const char *name, const char *value) {
#ifdef _WIN32
  _putenv_s(name, value);
#else
  setenv(name, value, 1);
#endif
}

static void UnsetEnvVar(const char *name) {
#ifdef _WIN32
  _putenv_s(name, "");
#else
  unsetenv(name);
#endif
}

static void ClearLogEnv() {
  static const char *kVars[] = {
    "AL_LOG_LEVEL",    "AL_LOG_MODULES",    "AL_LOG_OUTPUT",    "AL_LOG_FILE",   "AL_LOG_ROTATE",
    "AL_LOG_FILE_MAX", "AL_LOG_FILE_COUNT", "AL_LOG_KEEP_DAYS", "AL_LOG_FORMAT", "AL_LOG_COLOR",
    "AL_LOG_FLUSH",    "AL_LOG_ASYNC",      "AL_LOG_ASYNC_MAX",
  };
  for (const char *v : kVars) {
    UnsetEnvVar(v);
  }
}

static int OsPid() {
#ifdef _WIN32
  return static_cast<int>(GetCurrentProcessId());
#else
  return static_cast<int>(getpid());
#endif
}

static void MakeOneDir(const std::string &dir) {
#ifdef _WIN32
  _mkdir(dir.c_str());
#else
  mkdir(dir.c_str(), 0755);
#endif
}

static std::string ReadFileOrEmpty(const std::string &path) {
  FILE *f = std::fopen(path.c_str(), "rb");
  if (f == nullptr) {
    return std::string();
  }
  std::string out;
  char buf[4096];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
    out.append(buf, n);
  }
  std::fclose(f);
  return out;
}

static bool PathExists(const std::string &path) {
  struct stat st;
  return ::stat(path.c_str(), &st) == 0;
}

// True when the directory contains any *.log entry (any name shape: extension
// only, blank stem, rotation suffixes). File-sink artifacts always carry the
// .log extension, so this catches stray files regardless of their stem.
static bool DirHasAnyLogFile(const std::string &dir) {
#ifdef _WIN32
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) {
    return false;
  }
  do {
    std::string name = fd.cFileName;
    size_t n = name.size();
    if (n >= 4 && _stricmp(name.c_str() + n - 4, ".log") == 0) {
      FindClose(h);
      return true;
    }
  } while (FindNextFileA(h, &fd));
  FindClose(h);
  return false;
#else
  DIR *d = opendir(dir.c_str());
  if (d == nullptr) {
    return false;
  }
  struct dirent *ent;
  bool found = false;
  while (!found && (ent = readdir(d)) != nullptr) {
    std::string name = ent->d_name;
    size_t n = name.size();
    if (n >= 4 && name.compare(n - 4, 4, ".log") == 0) {
      found = true;
    }
  }
  closedir(d);
  return found;
#endif
}

static size_t CountOccurrences(const std::string &hay, const std::string &needle) {
  size_t count = 0;
  size_t pos = 0;
  while ((pos = hay.find(needle, pos)) != std::string::npos) {
    ++count;
    pos += needle.size();
  }
  return count;
}

static void BackdateMTime(const std::string &path, int days) {
  std::time_t old = std::time(nullptr) - static_cast<std::time_t>(days) * 86400;
#ifdef _WIN32
  struct _utimbuf tb;
  tb.actime = old;
  tb.modtime = old;
  _utime(path.c_str(), &tb);
#else
  struct utimbuf tb;
  tb.actime = old;
  tb.modtime = old;
  utime(path.c_str(), &tb);
#endif
}

// Redirects a stdio stream to a file for the lifetime of the capture, then
// restores it. Reading the capture file is valid only after the object died
// or after fflush (done in the destructor and on every logger flush).
class StreamCapture {
 public:
  StreamCapture(std::FILE *stream, const std::string &path) : stream_(stream) {
    std::fflush(stream_);
    savedFd_ = Dup(FileNo(stream_));
    int capFd = OpenWrite(path);
    assert(capFd >= 0);
    Dup2(capFd, FileNo(stream_));
    CloseFd(capFd);
  }
  ~StreamCapture() {
    std::fflush(stream_);
    Dup2(savedFd_, FileNo(stream_));
    CloseFd(savedFd_);
  }

  StreamCapture(const StreamCapture &) = delete;
  StreamCapture &operator=(const StreamCapture &) = delete;

 private:
  static int FileNo(std::FILE *f) {
#ifdef _WIN32
    return _fileno(f);
#else
    return fileno(f);
#endif
  }
  static int Dup(int fd) {
#ifdef _WIN32
    return _dup(fd);
#else
    return dup(fd);
#endif
  }
  static int OpenWrite(const std::string &path) {
#ifdef _WIN32
    return _open(path.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY, _S_IREAD | _S_IWRITE);
#else
    return open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
#endif
  }
  static void Dup2(int from, int to) {
#ifdef _WIN32
    _dup2(from, to);
#else
    dup2(from, to);
#endif
  }
  static void CloseFd(int fd) {
#ifdef _WIN32
    _close(fd);
#else
    close(fd);
#endif
  }

  std::FILE *stream_;
  int savedFd_ = -1;
};

// Base config for file-sink tests: quiet console, unbuffered file writes.
static Config FileConfig(const std::string &path, Level level = Level::Verbose) {
  Config cfg;
  cfg.level = level;
  cfg.output = Output::None;
  cfg.filePath = path;
  cfg.flush = lang::log::FlushMode::Always;
  return cfg;
}

static std::string MakeTempDir(const char *tag) {
  std::string base;
#ifdef _WIN32
  const char *t = std::getenv("TEMP");
  base = (t != nullptr && *t != '\0') ? std::string(t) : std::string(".");
  base += "\\al_log_ut_" + std::to_string(OsPid()) + "_" + tag;
#else
  base = "/tmp/al_log_ut_" + std::to_string(OsPid()) + "_" + tag;
#endif
  MakeOneDir(base);
  return base;
}

static void RemoveDirBestEffort(const std::string &dir) {
#ifdef _WIN32
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) {
    return;
  }
  do {
    std::string name = fd.cFileName;
    if (name != "." && name != "..") {
      std::remove((dir + "\\" + name).c_str());
    }
  } while (FindNextFileA(h, &fd));
  FindClose(h);
  _rmdir(dir.c_str());
#else
  DIR *d = opendir(dir.c_str());
  if (d == nullptr) {
    return;
  }
  struct dirent *ent;
  while ((ent = readdir(d)) != nullptr) {
    std::string name = ent->d_name;
    if (name != "." && name != "..") {
      std::remove((dir + "/" + name).c_str());
    }
  }
  closedir(d);
  rmdir(dir.c_str());
#endif
}

// ---------------------------------------------------------------------------
// Sections
// ---------------------------------------------------------------------------

// Working-directory helpers for the stray-file regression test: the bug
// materialized a file named ".log" relative to the process working
// directory, so the test must inspect a controlled directory.
static std::string CurrentDir() {
#ifdef _WIN32
  char buf[MAX_PATH];
  return (_getcwd(buf, sizeof(buf)) != nullptr) ? std::string(buf) : std::string();
#else
  char buf[4096];
  return (getcwd(buf, sizeof(buf)) != nullptr) ? std::string(buf) : std::string();
#endif
}

static void ChangeDir(const std::string &dir) {
#ifdef _WIN32
  assert(_chdir(dir.c_str()) == 0);
#else
  assert(chdir(dir.c_str()) == 0);
#endif
}

static void TestModuleName() {
  // Compile-time: parent directory of __FILE__-style paths.
  static_assert(lang::log::ModuleName("lang/c/vm/vm.cc") == "vm", "module from path");
  static_assert(lang::log::ModuleName("lang/common/logger.cc") == "common", "module from path");
  static_assert(lang::log::ModuleName("a/b/c/parser.cc") == "c", "module from path");
  static_assert(lang::log::ModuleName("back\\slash\\file.cc") == "slash", "windows separator");
  static_assert(lang::log::ModuleName("bare.cc") == std::string_view("core"), "no directory");
  // The site hash is a constexpr fold of the module name.
  static_assert(lang::log::SiteModuleHash("lang/c/vm/vm.cc") == lang::log::Fnv1a("vm"), "site hash = hash of module");
  // Runtime sanity for the values used by the macros in this file.
  assert(lang::log::ModuleName(__FILE__) == "log");
}

static void TestConfigFromEnv() {
  ClearLogEnv();
  Config def = lang::log::ConfigFromEnv();
  assert(def.level == Level::Info);
  assert(def.output == Output::Stderr);
  assert(def.rotate == RotateMode::Size);
  assert(def.fileMaxBytes == 10u * 1024u * 1024u);
  assert(def.fileCount == 10);
  assert(def.keepDays == 0);
  assert(def.format == Format::Full);
  assert(def.color == lang::log::ColorMode::Auto);
  assert(def.flush == lang::log::FlushMode::Auto);
  assert(def.async == false);
  assert(def.asyncMax == 65536);
  assert(def.filePath.empty());
  assert(def.moduleOverrides.empty());

  // Level tokens, case-insensitive, invalid falls back to default.
  SetEnvVar("AL_LOG_LEVEL", "WARN");
  assert(lang::log::ConfigFromEnv().level == Level::Warning);
  SetEnvVar("AL_LOG_LEVEL", "Verbose");
  assert(lang::log::ConfigFromEnv().level == Level::Verbose);
  SetEnvVar("AL_LOG_LEVEL", "bogus");
  assert(lang::log::ConfigFromEnv().level == Level::Info);

  // Module overrides: valid segments parsed, invalid ones ignored.
  SetEnvVar("AL_LOG_MODULES", "lexer:debug, vm : OFF ,bad,nolevel:, :debug");
  Config m = lang::log::ConfigFromEnv();
  assert(m.moduleOverrides.size() == 2);
  assert(m.moduleOverrides.at("lexer") == Level::Debug);
  assert(m.moduleOverrides.at("vm") == Level::Off);

  // Numeric parsing: garbage and out-of-range fall back to defaults.
  SetEnvVar("AL_LOG_FILE_MAX", "notanumber");
  assert(lang::log::ConfigFromEnv().fileMaxBytes == 10u * 1024u * 1024u);
  SetEnvVar("AL_LOG_FILE_MAX", "4294967296");  // > uint32 max
  assert(lang::log::ConfigFromEnv().fileMaxBytes == 10u * 1024u * 1024u);
  SetEnvVar("AL_LOG_FILE_MAX", "4096");
  assert(lang::log::ConfigFromEnv().fileMaxBytes == 4096);
  SetEnvVar("AL_LOG_FILE_COUNT", "0");  // must be >= 1
  assert(lang::log::ConfigFromEnv().fileCount == 10);
  SetEnvVar("AL_LOG_FILE_COUNT", "3");
  assert(lang::log::ConfigFromEnv().fileCount == 3);
  SetEnvVar("AL_LOG_KEEP_DAYS", "5");
  assert(lang::log::ConfigFromEnv().keepDays == 5);
  SetEnvVar("AL_LOG_ASYNC_MAX", "0");  // must be > 0
  assert(lang::log::ConfigFromEnv().asyncMax == 65536);
  SetEnvVar("AL_LOG_ASYNC_MAX", "128");
  assert(lang::log::ConfigFromEnv().asyncMax == 128);

  // Enum-valued vars.
  SetEnvVar("AL_LOG_OUTPUT", "Split");
  assert(lang::log::ConfigFromEnv().output == Output::Split);
  SetEnvVar("AL_LOG_OUTPUT", "weird");
  assert(lang::log::ConfigFromEnv().output == Output::Stderr);
  SetEnvVar("AL_LOG_ROTATE", "daily");
  assert(lang::log::ConfigFromEnv().rotate == RotateMode::Daily);
  SetEnvVar("AL_LOG_FORMAT", "plain");
  assert(lang::log::ConfigFromEnv().format == Format::Plain);
  SetEnvVar("AL_LOG_COLOR", "off");
  assert(lang::log::ConfigFromEnv().color == lang::log::ColorMode::Off);
  SetEnvVar("AL_LOG_FLUSH", "never");
  assert(lang::log::ConfigFromEnv().flush == lang::log::FlushMode::Never);
  SetEnvVar("AL_LOG_ASYNC", "1");
  assert(lang::log::ConfigFromEnv().async == true);
  SetEnvVar("AL_LOG_ASYNC", "false");
  assert(lang::log::ConfigFromEnv().async == false);

  // File path: extension appended only when missing.
  ClearLogEnv();
  SetEnvVar("AL_LOG_FILE", "/tmp/x/run");
  assert(lang::log::ConfigFromEnv().filePath == "/tmp/x/run.log");
  SetEnvVar("AL_LOG_FILE", "/tmp/x/run.txt");
  assert(lang::log::ConfigFromEnv().filePath == "/tmp/x/run.txt");
  ClearLogEnv();
}

static void TestShouldLogFiltering() {
  Config cfg;
  cfg.level = Level::Info;
  lang::log::Init(cfg);
  assert(lang::log::ShouldLog(Level::Info, "x/vm/vm.cc"));
  assert(!lang::log::ShouldLog(Level::Debug, "x/vm/vm.cc"));
  assert(lang::log::ShouldLog(Level::Fatal, "x/vm/vm.cc"));

  lang::log::SetLevel(Level::Debug);
  assert(lang::log::ShouldLog(Level::Debug, "x/vm/vm.cc"));
  assert(!lang::log::ShouldLog(Level::Verbose, "x/vm/vm.cc"));

  lang::log::SetLevel(Level::Off);
  assert(!lang::log::ShouldLog(Level::Fatal, "x/vm/vm.cc"));

  // Overrides may raise a module above the global threshold.
  cfg.level = Level::Error;
  cfg.moduleOverrides["vm"] = Level::Debug;
  lang::log::Init(cfg);
  assert(lang::log::ShouldLog(Level::Debug, "x/vm/vm.cc"));
  assert(!lang::log::ShouldLog(Level::Verbose, "x/vm/vm.cc"));
  // Other modules fall back to the global threshold.
  assert(!lang::log::ShouldLog(Level::Debug, "x/lexer/lexer.cc"));
  assert(lang::log::ShouldLog(Level::Error, "x/lexer/lexer.cc"));

  // The compile-time-hashed LOG_* fast path must agree with the string path.
  constexpr uint32_t kVmHash = lang::log::SiteModuleHash("x/vm/vm.cc");
  constexpr uint32_t kLexerHash = lang::log::SiteModuleHash("x/lexer/lexer.cc");
  assert(lang::log::ShouldLog<kVmHash>(Level::Debug, "x/vm/vm.cc"));
  assert(!lang::log::ShouldLog<kVmHash>(Level::Verbose, "x/vm/vm.cc"));
  assert(!lang::log::ShouldLog<kLexerHash>(Level::Debug, "x/lexer/lexer.cc"));
  assert(lang::log::ShouldLog<kLexerHash>(Level::Error, "x/lexer/lexer.cc"));

  // An Off override silences a module entirely; others keep logging.
  cfg.level = Level::Verbose;
  cfg.moduleOverrides.clear();
  cfg.moduleOverrides["vm"] = Level::Off;
  lang::log::Init(cfg);
  assert(!lang::log::ShouldLog(Level::Fatal, "x/vm/vm.cc"));
  assert(lang::log::ShouldLog(Level::Fatal, "x/lexer/lexer.cc"));
  assert(!lang::log::ShouldLog<kVmHash>(Level::Fatal, "x/vm/vm.cc"));
  assert(lang::log::ShouldLog<kLexerHash>(Level::Fatal, "x/lexer/lexer.cc"));

  // More than kMaxPackedOverrides entries spills to the mutex-protected map;
  // both paths must agree.
  cfg.level = Level::Error;
  cfg.moduleOverrides.clear();
  for (int m = 0; m < 12; ++m) {
    cfg.moduleOverrides["mod" + std::to_string(m)] = Level::Debug;
  }
  cfg.moduleOverrides["vm"] = Level::Off;
  lang::log::Init(cfg);
  assert(cfg.moduleOverrides.size() > lang::log::kMaxPackedOverrides);
  assert(!lang::log::ShouldLog(Level::Fatal, "x/vm/vm.cc"));
  assert(lang::log::ShouldLog(Level::Fatal, "x/lexer/lexer.cc"));
  assert(!lang::log::ShouldLog<kVmHash>(Level::Fatal, "x/vm/vm.cc"));
  assert(lang::log::ShouldLog<kLexerHash>(Level::Fatal, "x/lexer/lexer.cc"));

  // Restore a permissive state for later sections.
  lang::log::Init(Config());
}

static void TestFormatPrefixes(const std::string &dir) {
  // Full: date time P<pid> T<tid8hex> [C<coro>] LEVEL [file:line func] msg.
  {
    std::string path = dir + "/fmt_full.log";
    lang::log::Init(FileConfig(path));
    LOG_I << "fmt-msg";
    lang::log::Flush();
    std::string content = ReadFileOrEmpty(path);
    assert(content.find(" INFO [test_logger.cc:") != std::string::npos);
    assert(content.find("fmt-msg\n") != std::string::npos);
    assert(content.find(" P" + std::to_string(OsPid()) + " ") != std::string::npos);
    size_t tPos = content.find(" T");
    assert(tPos != std::string::npos);
    for (size_t i = 0; i < 8; ++i) {
      char c = content[tPos + 2 + i];
      assert(std::strchr("0123456789abcdef", c) != nullptr);
    }
    // Coro id omitted when 0.
    assert(content.find(" C") == std::string::npos);
  }
  // Brief: HH:MM:SS.mmm L [file:line] msg.
  {
    std::string path = dir + "/fmt_brief.log";
    Config cfg = FileConfig(path);
    cfg.format = Format::Brief;
    lang::log::Init(cfg);
    LOG_W << "brief-msg";
    lang::log::Flush();
    std::string content = ReadFileOrEmpty(path);
    assert(content.size() > 10);
    assert(content[2] == ':' && content[5] == ':' && content[8] == '.');
    assert(content.find(" W [test_logger.cc:") != std::string::npos);
    assert(content.find("brief-msg\n") != std::string::npos);
    // No pid/coroutine fields in brief format.
    assert(content.find(" P") == std::string::npos);
  }
  // Plain: message only.
  {
    std::string path = dir + "/fmt_plain.log";
    Config cfg = FileConfig(path);
    cfg.format = Format::Plain;
    lang::log::Init(cfg);
    LOG_E << "plain-msg";
    lang::log::Flush();
    assert(ReadFileOrEmpty(path) == "plain-msg\n");
  }
}

static void TestOutputIsolation(const std::string &dir) {
  std::string capOut = dir + "/cap_out.txt";
  std::string capErr = dir + "/cap_err.txt";
  std::string path = dir + "/out_iso.log";

  // AL_LOG_OUTPUT=none: console silent, file sink still receives the line.
  {
    ClearLogEnv();
    SetEnvVar("AL_LOG_OUTPUT", "none");
    SetEnvVar("AL_LOG_FILE", path.c_str());
    SetEnvVar("AL_LOG_FLUSH", "always");
    lang::log::Init(lang::log::ConfigFromEnv());
    StreamCapture capStdout(stdout, capOut);
    StreamCapture capStderr(stderr, capErr);
    LOG_I << "none-msg";
    lang::log::Flush();
  }
  assert(ReadFileOrEmpty(capOut).empty());
  assert(ReadFileOrEmpty(capErr).empty());
  assert(ReadFileOrEmpty(path).find("none-msg\n") != std::string::npos);

  // Split: Info and below go to stdout, Warning and above to stderr.
  {
    ClearLogEnv();
    SetEnvVar("AL_LOG_OUTPUT", "split");
    SetEnvVar("AL_LOG_FLUSH", "always");
    Config cfg = lang::log::ConfigFromEnv();
    cfg.level = Level::Verbose;
    lang::log::Init(cfg);
    {
      StreamCapture capStdout(stdout, capOut);
      StreamCapture capStderr(stderr, capErr);
      LOG_I << "split-info";
      LOG_W << "split-warn";
      lang::log::Flush();
    }
    std::string out = ReadFileOrEmpty(capOut);
    std::string err = ReadFileOrEmpty(capErr);
    assert(out.find("split-info") != std::string::npos);
    assert(out.find("split-warn") == std::string::npos);
    assert(err.find("split-warn") != std::string::npos);
    assert(err.find("split-info") == std::string::npos);
  }
  ClearLogEnv();
}

static void TestSizeRotation(const std::string &dir) {
  std::string base = dir + "/rot.log";
  Config cfg = FileConfig(base, Level::Info);
  cfg.format = Format::Plain;
  cfg.fileMaxBytes = 200;  // 4 lines of 41 bytes per file
  cfg.fileCount = 2;
  lang::log::Init(cfg);

  const std::string line(40, 'x');
  for (int i = 0; i < 100; ++i) {
    lang::log::Write(Level::Info, "core", __FILE__, __LINE__, __func__, line);
  }
  lang::log::Flush();

  assert(PathExists(base));
  assert(PathExists(dir + "/rot.1.log"));
  assert(PathExists(dir + "/rot.2.log"));
  assert(!PathExists(dir + "/rot.3.log"));
  // Deterministic content: every kept file holds exactly 4 full lines.
  assert(CountOccurrences(ReadFileOrEmpty(base), line + "\n") == 4);
  assert(CountOccurrences(ReadFileOrEmpty(dir + "/rot.1.log"), line + "\n") == 4);
  assert(CountOccurrences(ReadFileOrEmpty(dir + "/rot.2.log"), line + "\n") == 4);
}

static void TestFileCountShrink(const std::string &dir) {
  // Seed rotated files .1..5 (as if fileCount used to be 4), then reopen with
  // fileCount=2: the stale .3..5 files must be removed on open.
  std::string base = dir + "/shrink.log";
  for (int i = 1; i <= 5; ++i) {
    FILE *f = std::fopen((dir + "/shrink." + std::to_string(i) + ".log").c_str(), "wb");
    assert(f != nullptr);
    std::fputs("old\n", f);
    std::fclose(f);
  }

  Config cfg = FileConfig(base, Level::Info);
  cfg.format = Format::Plain;
  cfg.fileCount = 2;
  lang::log::Init(cfg);
  lang::log::Write(Level::Info, "core", __FILE__, __LINE__, __func__, "shrink-msg");
  lang::log::Flush();

  assert(PathExists(dir + "/shrink.1.log"));  // within fileCount: kept
  assert(PathExists(dir + "/shrink.2.log"));  // within fileCount: kept
  assert(!PathExists(dir + "/shrink.3.log"));
  assert(!PathExists(dir + "/shrink.4.log"));
  assert(!PathExists(dir + "/shrink.5.log"));
  assert(ReadFileOrEmpty(base).find("shrink-msg\n") != std::string::npos);
}

static void TestKeepDays(const std::string &dir) {
  // Seed a backdated rotated file and a fresh one, then force a file open:
  // the open runs the stale cleanup.
  std::string base = dir + "/kd.log";
  FILE *f = std::fopen((dir + "/kd.1.log").c_str(), "wb");
  assert(f != nullptr);
  std::fputs("old\n", f);
  std::fclose(f);
  f = std::fopen((dir + "/kd.2.log").c_str(), "wb");
  assert(f != nullptr);
  std::fputs("fresh\n", f);
  std::fclose(f);
  // Unrelated files that merely share the prefix must never be touched.
  f = std::fopen((dir + "/kdnotes.log").c_str(), "wb");  // non-numeric middle
  assert(f != nullptr);
  std::fputs("unrelated\n", f);
  std::fclose(f);
  f = std::fopen((dir + "/kdfoo.1.log").c_str(), "wb");  // different stem
  assert(f != nullptr);
  std::fputs("otherstem\n", f);
  std::fclose(f);
  BackdateMTime(dir + "/kd.1.log", 3);
  BackdateMTime(dir + "/kdnotes.log", 3);
  BackdateMTime(dir + "/kdfoo.1.log", 3);

  Config cfg = FileConfig(base, Level::Info);
  cfg.keepDays = 1;
  lang::log::Init(cfg);
  lang::log::Write(Level::Info, "core", __FILE__, __LINE__, __func__, "keepdays-msg");
  lang::log::Flush();

  assert(!PathExists(dir + "/kd.1.log"));    // older than keepDays: removed
  assert(PathExists(dir + "/kd.2.log"));     // fresh: kept
  assert(PathExists(dir + "/kdnotes.log"));  // prefix-only match: preserved
  assert(PathExists(dir + "/kdfoo.1.log"));  // other stem: preserved
  assert(ReadFileOrEmpty(dir + "/kdnotes.log") == "unrelated\n");
  assert(ReadFileOrEmpty(base).find("keepdays-msg\n") != std::string::npos);
}

static void TestMultithreadedIntegrity(const std::string &dir) {
  std::string path = dir + "/mt.log";
  Config cfg = FileConfig(path, Level::Debug);
  lang::log::Init(cfg);

  const int kThreads = 4;
  const int kLines = 1000;
  std::vector<std::thread> workers;
  for (int t = 0; t < kThreads; ++t) {
    workers.emplace_back([t] {
      for (int i = 0; i < 1000; ++i) {
        LOG_D << "mt-t" << t << "-i" << i;
      }
    });
  }
  for (std::thread &w : workers) {
    w.join();
  }
  lang::log::Flush();

  std::string content = ReadFileOrEmpty(path);
  size_t total = 0;
  for (int t = 0; t < kThreads; ++t) {
    total += CountOccurrences(content, "mt-t" + std::to_string(t) + "-i");
    // Every line of every thread must be present exactly once.
    for (int i = 0; i < kLines; ++i) {
      std::string needle = "mt-t" + std::to_string(t) + "-i" + std::to_string(i) + "\n";
      assert(CountOccurrences(content, needle) == 1);
    }
  }
  assert(total == static_cast<size_t>(kThreads) * kLines);
}

static void TestAsyncAndErrorBypass(const std::string &dir) {
  std::string path = dir + "/async.log";
  Config cfg = FileConfig(path, Level::Debug);
  cfg.async = true;
  lang::log::Init(cfg);

  // Error+ bypasses the async queue and lands in the file synchronously.
  lang::log::Write(Level::Error, "core", __FILE__, __LINE__, __func__, "async-err");
  assert(ReadFileOrEmpty(path).find("async-err\n") != std::string::npos);

  // Info goes through the bounded queue; Flush() waits for the worker.
  lang::log::Write(Level::Info, "core", __FILE__, __LINE__, __func__, "async-info");
  lang::log::Flush();
  assert(ReadFileOrEmpty(path).find("async-info\n") != std::string::npos);

  // Switching back to sync mode drains and joins the worker.
  cfg.async = false;
  lang::log::Init(cfg);
  assert(ReadFileOrEmpty(path).find("async-info\n") != std::string::npos);
}

#ifndef _WIN32
static void TestFatalAborts(const std::string &dir) {
  std::string path = dir + "/fatal.log";
  pid_t pid = fork();
  assert(pid >= 0);
  if (pid == 0) {
    // Child: a fresh Init so inherited state does not matter.
    lang::log::Init(FileConfig(path, Level::Info));
    LOG_F << "fatal-message-xyz";
    _exit(0);  // not reached: LOG_F aborts
  }
  int status = 0;
  assert(waitpid(pid, &status, 0) == pid);
  assert(WIFSIGNALED(status));
  assert(WTERMSIG(status) == SIGABRT);
  // The FATAL line was flushed before the abort.
  std::string content = ReadFileOrEmpty(path);
  assert(content.find("FATAL") != std::string::npos);
  assert(content.find("fatal-message-xyz\n") != std::string::npos);
}
#endif

static void TestCoroutineIdField(const std::string &dir) {
  // Active coroutine: the C field carries the decimal id.
  {
    std::string path = dir + "/coro_on.log";
    lang::log::Init(FileConfig(path));
    lang::log::SetCoroutineId(0x1234);
    assert(lang::log::GetCoroutineId() == 0x1234);
    LOG_I << "coro-on-msg";
    lang::log::Flush();
    std::string content = ReadFileOrEmpty(path);
    assert(content.find(" C4660 ") != std::string::npos);
    assert(content.find("coro-on-msg\n") != std::string::npos);
  }
  // Id 0: the C field is omitted entirely.
  {
    std::string path = dir + "/coro_off.log";
    lang::log::Init(FileConfig(path));
    lang::log::SetCoroutineId(0);
    LOG_I << "coro-off-msg";
    lang::log::Flush();
    std::string content = ReadFileOrEmpty(path);
    assert(content.find(" C") == std::string::npos);
    assert(content.find("coro-off-msg\n") != std::string::npos);
  }
}

static void TestEmptyPathDisablesFileSink(const std::string &dir) {
  // The "empty filePath = file sink disabled" contract: a default config must
  // never materialize a file, not even the extension-only ".log" the buggy
  // EnsureLogExt-on-empty produced in the working directory on the first
  // record. Verified inside a controlled working directory.
  const std::string savedDir = CurrentDir();
  assert(!savedDir.empty());
  ChangeDir(dir);
  Config cfg;
  cfg.output = Output::None;
  cfg.flush = lang::log::FlushMode::Always;
  lang::log::Init(cfg);
  lang::log::Write(Level::Error, "core", __FILE__, __LINE__, __func__, "no-sink-msg");
  lang::log::Flush();
  assert(!PathExists(dir + "/.log"));
  // A whitespace-only AL_LOG_FILE value (e.g. a shell accident like
  // "set AL_LOG_FILE= ") must behave like unset: trimming it to empty keeps
  // the sink off instead of appending ".log" to the blank name. The file name
  // depends on the exact whitespace, so assert on the whole directory: no
  // *.log entry of any shape may appear.
  MakeOneDir(dir + "/blank");
  ChangeDir(dir + "/blank");
  ClearLogEnv();
  SetEnvVar("AL_LOG_FILE", "  ");
  SetEnvVar("AL_LOG_OUTPUT", "none");
  SetEnvVar("AL_LOG_FLUSH", "always");
  lang::log::Init(lang::log::ConfigFromEnv());
  lang::log::Write(Level::Error, "core", __FILE__, __LINE__, __func__, "blank-env-msg");
  lang::log::Flush();
  assert(!DirHasAnyLogFile(dir + "/blank"));
  ClearLogEnv();
  ChangeDir(dir);
  // Control: an explicit path still opens the file sink, so the negative
  // asserts above prove disablement rather than a broken sink.
  lang::log::Init(FileConfig(dir + "/explicit.log", Level::Info));
  lang::log::Write(Level::Error, "core", __FILE__, __LINE__, __func__, "explicit-msg");
  lang::log::Flush();
  assert(ReadFileOrEmpty(dir + "/explicit.log").find("explicit-msg\n") != std::string::npos);
  lang::log::Init(Config());
  ChangeDir(savedDir);
}

int main() {
  ClearLogEnv();
  lang::log::Init(Config());  // sanitize inherited environment state

  TestModuleName();
  TestConfigFromEnv();
  TestShouldLogFiltering();

  std::string dir = MakeTempDir("main");
  TestFormatPrefixes(dir);
  TestOutputIsolation(dir);
  TestSizeRotation(dir);
  TestFileCountShrink(dir);
  TestKeepDays(dir);
  TestMultithreadedIntegrity(dir);
  TestAsyncAndErrorBypass(dir);
#ifndef _WIN32
  TestFatalAborts(dir);
#endif
  TestCoroutineIdField(dir);
  TestEmptyPathDisablesFileSink(dir);
  RemoveDirBestEffort(dir);

  lang::log::Shutdown();
  return 0;
}
