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

#include "compiler/cache/module_path.h"

#include "common/logger.h"
#include "common/path_utf8.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <vector>

#ifdef _WIN32
#include <algorithm>
#endif

namespace lang {
namespace compiler {

namespace fs = std::filesystem;

static std::string gModuleCacheRoot;

void SetModuleCacheRoot(const std::string &root) { gModuleCacheRoot = root; }
std::string ModuleCacheRoot() { return gModuleCacheRoot; }

static std::string NormalizeSlashes(std::string s) {
#ifdef _WIN32
  std::replace(s.begin(), s.end(), '\\', '/');
#endif
  return s;
}

static std::vector<std::string> SplitSegments(const std::string &s) {
#ifdef _WIN32
  // Callers pass module ids from many sources; on Windows those can be
  // backslash paths (e.g. a still-unstripped canonical filename), so split on
  // both separators. POSIX leaves backslashes untouched (valid filename char).
  std::string norm = s;
  std::replace(norm.begin(), norm.end(), '\\', '/');
  const std::string &src = norm;
#else
  const std::string &src = s;
#endif
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= src.size()) {
    size_t slash = src.find('/', start);
    if (slash == std::string::npos) {
      out.push_back(src.substr(start));
      break;
    }
    out.push_back(src.substr(start, slash - start));
    start = slash + 1;
  }
  return out;
}

static uint64_t Fnv1a64(const std::string &s) {
  uint64_t h = 14695981039346656037ULL;
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return h;
}

bool IsEntryEscapedModule(const std::string &moduleId) { return moduleId.find(kAlcParentMarker) != std::string::npos; }

std::string DecodeModuleId(const std::string &moduleId) {
  std::string result;
  for (const auto &seg : SplitSegments(moduleId)) {
    std::string part = seg == kAlcParentMarker ? ".." : seg;
    if (part.empty() || part == ".") {
      continue;
    }
    if (!result.empty()) {
      result += '/';
    }
    result += part;
  }
  return result;
}

std::string CanonicalModuleId(const std::string &moduleFile, const std::string &entryDir) {
  std::string normFileStr;
  try {
    normFileStr = NormalizeSlashes(fs::weakly_canonical(moduleFile).string());
  } catch (...) {
    normFileStr = NormalizeSlashes(moduleFile);
  }
  std::string normEntryStr;
  if (!entryDir.empty()) {
    try {
      normEntryStr = NormalizeSlashes(fs::weakly_canonical(entryDir).string());
    } catch (...) {
      normEntryStr = NormalizeSlashes(entryDir);
    }
  }

  std::string normNoExt = normFileStr;
  if (normNoExt.size() >= 3 && normNoExt.substr(normNoExt.size() - 3) == ".al") {
    normNoExt = normNoExt.substr(0, normNoExt.size() - 3);
  }

  // Compute the entry-relative path (may contain ".." segments for modules
  // above the entry dir), then encode it with marker segments:
  //   below entry:  <entry>/agent/core.al     -> "agent/core"
  //   above entry:  <entry>/../../agent/core  -> "<marker>/<marker>/agent/core"
  // The encoded id stays a plain relative path, unique per physical file, and
  // maps to a self-contained .alc/ location under the entry dir.
  if (!normEntryStr.empty()) {
    std::string rel;
    try {
      rel = NormalizeSlashes(fs::relative(normFileStr, normEntryStr).string());
    } catch (...) {
      rel.clear();
    }
    if (!rel.empty()) {
      if (rel.size() >= 3 && rel.substr(rel.size() - 3) == ".al") {
        rel = rel.substr(0, rel.size() - 3);
      }
      std::string result;
      for (const auto &seg : SplitSegments(rel)) {
        if (seg.empty() || seg == ".") {
          continue;
        }
        std::string part = seg == ".." ? kAlcParentMarker : seg;
        if (!result.empty()) {
          result += '/';
        }
        result += part;
      }
      if (!result.empty()) {
        return result;
      }
    }
  }

  // Not resolvable relative to entryDir (empty entry, or a file on a different
  // volume): fall back to a stable per-file flat id so same-basename files
  // from different directories never collide.
  size_t lastSlash = normNoExt.find_last_of('/');
  std::string base = lastSlash == std::string::npos ? normNoExt : normNoExt.substr(lastSlash + 1);
  char buf[32];
  snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(Fnv1a64(normFileStr)));
  return base + "_" + buf;
}

std::string ResolveEntryModuleFile(const std::string &moduleId, const std::string &entryDir) {
  if (entryDir.empty()) {
    return "";
  }
  std::string rel = DecodeModuleId(moduleId);
  if (rel.empty() || rel == ".") {
    return "";
  }
  fs::path normEntry;
  try {
    normEntry = fs::weakly_canonical(entryDir);
  } catch (...) {
    normEntry = entryDir;
  }
  fs::path cand = normEntry / (rel + ".al");
  fs::path abs;
  try {
    abs = fs::weakly_canonical(cand);
  } catch (...) {
    return "";
  }
  if (fs::exists(abs)) {
    return NormalizeSlashes(abs.string());
  }
  return "";
}

std::string RecordedDepPath(const std::string &depFile, const std::string &entryDir) {
  std::error_code ec;
  fs::path file = fs::weakly_canonical(Utf8ToPath(depFile), ec);
  if (ec) {
    file = Utf8ToPath(depFile);
  }
  if (entryDir.empty()) {
    return PathToU8(file);
  }
  fs::path base = fs::weakly_canonical(Utf8ToPath(entryDir), ec);
  if (ec) {
    base = Utf8ToPath(entryDir);
  }
  fs::path rel = fs::relative(file, base, ec);
  if (ec || rel.empty()) {
    return PathToU8(file);
  }
  for (const auto &seg : rel) {
    if (seg == "..") {
      return PathToU8(file);
    }
  }
  return PathToU8(rel);
}

std::string ModuleCacheFilePath(const std::string &moduleId, const std::string &entryDir, bool createDirs) {
  std::string cacheBase;
  const bool redirected = !gModuleCacheRoot.empty();
  if (redirected) {
    try {
      cacheBase = NormalizeSlashes(fs::weakly_canonical(fs::path(gModuleCacheRoot)).string());
    } catch (...) {
      cacheBase = NormalizeSlashes(gModuleCacheRoot);
    }
  } else if (entryDir.empty()) {
    cacheBase = ".";
  } else {
    try {
      cacheBase = NormalizeSlashes(fs::weakly_canonical(entryDir).string());
    } catch (...) {
      cacheBase = NormalizeSlashes(entryDir);
    }
  }

  // Sanitize id segments so the cache path never escapes the entry's .alc/ dir.
  // Absolute / volume-root fragments (e.g. a stray "C:" or leading empty segment
  // from a full Windows path) are dropped -- a drive letter embedded mid-path is
  // illegal on Windows and made create_directories throw (uncaught -> crash).
  // The colon check is Windows-only: ':' is a legal filename char on POSIX.
  std::string rel;
  for (const auto &seg : SplitSegments(moduleId)) {
    bool isVolume = false;
#ifdef _WIN32
    isVolume = seg.find(':') != std::string::npos;
#endif
    if (seg.empty() || seg == "." || isVolume) {
      continue;
    }
    std::string part = seg == ".." ? kAlcParentMarker : seg;
    if (!rel.empty()) {
      rel += '/';
    }
    rel += part;
  }

  std::string cachePath = redirected ? (cacheBase + "/" + rel + ".alc") : (cacheBase + "/.alc/" + rel + ".alc");
  if (!createDirs) {
    return cachePath;
  }
  try {
    fs::create_directories(fs::path(cachePath).parent_path());
  } catch (const std::exception &ex) {
    // A malformed module id must never take down the process: log it and report
    // no cache path so callers fall back to a fresh compile without caching.
    LOG_W << "failed to create cache dir for module '" << moduleId << "' (cache path '" << cachePath
          << "'): " << ex.what();
    return "";
  } catch (...) {
    LOG_W << "failed to create cache dir for module '" << moduleId << "' (cache path " << cachePath << ")";
    return "";
  }
  return cachePath;
}

}  // namespace compiler
}  // namespace lang