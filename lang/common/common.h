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

#ifndef __COMMON_COMMON_H__
#define __COMMON_COMMON_H__

#ifdef _WIN32
#ifndef ALANG_SSIZE_T_DEFINED
#define ALANG_SSIZE_T_DEFINED
#include <BaseTsd.h>
typedef SSIZE_T ssize_t;
#endif
#ifndef __attribute__
#define __attribute__(x)
#endif
#endif

#include <codecvt>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <locale>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>

#include "common/eaw_tables.h"
#include "common/logger.h"
#include "common/utf8.h"

// Stage-classified error-code prefix for diagnostics ([AL1xxx]/[AL2xxx]/
// [AL3xxx]); defined in diagnostic.cc, declared here to avoid an include
// cycle (diagnostic.h builds on this header's ReportError).
namespace lang {
namespace frontend {
std::string DiagStageCodePrefix();
// Diagnostic output stream (process-global; default stderr -- the script's
// stdout is program data) and the --stdout-diagnostics transition valve.
std::ostream *&DiagOutputStream();
void SetDiagOutputStream(std::ostream *stream);
}  // namespace frontend
}  // namespace lang

#define ENDL '\n'

#define TO_STR(s) #s

#ifndef CHECK_IF_NULL
#define CHECK_IF_NULL(a)                                    \
  if (a == nullptr) {                                       \
    LOG_E << '\'' << TO_STR(a) << "\' should not be null."; \
    exit(EXIT_FAILURE);                                     \
  }
#endif

#define CHECK_IF_FAIL(a)                                         \
  if (!(a)) {                                                    \
    LOG_E << '\'' << TO_STR(a) << "\' is not true. check fail."; \
    exit(EXIT_FAILURE);                                          \
  }

#define EVER \
  ;          \
  ;

// Meyer's Singleton
// In-memory source cache for inline code strings (e.g. --code mode)
inline std::unordered_map<std::string, std::string> &SourceCache() {
  static std::unordered_map<std::string, std::string> cache;  // ODR (One Definition Rule)
  return cache;
}
inline std::mutex &SourceCacheMutex() {
  static std::mutex mtx;
  return mtx;
}
inline void StoreSource(const std::string &filename, const std::string &content) {
  std::lock_guard<std::mutex> lock(SourceCacheMutex());
  SourceCache()[filename] = content;
}

static inline std::string ReadSourceLine(const std::string &filename, int line) {
  // Check in-memory cache first
  {
    std::lock_guard<std::mutex> lock(SourceCacheMutex());
    auto it = SourceCache().find(filename);
    if (it != SourceCache().end()) {
      std::string lineStr;
      size_t start = 0;
      for (int i = 1; i <= line; ++i) {
        size_t end = it->second.find('\n', start);
        if (end == std::string::npos) {
          if (i == line) {
            lineStr = it->second.substr(start);
            break;
          }
          return "";
        }
        if (i == line) {
          lineStr = it->second.substr(start, end - start);
          break;
        }
        start = end + 1;
      }
      if (!lineStr.empty() && lineStr.back() == '\r') {
        lineStr.pop_back();
      }
      return lineStr;
    }
  }
  // Fall back to file read
  std::ifstream file(filename);
  if (!file.is_open()) {
    return "";
  }
  std::string lineStr;
  for (int i = 1; i <= line; ++i) {
    if (!std::getline(file, lineStr)) {
      return "";
    }
  }
  if (!lineStr.empty() && lineStr.back() == '\r') {
    lineStr.pop_back();
  }
  // A BOM'd source file reports line 1 positions relative to the line the
  // lexer sees (BOM already stripped there); strip it here too so the caret
  // stays aligned.
  if (line == 1 && lineStr.size() >= 3 && static_cast<unsigned char>(lineStr[0]) == 0xEF &&
      static_cast<unsigned char>(lineStr[1]) == 0xBB && static_cast<unsigned char>(lineStr[2]) == 0xBF) {
    lineStr.erase(0, 3);
  }
  return lineStr;
}

// Terminal display width of the byte range [begin, begin+len) for caret
// alignment: valid UTF-8 sequences contribute their East-Asian
// width (2 cells for Wide/Fullwidth, 1 otherwise), any invalid byte counts
// as 1 cell. A sequence cut off at the range end is not counted.
static inline int DisplayWidthRange(const char *begin, size_t len) {
  int width = 0;
  size_t i = 0;
  while (i < len) {
    uint32_t cp;
    int seqLen;
    const size_t maxLen = (len - i < 4) ? (len - i) : 4;
    if (!lang::DecodeUtf8Sequence(begin + i, maxLen, &cp, &seqLen)) {
      ++i;
      ++width;
      continue;
    }
    if (static_cast<size_t>(seqLen) > len - i) {
      break;
    }
    width += lang::UnicodeDisplayWidth(cp);
    i += static_cast<size_t>(seqLen);
  }
  return width;
}

static inline void ReportError(const std::string &filename, const int line, const int col, const int colLen,
                               const std::string &msg) {
  // Error-code prefix at line start (stage classification, defined in
  // diagnostic.cc; declaration here avoids a common.h <-> diagnostic.h
  // include cycle): keeps "file:line:col: <class>: <msg>" intact for
  // text-pattern tooling.
  const std::string codePrefix = lang::frontend::DiagStageCodePrefix();
  // Diagnostics render on stderr (the script's stdout is program data);
  // --stdout-diagnostics retargets the stream for legacy pipelines. std::cerr
  // is unit-buffered and VM program output is a raw ::write, so with 2>&1 the
  // merged stream order equals the real emission order -- no buffering
  // reordering is possible.
  std::ostream &diag = *lang::frontend::DiagOutputStream();
  if (line <= 0) {
    diag << codePrefix << filename << ": " << msg << '\n';
    return;
  }
  // Clamp the caret span to the actual source line. Exception positions can
  // be garbage (e.g. synthesized exceptions whose node never recorded
  // positions); without clamping a bogus colLen prints gigabytes of '~'.
  std::string src;
  if (!filename.empty() && filename != "<cached>") {
    src = ReadSourceLine(filename, line);
  }
  int safeCol = col;
  int safeColLen = colLen;
  if (!src.empty()) {
    const int lineLen = static_cast<int>(src.size());
    if (safeCol < 0) {
      safeCol = 0;
    }
    if (safeCol > lineLen) {
      safeCol = lineLen;
    }
    if (safeColLen < 1) {
      safeColLen = 1;
    }
    if (safeCol + safeColLen > lineLen + 1) {
      safeColLen = lineLen + 1 - safeCol;
    }
  }
  diag << codePrefix << filename << ':' << line << ':' << (safeCol + 1) << ": " << msg << '\n';
  if (!src.empty()) {
    diag << "    " << src << '\n';
    // Caret alignment uses terminal display width (East-Asian wide/fullwidth = 2 cells): a
    // CJK/wide character before the error position occupies 2 terminal cells
    // but 1 codepoint, so byte-offset spacing would drift. The printed
    // line:col number above stays byte-based for tooling compatibility.
    const int displayCol = DisplayWidthRange(src.data(), static_cast<size_t>(safeCol));
    diag << "    ";
    for (int i = 0; i < displayCol; ++i) {
      diag << ' ';
    }
    diag << '^';
    const int displayLen = DisplayWidthRange(src.data() + safeCol, static_cast<size_t>(safeColLen)) - 1;
    for (int i = 0; i < displayLen; ++i) {
      diag << '~';
    }
    diag << '\n';
  }
}

static inline void ReportError(const std::string &filename, const int line, const int col, const std::string &msg) {
  ReportError(filename, line, col, 1, msg);
}

// Non-fatal compile diagnostic (spec section 8.2.1). Reuses the ReportError source-span
// layout with a "warning: " headline prefix; compilation continues and the
// exit code is unaffected. Suppressed entirely when AL_WARN_SUPPRESS is set to a
// non-empty value other than "0".
static inline void ReportWarning(const std::string &filename, const int line, const int col, const int colLen,
                                 const std::string &msg) {
  const char *noWarn = std::getenv("AL_WARN_SUPPRESS");
  if (noWarn != nullptr && noWarn[0] != '\0' && std::string(noWarn) != "0") {
    return;
  }
  ReportError(filename, line, col, colLen, "warning: " + msg);
  // Flush so a compile-time warning lands in its stream before the program
  // runs: VM stdout writes are raw ::write, and the compat-valve case (the
  // diagnostic stream retargeted to cout) would otherwise let program output
  // reorder the buffered warning.
  lang::frontend::DiagOutputStream()->flush();
}

static inline void ReportWarning(const std::string &filename, const int line, const int col, const std::string &msg) {
  ReportWarning(filename, line, col, 1, msg);
}

// Report a runtime exception at the VM top level. The headline is composed
// from the exception's own type and text ("<TypeName>: <message>", spec
// spec 8.2); the type prefix is omitted for the root Exception class and
// user-thrown plain values. Reuses the same source-span layout as
// ReportError. The lexer/parser compile path keeps using ReportError directly.
static inline void ReportException(const std::string &filename, const int line, const int col, const int colLen,
                                   const std::string &className, const std::string &message) {
  if (!className.empty() && className != "Exception") {
    ReportError(filename, line, col, colLen, className + ": " + message);
  } else {
    ReportError(filename, line, col, colLen, message);
  }
}

// (2-arg overload intentionally omitted -- use 4-arg or 5-arg form directly)

// Skip blank, return blank count.
static inline size_t SkipWhiteSpace(const char *str) {
  size_t pos = 0;
  while (str[pos] != '\0') {
    char c = str[pos];
    switch (c) {
      case ' ':
      case '\t':
        ++pos;
        break;
      default:
        return pos;
    }
  }
  return pos;
}

template <typename T>
int FindNameIndex(const char *str, T *table, size_t tableSize) {
  const auto strLen = strlen(str);
  for (size_t i = 0; i < tableSize; ++i) {
    T &element = table[i];
    const auto elementNameLen = strlen(element.name);
    if (elementNameLen <= strLen && strncmp(str, element.name, elementNameLen) == 0) {
      return i;
    }
  }
  return -1;
}

// Parse an integer literal that may span the full int64 range. The INT64_MIN
// magnitude (9223372036854775808) exceeds INT64_MAX, so std::stoll throws
// out_of_range for it; fall back to std::stoull and reinterpret the bits
// (two's complement). Also handles unsigned literals above INT64_MAX that
// wrap, matching how the VM's int arithmetic wraps.
//
// Note: with the default base 0 this accepts C-style octal ("017" -> 15) —
// required by the int() string-conversion contract (SPEC §18.6). Source-code
// LITERALS must not apply octal: the compiler's ParseIntLiteralOrDie wrapper
// rejects leading-zero decimals (spec §2.1 is decimal + 0x hex only) before
// the silent octal parse can happen.
inline int64_t ParseInt64Literal(const std::string &str, int base = 0, size_t *pos = nullptr) {
  try {
    return std::stoll(str, pos, base);
  } catch (const std::out_of_range &) {
    try {
      return static_cast<int64_t>(std::stoull(str, pos, base));
    } catch (const std::out_of_range &) {
      // Beyond uint64: neither stoll nor stoull can represent it. Rethrow
      // with a message instead of letting the bare out_of_range escape the
      // compiler (it used to abort without any diagnostic).
      throw std::out_of_range("integer literal out of range for int64: '" + str + "'");
    }
  }
}

inline std::string ConvertEscapeString(const std::string &str) {
  std::stringstream ss;
  std::string::const_iterator it = str.cbegin();
  while (it != str.cend()) {
    char c = *it++;
    // https://en.cppreference.com/w/cpp/language/escape
    switch (c) {
      case '\'':
        ss << "\'";
        break;
      case '\"':
        ss << "\\\"";
        break;
      case '\?':
        ss << "\\?";
        break;
      case '\\':
        ss << "\\\\";
        break;
      case '\a':
        ss << "\\a";
        break;
      case '\b':
        ss << "\\b";
        break;
      case '\f':
        ss << "\\f";
        break;
      case '\n':
        ss << "\\n";
        break;
      case '\r':
        ss << "\\r";
        break;
      case '\t':
        ss << "\\t";
        break;
      case '\v':
        ss << "\\v";
        break;
      default:
        ss << c;
        break;
    }
  }
  return ss.str();
}
#endif  // __COMMON_COMMON_H__
