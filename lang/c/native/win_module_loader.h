#pragma once
#ifdef _WIN32
#include <windows.h>
#include "common/path_utf8.h"
#include <string>
#include <vector>
#include <filesystem>

struct ModuleLoadResult {
  void *handle = nullptr;
  DWORD errorCode = 0;
  std::string errorMsg;
  std::string missingDep;
};

inline DWORD RvaToFileOffset(void *base, DWORD rva) {
  auto *dos = reinterpret_cast<IMAGE_DOS_HEADER *>(base);
  auto *nt = reinterpret_cast<IMAGE_NT_HEADERS *>(reinterpret_cast<char *>(base) + dos->e_lfanew);
  auto *sections = IMAGE_FIRST_SECTION(nt);
  for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
    if (rva >= sections[i].VirtualAddress && rva < sections[i].VirtualAddress + sections[i].SizeOfRawData) {
      return rva - sections[i].VirtualAddress + sections[i].PointerToRawData;
    }
  }
  return 0;
}

inline std::vector<std::string> GetDllImports(const std::string &dllPath) {
  std::vector<std::string> imports;
  HANDLE hFile = CreateFileW(lang::common::U8ToWide(dllPath.c_str()).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                             OPEN_EXISTING, 0, nullptr);
  if (hFile == INVALID_HANDLE_VALUE) return imports;

  DWORD fileSize = GetFileSize(hFile, nullptr);
  if (fileSize == INVALID_FILE_SIZE || fileSize < sizeof(IMAGE_DOS_HEADER)) {
    CloseHandle(hFile);
    return imports;
  }

  HANDLE hMap = CreateFileMappingA(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
  if (!hMap) {
    CloseHandle(hFile);
    return imports;
  }

  void *base = MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
  if (!base) {
    CloseHandle(hMap);
    CloseHandle(hFile);
    return imports;
  }

  auto *dos = reinterpret_cast<IMAGE_DOS_HEADER *>(base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) goto done;

  {
    auto *nt = reinterpret_cast<IMAGE_NT_HEADERS *>(reinterpret_cast<char *>(base) + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) goto done;

    auto importRva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (importRva == 0) goto done;

    DWORD importOffset = RvaToFileOffset(base, importRva);
    if (importOffset == 0) goto done;

    auto *desc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(reinterpret_cast<char *>(base) + importOffset);

    for (; desc->Name; ++desc) {
      DWORD nameOffset = RvaToFileOffset(base, desc->Name);
      if (nameOffset == 0) continue;
      const char *name = reinterpret_cast<const char *>(base) + nameOffset;
      imports.push_back(name);
    }
  }

done:
  UnmapViewOfFile(base);
  CloseHandle(hMap);
  CloseHandle(hFile);
  return imports;
}

inline std::string CheckMissingDependency(const std::string &dllPath, const std::wstring &fullPath) {
  // The module directory by string truncation of the absolute wide path:
  // routing the UTF-8 path through std::filesystem's narrow forms would
  // reinterpret it with the ANSI codepage.
  std::wstring libDir = fullPath;
  const size_t lastSlash = libDir.find_last_of(L"/\\");
  if (lastSlash != std::wstring::npos) {
    libDir.resize(lastSlash);
  } else {
    libDir.clear();
  }
  auto imports = GetDllImports(dllPath);
  for (const auto &dll : imports) {
    // Probe under the same restricted policy as LoadModuleWithDeps (module
    // directory + system directory), so the report reflects what the isolated
    // load can actually resolve instead of whatever an unchecked bare name
    // would pick up from the executable directory, the cwd or PATH.
    std::wstring candidate =
      libDir.empty() ? std::wstring(dll.begin(), dll.end()) : libDir + L"\\" + std::wstring(dll.begin(), dll.end());
    HMODULE h =
      LoadLibraryExW(candidate.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!h) {
      return dll;
    }
    FreeLibrary(h);
  }
  return "";
}

inline ModuleLoadResult LoadModuleWithDeps(const std::string &dllPath) {
  ModuleLoadResult result;

  // Convert the UTF-8 module path to wide and load through the W API: the
  // ANSI variants reinterpret the bytes with the system codepage and garble
  // non-ASCII install paths before any loader search even starts.
  std::wstring widePath = lang::common::U8ToWide(dllPath.c_str());
  // LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR derives the dependency search root from
  // the path passed here, so the path must be absolute - a relative one would
  // anchor the search at the process cwd.
  wchar_t absBuf[MAX_PATH];
  DWORD absLen = GetFullPathNameW(widePath.c_str(), MAX_PATH, absBuf, nullptr);
  std::wstring fullPath = (absLen > 0 && absLen < MAX_PATH) ? std::wstring(absBuf, absLen) : widePath;

  // Search ONLY the module's own directory (a packed app extracts its whole
  // dependency closure flat into one root) plus the system directory. The
  // default search order puts the executable's directory first and keeps the
  // cwd on the list, so a same-name DLL sitting next to a downloaded
  // single-file app (stale VC runtime or OpenSSL copies shipped by other
  // portable software) silently shadows the packed ones and crashes the
  // process later deep inside unrelated code.
  result.handle = static_cast<void *>(
    LoadLibraryExW(fullPath.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));

  if (result.handle) return result;

  result.errorCode = GetLastError();

  LPSTR msgBuf = nullptr;
  FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM, nullptr, result.errorCode,
                 MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), reinterpret_cast<LPSTR>(&msgBuf), 0, nullptr);
  result.errorMsg = msgBuf ? msgBuf : "unknown error";
  LocalFree(msgBuf);

  if (result.errorCode == ERROR_MOD_NOT_FOUND) {
    result.missingDep = CheckMissingDependency(dllPath, fullPath);
  }

  return result;
}

inline std::string FormatModuleLoadError(const std::string &moduleName, const std::string &dllPath,
                                         const ModuleLoadResult &result) {
  char hexBuf[16];
  snprintf(hexBuf, sizeof(hexBuf), "%X", static_cast<unsigned long>(result.errorCode));
  std::string msg = "failed to load native module '" + moduleName + "' <" + dllPath + ">: " + result.errorMsg +
                    " (Windows error " + std::to_string(result.errorCode) + " (0x" + hexBuf + "))";

  if (!result.missingDep.empty()) {
    msg += "\n  Missing dependency: " + result.missingDep;
  }

  msg += "\n  Hint: Ensure all DLLs in the module's directory are accessible, or set AL_MODULE_PATH.";
  return msg;
}

#endif  // _WIN32
