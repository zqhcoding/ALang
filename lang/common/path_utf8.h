#ifndef __COMMON_PATH_UTF8_H__
#define __COMMON_PATH_UTF8_H__

#include <filesystem>
#include <string>

#ifdef _WIN32
#include <windows.h>

namespace lang {
namespace common {

// Convert a UTF-16 wide string to UTF-8. WideCharToMultiByte with CP_UTF8
// never fails on practical input (unpaired surrogates map to U+FFFD),
// unlike the ANSI route (path::string()), which throws std::system_error
// (Win32 1113) for names the system codepage cannot represent.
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

// Convert a UTF-8 string to a wide string (the input direction for Win32
// wide APIs and std::filesystem::path's wide constructor).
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
}  // namespace common
}  // namespace lang
#endif

// Convert a filesystem path to the ALang UTF-8 string form. On POSIX the
// native narrow form is the byte string the filesystem stores; on Windows
// the conversion must go through the wide representation - path::string()
// routes through the ANSI codepage and throws for unrepresentable names.
inline std::string PathToU8(const std::filesystem::path &p) {
#ifdef _WIN32
  return lang::common::WideToU8(p.wstring());
#else
  return p.string();
#endif
}

// Construct a filesystem path from an ALang UTF-8 string. On Windows the
// narrow constructor would interpret the bytes with the ANSI codepage.
inline std::filesystem::path Utf8ToPath(const std::string &u8) {
#ifdef _WIN32
  return std::filesystem::path(lang::common::U8ToWide(u8.c_str()));
#else
  return std::filesystem::path(u8);
#endif
}

#endif  // __COMMON_PATH_UTF8_H__
