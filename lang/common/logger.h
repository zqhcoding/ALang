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

// Unified logging core for the A-Lang C++ implementation (lang/, py/).
//
// Stream style (glog-like), type safe, no third-party dependencies:
//
//   LOG_D << "loading module " << name;            // debug
//   LOG_I << "module " << name << " loaded";       // info
//   LOG_E << "open failed: " << path;              // error
//
// Disabled log sites skip argument evaluation entirely (the glog
// conditional-expression trick), so a filtered site costs one atomic load.
//
// Runtime configuration is environment driven (AL_LOG_* prefix), see
// A_LANG_SPECIFICATION.md section 24 for the full reference:
//
//   AL_LOG_LEVEL    global threshold (default: info)
//   AL_LOG_MODULES  per-module overrides, e.g. "lexer:debug,vm:off"
//   AL_LOG_OUTPUT   console destination: stderr|stdout|split|none
//   AL_LOG_FILE     file sink base path (enables file output)
//   ...             rotation / cleanup / format / color / flush / async
//
// The module name is derived from __FILE__ (parent directory name) at
// compile time; sources outside a named directory map to "core".

#ifndef __COMMON_LOGGER_H__
#define __COMMON_LOGGER_H__

#include <atomic>
#include <cstdint>
#include <map>
#include <sstream>
#include <string>
#include <string_view>

namespace lang::log {

// Exported surface of the logging core. With -fvisibility=hidden builds the
// lang shared library must still export these symbols so every DSO in the
// process (liblang, _py, ...) shares ONE logger instance: a second instance
// would parse the environment twice and run two file sinks / async workers.
//
// On MSVC the macro expands to dllexport only while compiling the dedicated
// logger object that goes into lang.dll (LANG_LOG_BUILDING). Every other
// consumer compiles plain declarations: functions resolve against the
// lang.dll import library without dllimport, and the gate state (data) is
// never touched cross-module — see LangLogGate() below.
#if defined(__GNUC__) || defined(__clang__)
#define LANG_LOG_API __attribute__((visibility("default")))
#elif defined(_WIN32) && defined(LANG_LOG_BUILDING)
#define LANG_LOG_API __declspec(dllexport)
#else
#define LANG_LOG_API
#endif

enum class Level : int {
  Off = -1,  // only used as a module override value (AL_LOG_MODULES=mod:off)
  Verbose = 0,
  Debug = 1,
  Info = 2,
  Warning = 3,
  Error = 4,
  Fatal = 5,
};

enum class Output : int { Stderr, Stdout, Split, None };
enum class RotateMode : int { Size, Daily };
enum class Format : int { Full, Brief, Plain };
enum class ColorMode : int { Auto, On, Off };
enum class FlushMode : int { Auto, Always, Never };

struct Config {
  Level level = Level::Info;
  std::map<std::string, Level> moduleOverrides;
  Output output = Output::Stderr;
  std::string filePath;  // empty = file sink disabled
  RotateMode rotate = RotateMode::Size;
  size_t fileMaxBytes = 10u * 1024u * 1024u;  // 0 = unlimited
  int fileCount = 10;                         // rotated files kept
  int keepDays = 0;                           // 0 = no age-based cleanup
  Format format = Format::Full;
  ColorMode color = ColorMode::Auto;
  FlushMode flush = FlushMode::Auto;  // auto: flush Warning and above
  bool async = false;                 // background thread writes the file sink
  size_t asyncMax = 65536;            // bounded queue capacity
};

// Parses the AL_LOG_* environment variables; unknown or invalid values fall
// back to defaults. Exposed for tests.
LANG_LOG_API Config ConfigFromEnv();

// Programmatic initialization (tests / embedders). May be called instead of
// the lazy environment-based init triggered by the first ShouldLog() call;
// whichever runs first wins, later calls re-apply the given config.
LANG_LOG_API void Init(const Config &cfg);

LANG_LOG_API void SetLevel(Level level);

// Fast gate used by the LOG_* macros. The disabled path is fully inline: one
// relaxed atomic load and no module-name work. Backing state lives in
// logger.cc, is statically initialized to the default config (threshold Info,
// no module overrides), and is re-applied from the environment at static-init
// time.
//
// g_gate packing: bits [3:0] = global threshold + 2 (8 encodes Level::Off =
// everything disabled), bit 4 = module overrides present.
LANG_LOG_API extern std::atomic<uint32_t> g_gate;

// Module-override table for the fast path: up to kMaxPackedOverrides entries,
// each packed into one atomic slot as (hash32 << 8) | packedLevel, where
// packedLevel is level + 2 (1 encodes Off). Published under the logger mutex;
// read lock-free (count is release-published, slots are read after an acquire
// count load). More than kMaxPackedOverrides entries sets g_overrideCount to
// kOverrideSpill and readers fall back to the mutex-protected map in
// ModuleOverrideAllows(). A transient mix of old/new entries during a
// reconfiguration is harmless (worst case: one line filtered by the previous
// config for a few nanoseconds).
constexpr uint32_t kMaxPackedOverrides = 8;
constexpr uint32_t kOverrideSpill = 0xFFFFFFFFu;
LANG_LOG_API extern std::atomic<uint64_t> g_overrideSlots[kMaxPackedOverrides];
LANG_LOG_API extern std::atomic<uint32_t> g_overrideCount;

LANG_LOG_API bool ModuleOverrideAllows(Level level, std::string_view module);

// Branch prediction hint: log sites are expected to be disabled (the default
// config), so the compiler keeps the emission code out of the hot path.
#if defined(__GNUC__) || defined(__clang__)
#define LANG_LOG_EXPECT(expr, val) (__builtin_expect(!!(expr), (val)))
#else
#define LANG_LOG_EXPECT(expr, val) (expr)
#endif

// Returns the parent directory name of a source path ("lang/c/vm/vm.cc" ->
// "vm"). Constexpr over the __FILE__ literal; handles both '/' and '\\'
// separators. Paths without a parent directory map to "core".
constexpr std::string_view ModuleName(const char *path) {
  const char *last = nullptr;
  const char *prev = nullptr;
  for (const char *p = path; *p != '\0'; ++p) {
    if (*p == '/' || *p == '\\') {
      prev = last;
      last = p;
    }
  }
  if (last == nullptr) {
    return std::string_view("core", 4);
  }
  if (prev == nullptr) {
    return std::string_view(path, static_cast<size_t>(last - path));
  }
  return std::string_view(prev + 1, static_cast<size_t>(last - prev - 1));
}

// FNV-1a 32-bit; constexpr so log sites fold the module hash at compile time.
constexpr uint32_t Fnv1a(std::string_view s) {
  uint32_t h = 2166136261u;
  for (char c : s) {
    h ^= static_cast<uint8_t>(c);
    h *= 16777619u;
  }
  return h;
}

// Compile-time per-site module hash: SiteModuleHash(__FILE__) is a constant
// expression, and the template parameter of ShouldLog forces that evaluation
// (a plain function argument would not guarantee constant folding).
constexpr uint32_t SiteModuleHash(const char *path) {
  return Fnv1a(ModuleName(path));
}

inline bool ShouldLogFastGate(Level level, const uint32_t gate) {
  return static_cast<uint32_t>(static_cast<int>(level) + 2) >= (gate & 0xFu);
}

#ifdef _WIN32
// Windows: the gate state is data owned by lang.dll, and MSVC cannot
// interpose data symbols (dllimport would be required on every referencing
// TU, which the shared object libraries cannot provide). The gate is
// therefore reached through these exported functions; one call replaces the
// relaxed atomic load of the POSIX path.
LANG_LOG_API uint32_t LangLogGate();

// Lock-free packed-override check + global-threshold fallback; falls back to
// the mutex-protected map when more than kMaxPackedOverrides are configured.
LANG_LOG_API bool LangLogOverrideAllows(Level level, uint32_t moduleHash, const char *file);
#endif

// Runtime-string variant (tests, embedders): hashes the module at run time and
// checks overrides via the mutex-protected map. LOG_* macros use the
// compile-time-hashed template overload below instead.
inline bool ShouldLog(Level level, const char *file) {
#ifdef _WIN32
  const uint32_t gate = LangLogGate();
#else
  const uint32_t gate = g_gate.load(std::memory_order_relaxed);
#endif
  if (LANG_LOG_EXPECT((gate & 0x10u) == 0, 1)) {
    return ShouldLogFastGate(level, gate);
  }
  return ModuleOverrideAllows(level, ModuleName(file));
}

// LOG_* fast path: the module hash is a compile-time constant (template
// parameter), so with overrides configured the check is a lock-free scan of
// the packed table — no mutex, no allocation, no path scan.
template <uint32_t kModuleHash>
inline bool ShouldLog(Level level, const char *file) {
#ifdef _WIN32
  const uint32_t gate = LangLogGate();
#else
  const uint32_t gate = g_gate.load(std::memory_order_relaxed);
#endif
#ifdef _WIN32
  return LangLogOverrideAllows(level, kModuleHash, file);
#else
  const uint32_t count = g_overrideCount.load(std::memory_order_acquire);
  if (count <= kMaxPackedOverrides) {
    for (uint32_t i = 0; i < count; ++i) {
      const uint64_t slot = g_overrideSlots[i].load(std::memory_order_relaxed);
      if (static_cast<uint32_t>(slot >> 8) == kModuleHash) {
        const uint32_t packed = static_cast<uint32_t>(slot & 0xFFu);
        // packed == 1 encodes Off (silence the module); otherwise the packed
        // value is threshold + 2, so the same unsigned compare as the fast
        // gate applies.
        return packed > 1 && static_cast<uint32_t>(static_cast<int>(level) + 2) >= packed;
      }
    }
    // No entry for this module: fall back to the global threshold (Level::Off
    // maps to 8 and disables every level via the same unsigned compare).
    return ShouldLogFastGate(level, gate);
  }
  // More than kMaxPackedOverrides overrides: mutex-protected exact match.
  return ModuleOverrideAllows(level, ModuleName(file));
#endif
}

// Emits one already-formatted message (called by Sink's destructor).
LANG_LOG_API void Write(Level level, std::string_view module, const char *file, int line, const char *func, const std::string &msg);

LANG_LOG_API void Flush();
LANG_LOG_API void Shutdown();

// Coroutine tag for log lines; 0 means "not in a coroutine" (field omitted).
LANG_LOG_API void SetCoroutineId(uint64_t id);
LANG_LOG_API uint64_t GetCoroutineId();

// Buffered stream collected by one log statement; the destructor forwards the
// rendered line to Write(). Only constructed when the level check passed.
//
// The constructor is defined out-of-line in logger.cc on purpose: an inline
// std::ostringstream construction would be expanded at every log site and
// bloat hot instruction handlers by several KB each.
class LANG_LOG_API Sink {
 public:
  Sink(Level level, const char *file, int line, const char *func);

  template <typename T>
  Sink &operator<<(const T &val) {
    buf_ << val;
    return *this;
  }
  Sink &operator<<(std::ostream &(*manip)(std::ostream &)) {
    buf_ << manip;
    return *this;
  }

  ~Sink();

 private:
  Level level_;
  const char *file_;
  int line_;
  const char *func_;
  std::ostringstream buf_;

  Sink(const Sink &) = delete;
  Sink &operator=(const Sink &) = delete;
};

// Absorbs the fully rendered `Sink << ...` chain so both arms of the macro
// conditional have type void (classic glog trick).
struct Voidify {
  void operator&(Sink &) const {}
  void operator&(const Sink &) const {}
};

}  // namespace lang::log

#define LOG_IMPL(level)                                                                        \
  (!LANG_LOG_EXPECT(                                                                          \
     ::lang::log::ShouldLog<::lang::log::SiteModuleHash(__FILE__)>((level), __FILE__), 0))    \
    ? (void)0                                                                                \
    : ::lang::log::Voidify() & ::lang::log::Sink((level), __FILE__, __LINE__, __func__)

#define LOG_V LOG_IMPL(::lang::log::Level::Verbose)
#define LOG_D LOG_IMPL(::lang::log::Level::Debug)
#define LOG_I LOG_IMPL(::lang::log::Level::Info)
#define LOG_W LOG_IMPL(::lang::log::Level::Warning)
#define LOG_E LOG_IMPL(::lang::log::Level::Error)
#define LOG_F LOG_IMPL(::lang::log::Level::Fatal)

#endif  // __COMMON_LOGGER_H__
