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

// Stub-level distribution lifecycle for packed apps (--install/--uninstall).
//
// --install copies the running executable into the user-local bin dir
// (~/.local/bin on POSIX, %LOCALAPPDATA%\Programs on Windows), overwriting an
// existing copy (idempotent). A packed app installs under its app tag -- the
// stable, version-free identity -- so the command name does not change across
// upgrades; unpacked binaries fall back to their own file name. PATH is never
// rewritten: when the dir is absent from PATH the user is told the exact
// location, not silently "fixed".
//
// --uninstall removes that installed copy (on Windows a copy the process is
// running from cannot be deleted, so the exact manual command is printed
// instead) and every extraction-cache entry carrying this app's tag. User
// configuration under ~/.config/<app tag> is never touched; its path is
// printed so the user can clean it themselves.
//
// Header-only like self_extract.h so unit tests can include it directly.

#ifndef __CLI_APP_INSTALL_H__
#define __CLI_APP_INSTALL_H__

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

#include "self_extract.h"

namespace lang {
namespace appinstall {

namespace fs = std::filesystem;

// The user home (POSIX uses HOME, Windows falls back to USERPROFILE).
inline std::string UserHome() {
  const char *h = getenv("HOME");
  if (h == nullptr || h[0] == '\0') {
    h = getenv("USERPROFILE");
  }
  return (h != nullptr) ? std::string(h) : std::string();
}

// User-local install dir for executables: ~/.local/bin on POSIX,
// %LOCALAPPDATA%\Programs on Windows (fallback %USERPROFILE%\AppData\Local).
inline std::string ResolveUserBinDir() {
#ifdef _WIN32
  const char *lad = getenv("LOCALAPPDATA");
  if (lad != nullptr && lad[0] != '\0') {
    return (fs::path(lad) / "Programs").string();
  }
  std::string home = UserHome();
  if (!home.empty()) {
    return (fs::path(home) / "AppData" / "Local" / "Programs").string();
  }
  return std::string();
#else
  std::string home = UserHome();
  if (home.empty()) {
    return std::string();
  }
  return (fs::path(home) / ".local" / "bin").string();
#endif
}

inline bool IsPathSep(char ch, char sep) { return ch == sep || ch == '\\' || ch == '/'; }

// True when `dir` already appears in PATH (case-insensitive on Windows,
// trailing separators normalized on both sides).
inline bool DirOnPath(const std::string &dir) {
  const char *p = getenv("PATH");
  if (p == nullptr) {
    return false;
  }
  std::string path = p;
  char sep = ';';
#ifndef _WIN32
  sep = ':';
#endif
  size_t start = 0;
  while (start <= path.size()) {
    size_t end = path.find(sep, start);
    std::string tok = (end == std::string::npos) ? path.substr(start) : path.substr(start, end - start);
    while (!tok.empty() && IsPathSep(tok.back(), sep)) {
      tok.pop_back();
    }
    std::string a;
    std::string b;
    a.resize(tok.size());
    b.resize(dir.size());
    for (size_t i = 0; i < tok.size(); ++i) {
      a[i] = static_cast<char>(toupper(static_cast<unsigned char>(tok[i])));
    }
    for (size_t i = 0; i < dir.size(); ++i) {
      b[i] = static_cast<char>(toupper(static_cast<unsigned char>(dir[i])));
    }
    if (!a.empty() && a == b) {
      return true;
    }
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  return false;
}

// Copy src over dst; adds the executable bit on POSIX.
inline bool CopyOverwrite(const std::string &src, const std::string &dst, std::string &errOut) {
  std::error_code ec;
  fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
  if (ec) {
    errOut = "cannot copy " + src + " -> " + dst + ": " + ec.message();
    return false;
  }
#ifndef _WIN32
  fs::permissions(dst, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add,
                  ec);
  ec.clear();
#endif
  return true;
}

// The name the installed copy carries in the user bin dir: a packed app
// installs under its app tag -- the stable, version-free identity -- so
// versioned artifacts keep the same command name across upgrades and
// uninstall can locate the copy from any artifact carrying the same tag.
// Unpacked binaries and legacy trailers without a tag fall back to the
// executable's own file name. Windows appends the platform executable
// extension when the resolved name lacks it.
inline std::string ResolveInstallName(const std::string &selfExe) {
  std::string name;
  if (sfx::DetectSfxTrailer(selfExe)) {
    sfx::SfxTrailer t;
    std::string sfxErr;
    if (sfx::ValidateSfxFile(selfExe, t, sfxErr) && !t.appTag.empty()) {
      name = sfx::SanitizeAppTag(t.appTag);
    }
  }
  if (name.empty()) {
    // Pure string extraction: no std::filesystem round-trip (the ANSI
    // codepage conversion can fail on unrepresentable names).
    std::string exeName = selfExe;
    const size_t lastSlash = exeName.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
      exeName = exeName.substr(lastSlash + 1);
    }
    name = exeName;
  }
#ifdef _WIN32
  const std::string kExeSuffix = ".exe";
  if (name.size() < kExeSuffix.size()) {
    name += kExeSuffix;
  } else {
    std::string tail = name.substr(name.size() - kExeSuffix.size());
    for (char &ch : tail) {
      ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (tail != kExeSuffix) {
      name += kExeSuffix;
    }
  }
#endif
  return name;
}

// --install promotes the installing payload to the app's current version:
// extraction cache entries for the same tag left by older payloads are
// retired, so the cache root holds exactly one entry per app after an
// upgrade. Direct runs never retire anything -- a stale entry is only dead
// weight, and a kept artifact re-extracts on demand. Only packed binaries
// with a non-empty tag promote; --uninstall still sweeps every same-tag
// entry including the current one.
inline void RetireStaleCacheEntries(const std::string &selfExe) {
  if (!sfx::DetectSfxTrailer(selfExe)) {
    return;
  }
  sfx::SfxTrailer t;
  std::string sfxErr;
  if (!sfx::ValidateSfxFile(selfExe, t, sfxErr) || t.appTag.empty()) {
    return;
  }
  std::string tag = sfx::SanitizeAppTag(t.appTag);
  std::string keep = tag + "-" + sfx::ToHex(t.payloadSha256, 32).substr(0, 16);
  std::string prefix = tag + "-";
  std::string root = sfx::ResolveSfxCacheRoot();
  int retired = 0;
  std::error_code dEc;
  fs::directory_iterator it(root, dEc);
  fs::directory_iterator end;
  while (it != end) {
    std::string nm = it->path().filename().string();
    std::error_code isDir;
    bool isDirOk = it->is_directory(isDir);
    bool match = !dEc && isDirOk && nm.compare(0, prefix.size(), prefix) == 0 && nm != keep;
    fs::path entry = it->path();
    it.increment(dEc);
    if (dEc) {
      break;
    }
    if (match) {
      std::error_code rc;
      fs::remove_all(entry, rc);
      if (!rc) {
        retired++;
      } else {
        std::cerr << "cannot remove cache entry " << entry.string() << ": " << rc.message() << std::endl;
      }
    }
  }
  if (retired > 0) {
    std::cout << "retired " << retired << " older extraction cache entries for app '" << tag << "'" << std::endl;
  }
}

inline int DoInstall(const std::string &selfExe) {
  if (selfExe.empty()) {
    std::cerr << "cannot resolve the running executable path" << std::endl;
    return 1;
  }
  std::string binDir = ResolveUserBinDir();
  if (binDir.empty()) {
    std::cerr << "cannot resolve the user-local install dir (no HOME?)" << std::endl;
    return 1;
  }
  std::string dst = (fs::path(binDir) / ResolveInstallName(selfExe)).string();
  std::error_code ec;
  fs::create_directories(binDir, ec);
  if (ec) {
    std::cerr << "cannot create install dir " << binDir << ": " << ec.message() << std::endl;
    return 1;
  }
  bool same = false;
  if (fs::exists(dst, ec)) {
    std::error_code eq;
    same = fs::equivalent(selfExe, dst, eq);
  }
  if (same) {
    std::cout << "already installed: " << dst << std::endl;
  } else {
    std::string err;
    if (!CopyOverwrite(selfExe, dst, err)) {
      std::cerr << err << std::endl;
      return 1;
    }
    std::cout << "installed: " << dst << std::endl;
  }
  if (!DirOnPath(binDir)) {
    std::cout << "note: install dir is not on PATH; add it to run the app by name:\n  " << binDir << std::endl;
  }
  // The install succeeded: promote this payload and retire same-tag cache
  // entries left behind by older ones.
  RetireStaleCacheEntries(selfExe);
  return 0;
}

inline int DoUninstall(const std::string &selfExe) {
  if (selfExe.empty()) {
    std::cerr << "cannot resolve the running executable path" << std::endl;
    return 1;
  }
  std::string binDir = ResolveUserBinDir();
  std::string dst;
  if (!binDir.empty()) {
    dst = (fs::path(binDir) / ResolveInstallName(selfExe)).string();
    std::error_code ec;
    if (fs::exists(dst, ec)) {
      std::error_code eq;
      bool runningFromIt = fs::equivalent(selfExe, dst, eq);
#ifdef _WIN32
      if (runningFromIt) {
        std::cout << "cannot delete the running copy; delete it manually after this process ends:\n  del \"" << dst
                  << "\"" << std::endl;
      } else {
        std::error_code rc;
        fs::remove(dst, rc);
        if (rc) {
          std::cerr << "cannot remove " << dst << ": " << rc.message() << std::endl;
        } else {
          std::cout << "removed: " << dst << std::endl;
        }
      }
#else
      // POSIX allows unlinking a running image: the disk entry disappears,
      // the active process keeps its mapped binary until exit.
      std::error_code rc;
      fs::remove(dst, rc);
      if (rc) {
        std::cerr << "cannot remove " << dst << ": " << rc.message() << std::endl;
      } else if (runningFromIt) {
        std::cout << "removed: " << dst << " (this running process keeps its own image until it exits)" << std::endl;
      } else {
        std::cout << "removed: " << dst << std::endl;
      }
#endif
    } else {
      std::cout << "not installed (no copy at " << dst << ")" << std::endl;
    }
  }
  // Extraction cache entries carrying this app's tag (packed binaries only).
  if (sfx::DetectSfxTrailer(selfExe)) {
    sfx::SfxTrailer t;
    std::string sfxErr;
    if (sfx::ValidateSfxFile(selfExe, t, sfxErr)) {
      std::string tag = sfx::SanitizeAppTag(t.appTag);
      std::string root = sfx::ResolveSfxCacheRoot();
      std::string prefix = tag + "-";
      int removed = 0;
      std::error_code dEc;
      fs::directory_iterator it(root, dEc);
      fs::directory_iterator end;
      while (it != end) {
        std::string nm = it->path().filename().string();
        std::error_code isDir;
        bool isDirOk = it->is_directory(isDir);
        bool match = !dEc && isDirOk && nm.compare(0, prefix.size(), prefix) == 0;
        fs::path entry = it->path();
        it.increment(dEc);
        if (dEc) {
          break;
        }
        if (match) {
          std::error_code rc;
          fs::remove_all(entry, rc);
          if (!rc) {
            removed++;
          } else {
            std::cerr << "cannot remove cache entry " << entry.string() << ": " << rc.message() << std::endl;
          }
        }
      }
      if (removed > 0) {
        std::cout << "extraction cache entries removed: " << removed << std::endl;
      } else {
        std::cout << "extraction cache: no entries for app '" << tag << "'" << std::endl;
      }
      std::string home = UserHome();
      if (!home.empty()) {
        std::cout << "config kept: " << (fs::path(home) / ".config" / tag).string() << std::endl;
      }
    } else {
      std::cout << "note: invalid self-extract payload (" << sfxErr << "); cache left untouched" << std::endl;
    }
  } else {
    std::cout << "note: not a packed application; nothing else to clean" << std::endl;
  }
  return 0;
}

}  // namespace appinstall
}  // namespace lang

#endif  // __CLI_APP_INSTALL_H__
