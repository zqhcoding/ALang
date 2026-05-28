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

#include <codecvt>
#include <cstring>
#include <fstream>
#include <iostream>
#include <locale>
#include <sstream>
#include <string>

#include "common/logger.h"

#define ENDL '\n'

#define TO_STR(s) #s

#ifndef CHECK_IF_NULL
#define CHECK_IF_NULL(a)                                        \
  if (a == nullptr) {                                           \
    LOG_ERROR << '\'' << TO_STR(a) << "\' should not be null."; \
    exit(EXIT_FAILURE);                                         \
  }
#endif

#define CHECK_IF_FAIL(a)                                             \
  if (!(a)) {                                                        \
    LOG_ERROR << '\'' << TO_STR(a) << "\' is not true. check fail."; \
    exit(EXIT_FAILURE);                                              \
  }

#define EVER \
  ;          \
  ;

static inline std::string ReadSourceLine(const std::string &filename, int line) {
  std::ifstream file(filename);
  if (!file.is_open()) return "";
  std::string lineStr;
  for (int i = 1; i <= line; ++i) {
    if (!std::getline(file, lineStr)) return "";
  }
  if (!lineStr.empty() && lineStr.back() == '\r') lineStr.pop_back();
  return lineStr;
}

static inline void ReportError(const std::string &filename, const int line, const int col, const std::string &msg) {
  std::cout << filename << ':' << line << ':' << (col + 1) << ": " << msg << '\n';
  if (!filename.empty() && filename != "<cached>") {
    std::string src = ReadSourceLine(filename, line);
    if (!src.empty()) {
      std::cout << "    " << src << '\n';
      if (col > 0) {
        std::cout << "    ";
        for (int i = 0; i < col; ++i) std::cout << ' ';
        std::cout << "^\n";
      }
    }
  }
}

static inline void ReportError(const std::string &line_info, const std::string &msg) {
  auto last = line_info.rfind(':');
  if (last != std::string::npos && last + 1 < line_info.size()) {
    auto second = line_info.rfind(':', last - 1);
    if (second != std::string::npos && second > 0) {
      std::string between = line_info.substr(second + 1, last - second - 1);
      std::string afterLast = line_info.substr(last + 1);
      int lineNum = 0, colNum = 0;
      bool hasLine = false, hasCol = false;
      try { lineNum = std::stoi(between); hasLine = true; } catch (...) {}
      try { colNum = std::stoi(afterLast); hasCol = true; } catch (...) {}
      if (hasLine && hasCol) {
        ReportError(line_info.substr(0, second), lineNum, colNum - 1, msg);
        return;
      }
    }
    int lineNum = 0;
    try { lineNum = std::stoi(line_info.substr(last + 1)); } catch (...) {}
    if (lineNum > 0) {
      ReportError(line_info.substr(0, last), lineNum, 0, msg);
      return;
    }
  }
  std::cout << line_info << ": " << msg << '\n';
}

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

inline std::wstring StringToWString(const std::string &str) {
  std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
  return converter.from_bytes(str);
}

inline std::string WStringToString(const std::wstring &wstr) {
  std::wstring_convert<std::codecvt_utf8<wchar_t>> converter;
  return converter.to_bytes(wstr);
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
