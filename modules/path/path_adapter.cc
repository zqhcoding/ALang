#include "path_adapter.h"
#include "lang_module.h"
#include <filesystem>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdlib>

namespace fs = std::filesystem;

// Helper: convert OS-native separators to forward slash. All path module
// functions return forward-slash-normalized paths for cross-platform
// consistency. Windows filesystem APIs accept both / and \, so / is safe.
static std::string ToSlash(const std::string &p) {
  std::string result = p;
#ifdef _WIN32
  std::replace(result.begin(), result.end(), '\\', '/');
#endif
  return result;
}

// Helper: convert forward slash to OS-native separator. Only used by
// path.fromSlash() — the explicit "give me native separators" function.
static std::string ToNative(const std::string &p) {
  std::string result = p;
#ifdef _WIN32
  std::replace(result.begin(), result.end(), '/', '\\');
#else
  // On POSIX, backslashes in paths are literal characters, not separators.
  // We leave them as-is to match Go's behavior.
#endif
  return result;
}

// path.join(a, b, ...) — join path components
LangSlot PathJoin(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1) {
    api->ThrowError(api, "join requires at least one argument");
    return api->MakeVoid();
  }
  fs::path result;
  for (int i = 0; i < argc; ++i) {
    if (args[i].type != LANG_SLOT_STRING) {
      api->ThrowError(api, "join arguments must be strings");
      return api->MakeVoid();
    }
    result /= fs::path(args[i].value.strVal);
  }
  return api->MakeString(ToSlash(result.string()).c_str());
}

// path.normalize(p) — collapse . and .., normalize separators
LangSlot PathNormalize(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "normalize requires a string argument");
    return api->MakeVoid();
  }
  std::string result = fs::path(args[0].value.strVal).lexically_normal().string();
  return api->MakeString(ToSlash(result).c_str());
}

// path.resolve(...) — resolve to absolute path (lexical, prepends cwd if relative)
LangSlot PathResolve(LangModuleApi *api, LangSlot *args, int argc) {
  fs::path result;
  bool foundAbsolute = false;
  for (int i = argc - 1; i >= 0; --i) {
    if (args[i].type != LANG_SLOT_STRING) {
      api->ThrowError(api, "resolve arguments must be strings");
      return api->MakeVoid();
    }
    fs::path p(args[i].value.strVal);
    if (!foundAbsolute && p.is_relative()) {
      result = p / result;
    } else {
      result = p / result;
      if (p.is_absolute()) {
        foundAbsolute = true;
      }
    }
  }
  if (!foundAbsolute) {
    std::error_code ec;
    fs::path cwd = fs::current_path(ec);
    if (!ec) {
      result = cwd / result;
    }
  }
  std::string resultStr = ToSlash(result.lexically_normal().string());
  // Strip trailing separator (lexically_normal adds one on some paths)
  if (resultStr.size() > 1 && (resultStr.back() == '/' || resultStr.back() == '\\')) {
    resultStr.pop_back();
  }
  return api->MakeString(resultStr.c_str());
}

// path.relative(from, to) — compute relative path
LangSlot PathRelative(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "relative requires two string arguments");
    return api->MakeVoid();
  }
  fs::path from(args[0].value.strVal);
  fs::path to(args[1].value.strVal);
  fs::path result = to.lexically_relative(from);
  return api->MakeString(ToSlash(result.string()).c_str());
}

// path.dirname(p) — parent directory
LangSlot PathDirName(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "dirname requires a string argument");
    return api->MakeVoid();
  }
  fs::path p(args[0].value.strVal);
  std::string result = ToSlash(p.parent_path().string());
  // Strip trailing slashes (except for root "/") to match POSIX dirname semantics
  // (Windows std::filesystem::path keeps trailing slashes in parent_path)
  while (result.size() > 1 && result.back() == '/') {
    result.pop_back();
  }
  return api->MakeString(result.c_str());
}

// path.basename(p[, ext]) — filename, optionally strip ext
LangSlot PathBaseName(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "basename requires a string argument");
    return api->MakeVoid();
  }
  fs::path p(args[0].value.strVal);
  std::string name = p.filename().string();
  if (argc >= 2 && args[1].type == LANG_SLOT_STRING) {
    std::string ext(args[1].value.strVal);
    if (!ext.empty() && name.size() >= ext.size() &&
        name.compare(name.size() - ext.size(), ext.size(), ext) == 0) {
      name = name.substr(0, name.size() - ext.size());
    }
  }
  return api->MakeString(name.c_str());
}

// path.extname(p) — extension (with leading dot)
LangSlot PathExtName(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "extname requires a string argument");
    return api->MakeVoid();
  }
  fs::path p(args[0].value.strVal);
  return api->MakeString(p.extension().string().c_str());
}

// path.parse(p) — return dict with {root, dir, base, name, ext}
LangSlot PathParse(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "parse requires a string argument");
    return api->MakeVoid();
  }
  fs::path p(args[0].value.strVal);

  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("root"),
               api->MakeString(ToSlash(p.root_path().string()).c_str()));
  api->DictPut(api, &dict, api->MakeString("dir"),
               api->MakeString(ToSlash(p.parent_path().string()).c_str()));
  api->DictPut(api, &dict, api->MakeString("base"),
               api->MakeString(p.filename().string().c_str()));
  api->DictPut(api, &dict, api->MakeString("name"),
               api->MakeString(p.stem().string().c_str()));
  api->DictPut(api, &dict, api->MakeString("ext"),
               api->MakeString(p.extension().string().c_str()));
  return dict;
}

// path.format(parts) — inverse of parse, reconstruct path from dict
// Note: A-Lang dict literals arrive as LANG_SLOT_OBJECT; GetAttr reads keys.
LangSlot PathFormat(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_OBJECT) {
    api->ThrowError(api, "format requires a dict argument");
    return api->MakeVoid();
  }

  void *parts = args[0].value.objVal;

  // If 'base' is present, use it directly
  LangSlot baseSlot = api->GetAttr(api, parts, "base");
  if (baseSlot.type == LANG_SLOT_STRING && baseSlot.value.strVal[0] != '\0') {
    LangSlot dirSlot = api->GetAttr(api, parts, "dir");
    if (dirSlot.type == LANG_SLOT_STRING && dirSlot.value.strVal[0] != '\0') {
      fs::path result = fs::path(dirSlot.value.strVal) / baseSlot.value.strVal;
      return api->MakeString(ToSlash(result.string()).c_str());
    }
    return api->MakeString(baseSlot.value.strVal);
  }

  // Otherwise, reconstruct from name + ext
  LangSlot nameSlot = api->GetAttr(api, parts, "name");
  LangSlot extSlot = api->GetAttr(api, parts, "ext");
  std::string filename;
  if (nameSlot.type == LANG_SLOT_STRING) {
    filename = nameSlot.value.strVal;
  }
  if (extSlot.type == LANG_SLOT_STRING) {
    filename += extSlot.value.strVal;
  }

  LangSlot dirSlot = api->GetAttr(api, parts, "dir");
  if (dirSlot.type == LANG_SLOT_STRING && dirSlot.value.strVal[0] != '\0') {
    fs::path result = fs::path(dirSlot.value.strVal) / filename;
    return api->MakeString(ToSlash(result.string()).c_str());
  }
  return api->MakeString(filename.c_str());
}

// path.isAbsolute(p) — check if path is absolute
LangSlot PathIsAbsolute(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "isAbsolute requires a string argument");
    return api->MakeVoid();
  }
  fs::path p(args[0].value.strVal);
  return api->MakeBool(p.is_absolute());
}

// path.toSlash(p) — convert OS-native to forward slash
LangSlot PathToSlash(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "toSlash requires a string argument");
    return api->MakeVoid();
  }
  return api->MakeString(ToSlash(args[0].value.strVal).c_str());
}

// path.fromSlash(p) — convert forward slash to OS-native
LangSlot PathFromSlash(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "fromSlash requires a string argument");
    return api->MakeVoid();
  }
  return api->MakeString(ToNative(args[0].value.strVal).c_str());
}

// path.expanduser(p) — expand ~ to home directory (pure getenv, no fs access)
LangSlot PathExpandUser(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowError(api, "expanduser requires a string argument");
    return api->MakeVoid();
  }
  const char *path = args[0].value.strVal;
  if (path == nullptr || path[0] != '~') {
    return api->MakeString(path ? path : "");
  }

  std::string result(path);
  // Find the separator after ~
  size_t slashPos = result.find('/');
#ifdef _WIN32
  size_t altSlash = result.find('\\');
  if (slashPos == std::string::npos || (altSlash != std::string::npos && altSlash < slashPos)) {
    slashPos = altSlash;
  }
#endif

  std::string userPart = (slashPos == std::string::npos) ? result.substr(1) : result.substr(1, slashPos - 1);

  std::string homeDir;
  if (userPart.empty()) {
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (home == nullptr) {
      home = getenv("USERPROFILE");
    }
#endif
    if (home != nullptr) {
      homeDir = home;
    }
  }
  // Note: ~user lookup requires passwd (POSIX only) — not implemented for purity.
  // Users should use os.getCwd() + path.join() for ~user expansion.

  if (!homeDir.empty()) {
    result = homeDir + (slashPos == std::string::npos ? "" : result.substr(slashPos));
  }
  return api->MakeString(ToSlash(result).c_str());
}

// ============================================================
// New SPEC 12.3.7 functions
// ============================================================

// Split a path into segments (split on / and \), dropping empties.
static std::vector<std::string> SplitSegments(const std::string &p) {
  std::vector<std::string> segs;
  std::string cur;
  for (char c : p) {
    if (c == '/' || c == '\\') {
      if (!cur.empty()) {
        segs.push_back(cur);
        cur.clear();
      }
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) {
    segs.push_back(cur);
  }
  return segs;
}

// commonPath(...paths) — longest common directory prefix of all arguments.
// Empty result when no segment sequence is shared. Trailing separator is
// omitted so the value composes with path.join.
LangSlot PathCommonPath(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1) {
    api->ThrowTypedError(api, "TypeError", "commonPath requires at least one path");
    return api->MakeVoid();
  }
  std::vector<std::vector<std::string>> all;
  for (int i = 0; i < argc; ++i) {
    if (args[i].type != LANG_SLOT_STRING) {
      api->ThrowTypedError(api, "TypeError", "commonPath requires string paths");
      return api->MakeVoid();
    }
    all.push_back(SplitSegments(args[i].value.strVal));
  }
  std::vector<std::string> common = all[0];
  for (size_t k = 1; k < all.size() && !common.empty(); ++k) {
    size_t j = 0;
    while (j < common.size() && j < all[k].size() && common[j] == all[k][j]) {
      ++j;
    }
    common.resize(j);
  }
  if (common.empty()) {
    // No shared segments -> empty string (even for absolute inputs)
    return api->MakeString("");
  }
  std::string out;
  // Preserve a leading separator when every input is an absolute path
  bool allAbsolute = true;
  for (int i = 0; i < argc; ++i) {
    char c0 = args[i].value.strVal[0];
    if (!(c0 == '/' || c0 == '\\')) {
      allAbsolute = false;
      break;
    }
  }
  if (allAbsolute) {
    out += '/';
  }
  for (const auto &seg : common) {
    out += seg;
    out += '/';
  }
  if (out.size() > 1 && out.back() == '/') {
    out.pop_back();
  } else if (!allAbsolute && !out.empty() && out.back() == '/') {
    out.pop_back();
  }
  // Keep drive-root form like "C:/" intact (out ends with ':')
  if (out.size() == 2 && out[1] == ':') {
    out += '/';
  }
  return api->MakeString(out.c_str());
}

// sameFile(a, b) — canonical comparison (resolves symlinks/relative paths)
LangSlot PathSameFile(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "sameFile requires two string paths");
    return api->MakeBool(0);
  }
  // Use separate error_code variables: a shared one would let cb's success
  // clear ca's failure, then ca (in an unspecified state) would be compared.
  std::error_code ecA, ecB;
  auto ca = fs::weakly_canonical(fs::path(args[0].value.strVal), ecA);
  auto cb = fs::weakly_canonical(fs::path(args[1].value.strVal), ecB);
  if (ecA || ecB) {
    return api->MakeBool(0);
  }
  return api->MakeBool(ca == cb ? 1 : 0);
}

// isLink(p) — checks whether the path is a symbolic link (lstat-based).
LangSlot PathIsLink(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1 || args[0].type != LANG_SLOT_STRING) {
    api->ThrowTypedError(api, "TypeError", "isLink requires a string path");
    return api->MakeBool(0);
  }
  std::error_code ec;
  return api->MakeBool(std::filesystem::is_symlink(args[0].value.strVal, ec) ? 1 : 0);
}
