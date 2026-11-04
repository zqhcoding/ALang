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
#ifndef __COMMON_UTF8_UTIL_H__

#define __COMMON_UTF8_UTIL_H__

#include <stddef.h>

#include <filesystem>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace lang {
namespace common {

#ifdef _WIN32
// Convert a UTF-8 string to a UTF-16 wide string. ALang's native encoding is
// UTF-8, but the Win32 wide API (CreateProcessW, FindFirstFileW, _wfopen, ...)
// requires UTF-16. The ANSI variants reinterpret bytes with the system
// codepage, garbling any non-ASCII path or argument on non-UTF-8 locales.
inline std::wstring U8ToWide(const char *u8str) {
  if (u8str == nullptr) {
    return L"";
  }
  int len = MultiByteToWideChar(CP_UTF8, 0, u8str, -1, nullptr, 0);
  if (len <= 0) {
    return L"";
  }
  std::wstring wstr(static_cast<size_t>(len) - 1, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, u8str, -1, &wstr[0], len);
  return wstr;
}

// Convert a UTF-16 wide string to UTF-8. The mirror of U8ToWide for the
// output direction: names read back from the filesystem arrive as UTF-16
// and must reach ALang as UTF-8. The ANSI-route alternatives
// (path::string() / WideCharToMultiByte with CP_ACP) throw
// std::system_error (Win32 1113, ERROR_NO_UNICODE_TRANSLATION) for names
// the system codepage cannot represent - e.g. emoji in downloaded file
// names - which crashes the process when no handler catches it.
inline std::string WideToU8(const std::wstring &wstr) {
  if (wstr.empty()) {
    return "";
  }
  int len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), static_cast<int>(wstr.size()), nullptr, 0, nullptr, nullptr);
  if (len <= 0) {
    return "";
  }
  std::string out(static_cast<size_t>(len), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), static_cast<int>(wstr.size()), &out[0], len, nullptr, nullptr);
  return out;
}
#endif

// Convert a filesystem path to the ALang UTF-8 string form. On Windows this
// goes through the native wide representation; on POSIX the native narrow
// form already is the byte string the filesystem stores.
inline std::string PathToU8(const std::filesystem::path &p) {
#ifdef _WIN32
  return WideToU8(p.wstring());
#else
  return p.string();
#endif
}

// Strict UTF-8 validation (rejects overlong/surrogate/>U+10FFFF encodings).
// Returns true if the buffer is valid UTF-8, false otherwise.
inline bool IsValidUtf8(const char *data, size_t len) {
  size_t i = 0;
  while (i < len) {
    unsigned char c = static_cast<unsigned char>(data[i]);
    if (c < 0x80) {
      ++i;
      continue;
    }
    size_t seqLen = 0;
    if (c >= 0xC2 && c <= 0xDF) {
      seqLen = 2;
    } else if (c >= 0xE0 && c <= 0xEF) {
      seqLen = 3;
    } else if (c >= 0xF0 && c <= 0xF4) {
      seqLen = 4;
    } else {
      return false;  // 0x80-0xC1 continuation/lone bytes, 0xF5-0xFF
    }
    if (i + seqLen > len) {
      return false;  // truncated sequence
    }
    for (size_t k = 1; k < seqLen; ++k) {
      unsigned char cc = static_cast<unsigned char>(data[i + k]);
      if (cc < 0x80 || cc > 0xBF) {
        return false;  // invalid continuation byte
      }
    }
    if (seqLen == 3) {
      unsigned char c1 = static_cast<unsigned char>(data[i + 1]);
      if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 > 0x9F)) {
        return false;  // overlong or surrogate
      }
    } else if (seqLen == 4) {
      unsigned char c1 = static_cast<unsigned char>(data[i + 1]);
      if ((c == 0xF0 && c1 < 0x90) || (c == 0xF4 && c1 > 0x8F)) {
        return false;  // overlong or > U+10FFFF
      }
    }
    i += seqLen;
  }
  return true;
}

// Like IsValidUtf8 but reports the byte offset of the first invalid byte.
// Returns true if valid; *outPosition receives the offset of the offending
// byte (unchanged when valid).
inline bool FindInvalidUtf8(const char *data, size_t len, size_t *outPosition) {
  size_t i = 0;
  while (i < len) {
    unsigned char c = static_cast<unsigned char>(data[i]);
    if (c < 0x80) {
      ++i;
      continue;
    }
    size_t seqLen = 0;
    if (c >= 0xC2 && c <= 0xDF) {
      seqLen = 2;
    } else if (c >= 0xE0 && c <= 0xEF) {
      seqLen = 3;
    } else if (c >= 0xF0 && c <= 0xF4) {
      seqLen = 4;
    } else {
      *outPosition = i;
      return false;
    }
    if (i + seqLen > len) {
      *outPosition = i;
      return false;
    }
    for (size_t k = 1; k < seqLen; ++k) {
      unsigned char cc = static_cast<unsigned char>(data[i + k]);
      if (cc < 0x80 || cc > 0xBF) {
        *outPosition = i + k;
        return false;
      }
    }
    if (seqLen == 3) {
      unsigned char c1 = static_cast<unsigned char>(data[i + 1]);
      if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 > 0x9F)) {
        *outPosition = i;
        return false;
      }
    } else if (seqLen == 4) {
      unsigned char c1 = static_cast<unsigned char>(data[i + 1]);
      if ((c == 0xF0 && c1 < 0x90) || (c == 0xF4 && c1 > 0x8F)) {
        *outPosition = i;
        return false;
      }
    }
    i += seqLen;
  }
  return true;
}

}  // namespace common
}  // namespace lang

#endif  // __COMMON_UTF8_UTIL_H__