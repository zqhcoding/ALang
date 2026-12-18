#include "path_adapter.h"
#include "lang_module.h"
#include <filesystem>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifndef _WIN32
#include <pwd.h>
#include <sys/types.h>

// RaiseError wrappers: assemble the length-prefixed report on the stack and
// hand it to the VM's error channel (the report fires as a typed exception
// at the call boundary; the caller returns right after).
static void RaiseErr(LangModuleApi *api, const char *typeName, const char *msg) {
  LangErrorInfo info{};
  info.structSize = sizeof(LangErrorInfo);
  info.typeName = typeName;
  info.msg = msg;
  api->RaiseError(api, &info);
}

// Borrows a raw Object pointer as a container slot for the Get/Set protocol
// entries. The container argument is never consumed, so no pin is taken.
static LangSlot ObjSlot(void *obj) {
  LangSlot s{};
  s.type = LANG_SLOT_OBJECT;
  s.value.objVal = obj;
  return s;
}
#endif

// NUL-terminated literal or buffer to a length-carried string slot. Lives
// outside the platform branch so the Windows branch sees it too.
static LangSlot MkStr(LangModuleApi *api, const char *s) { return api->MakeString(api, s, std::strlen(s)); }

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
// Reject path arguments carrying an embedded NUL byte. The path module hands
// every input to std::filesystem as a C string, so such an argument would
// silently truncate onto the prefix and land the operation on a target the
// caller never named (the fs and os modules reject the same shape). Every
// string argument of the entry is judged; non-string slots stay untouched so
// the regular type validation still reports them. Throws ValueError and
// returns true when a NUL is found.
static bool PathArgsHaveNul(LangModuleApi *api, const char *fn, const LangSlot *args, int argc) {
  for (int i = 0; i < argc; ++i) {
    const LangSlot &arg = args[i];
    if (arg.type != LANG_SLOT_STRING || arg.value.strVal == nullptr) {
      continue;
    }
    size_t len = arg.strLen != 0 ? arg.strLen : strlen(arg.value.strVal);
    if (memchr(arg.value.strVal, '\0', len) != nullptr) {
      std::string msg = std::string(fn) + ": path must not contain NUL bytes";
      RaiseErr(api, "ValueError", msg.c_str());
      return true;
    }
  }
  return false;
}

LangSlot PathJoin(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "join", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc < 1) {
    RaiseErr(api, "TypeError", "join requires at least one argument");
    return api->MakeVoid(api);
  }
  fs::path result;
  for (int i = 0; i < argc; ++i) {
    if (args[i].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "join arguments must be strings");
      return api->MakeVoid(api);
    }
    if (args[i].value.strVal[0] == '\0') {
      RaiseErr(api, "ValueError", "join: path components must not be empty");
      return api->MakeVoid(api);
    }
    result /= fs::path(args[i].value.strVal);
  }
  return MkStr(api, ToSlash(result.string()).c_str());
}

// path.normalize(p) — collapse . and .., normalize separators
LangSlot PathNormalize(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "normalize", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "normalize requires a string argument");
    return api->MakeVoid(api);
  }
  // Convert to forward slashes BEFORE trimming: on Windows lexically_normal
  // emits backslash separators, so the trailing-separator strip below must
  // run against the normalized forward-slash form.
  std::string result = ToSlash(fs::path(args[0].value.strVal).lexically_normal().string());
  // empty input normalizes to "." (lexically_normal of an
  // empty path is empty); strip a trailing separator except for the root.
  if (result.empty()) {
    result = ".";
  }
  if (result.size() > 1 && result.back() == '/') {
    result.pop_back();
  }
#ifdef _WIN32
  if (result.size() > 1 && result.back() == '\\') {
    result.pop_back();
  }
#endif
  return api->MakeString(api, result.data(), result.size());
}

// path.resolve(...) — resolve to absolute path (lexical, prepends cwd if relative)
LangSlot PathResolve(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "resolve", args, argc)) {
    return api->MakeVoid(api);
  }
  fs::path result;
  bool foundAbsolute = false;
  for (int i = argc - 1; i >= 0; --i) {
    if (args[i].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "resolve arguments must be strings");
      return api->MakeVoid(api);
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
    if (ec) {
      RaiseErr(api, "RuntimeError", "resolve: cannot determine the current working directory");
      return api->MakeVoid(api);
    }
    result = cwd / result;
  }
  result = result.lexically_normal();
  std::string resultStr = ToSlash(result.string());
  // Strip trailing separator (lexically_normal adds one on some paths); on
  // POSIX a trailing backslash is a filename character, not a separator.
  if (result.has_relative_path() && !resultStr.empty() && resultStr.back() == '/') {
    resultStr.pop_back();
  }
#ifdef _WIN32
  if (resultStr.size() > 1 && resultStr.back() == '\\') {
    resultStr.pop_back();
  }
#endif
  return api->MakeString(api, resultStr.data(), resultStr.size());
}

// path.relative(from, to) — compute relative path
LangSlot PathRelative(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "relative", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "relative requires exactly two string arguments");
    return api->MakeVoid(api);
  }
  fs::path from(args[0].value.strVal);
  fs::path to(args[1].value.strVal);
  fs::path result = to.lexically_relative(from);
  if (result.empty()) {
    // lexically_relative returns empty for crossed roots, mixed absolute and
    // relative forms, and '..' escapes; the documented proximate semantics
    // fall back to the target path itself.
    result = to;
  }
  return MkStr(api, ToSlash(result.string()).c_str());
}

// path.dirname(p) — parent directory
LangSlot PathDirName(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "dirName", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "dirname requires a string argument");
    return api->MakeVoid(api);
  }
  fs::path p(args[0].value.strVal);
  std::string result = ToSlash(p.parent_path().string());
  // Strip trailing slashes (except for root "/") to match POSIX dirname semantics
  // (Windows std::filesystem::path keeps trailing slashes in parent_path)
  while (result.size() > 1 && result.back() == '/') {
    result.pop_back();
  }
  return api->MakeString(api, result.data(), result.size());
}

// path.basename(p[, ext]) — filename, optionally strip ext
LangSlot PathBaseName(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "baseName", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc < 1 || argc > 2 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "basename requires (path[, ext])");
    return api->MakeVoid(api);
  }
  fs::path p(args[0].value.strVal);
  std::string name = p.filename().string();
  if (argc == 2) {
    if (args[1].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "basename ext must be a string");
      return api->MakeVoid(api);
    }
    std::string ext(args[1].value.strVal);
    if (!ext.empty() && name.size() >= ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0) {
      name = name.substr(0, name.size() - ext.size());
    }
  }
  return api->MakeString(api, name.data(), name.size());
}

// path.extname(p) — extension (with leading dot)
LangSlot PathExtName(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "extName", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "extname requires a string argument");
    return api->MakeVoid(api);
  }
  fs::path p(args[0].value.strVal);
  return MkStr(api, p.extension().string().c_str());
}

// path.parse(p) — return dict with {root, dir, base, name, ext}
LangSlot PathParse(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "parse", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "parse requires a string argument");
    return api->MakeVoid(api);
  }
  fs::path p(args[0].value.strVal);

  LangSlot dict = api->NewContainer(api, LANG_CONTAINER_DICT);
  api->Set(api, dict, MkStr(api, "root"), MkStr(api, ToSlash(p.root_path().string()).c_str()), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "dir"), MkStr(api, ToSlash(p.parent_path().string()).c_str()), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "base"), MkStr(api, p.filename().string().c_str()), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "name"), MkStr(api, p.stem().string().c_str()), LANG_SET_PUT);
  api->Set(api, dict, MkStr(api, "ext"), MkStr(api, p.extension().string().c_str()), LANG_SET_PUT);
  return dict;
}

// path.format(parts) — inverse of parse, reconstruct path from dict
// Note: ALang dict literals arrive as LANG_SLOT_OBJECT; the Get entry reads keys.
// Fetch a dict field as a string. Missing key -> absent (present=false);
// present but non-string -> ValueError
static bool GetFormatField(LangModuleApi *api, void *parts, const char *name, std::string &out, bool &present) {
  LangSlot slot = api->Get(api, ObjSlot(parts), api->MakeString(api, name, strlen(name)), LANG_READ_HAND_OUT);
  if (slot.type == LANG_SLOT_VOID) {
    present = false;
    out.clear();
    return true;
  }
  if (slot.type != LANG_SLOT_STRING) {
    std::string msg = std::string("format: dict field '") + name + "' must be a string";
    RaiseErr(api, "ValueError", msg.c_str());
    return false;
  }
  present = true;
  // Length-carried read: the attribute slot may carry embedded NULs and the
  // rejection check downstream must see them (strlen would truncate here).
  out.assign(slot.value.strVal, LangSlotStrLen(&slot));
  return true;
}

// path.format(parts) — inverse of parse, reconstruct path from dict.
// Field values that are present but not strings raise ValueError; absent
// fields are simply omitted from the reconstruction.
LangSlot PathFormat(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (argc != 1 || args[0].type != LANG_SLOT_OBJECT) {
    RaiseErr(api, "TypeError", "format requires exactly one dict argument");
    return api->MakeVoid(api);
  }
  // Lists and sets are objects too but not dicts: their fields all read void
  // and the result silently degraded to "".
  if (api->ContainerKind(api, args[0].value.objVal) != LANG_CONTAINER_DICT) {
    RaiseErr(api, "TypeError", "format requires exactly one dict argument");
    return api->MakeVoid(api);
  }

  void *parts = args[0].value.objVal;

  std::string base, dir, name, ext;
  bool hasBase = false, hasDir = false, hasName = false, hasExt = false;
  if (!GetFormatField(api, parts, "base", base, hasBase)) {
    return api->MakeVoid(api);
  }
  if (!GetFormatField(api, parts, "dir", dir, hasDir)) {
    return api->MakeVoid(api);
  }
  if (!GetFormatField(api, parts, "name", name, hasName)) {
    return api->MakeVoid(api);
  }
  if (!GetFormatField(api, parts, "ext", ext, hasExt)) {
    return api->MakeVoid(api);
  }
  // The fields assemble into a path, so they reject embedded NULs like the
  // direct path arguments do.
  const std::string *fields[] = {&base, &dir, &name, &ext};
  for (const std::string *f : fields) {
    if (f->find('\0') != std::string::npos) {
      RaiseErr(api, "ValueError", "format: path fields must not contain NUL bytes");
      return api->MakeVoid(api);
    }
  }

  // If 'base' is present and non-empty, use it directly
  if (hasBase && !base.empty()) {
    if (hasDir && !dir.empty()) {
      fs::path result = fs::path(dir) / base;
      return MkStr(api, ToSlash(result.string()).c_str());
    }
    return api->MakeString(api, base.data(), base.size());
  }

  // Otherwise, reconstruct from name + ext
  std::string filename;
  if (hasName) {
    filename = name;
  }
  if (hasExt) {
    filename += ext;
  }
  if (hasDir && !dir.empty()) {
    fs::path result = fs::path(dir) / filename;
    return MkStr(api, ToSlash(result.string()).c_str());
  }
  return api->MakeString(api, filename.data(), filename.size());
}

// path.isAbsolute(p) — check if path is absolute
LangSlot PathIsAbsolute(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "isAbsolute", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "isAbsolute requires a string argument");
    return api->MakeVoid(api);
  }
  fs::path p(args[0].value.strVal);
  return api->MakeBool(api, p.is_absolute());
}

// path.toSlash(p) — convert OS-native to forward slash
LangSlot PathToSlash(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "toSlash", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "toSlash requires a string argument");
    return api->MakeVoid(api);
  }
  return MkStr(api, ToSlash(args[0].value.strVal).c_str());
}

// path.fromSlash(p) — convert forward slash to OS-native
LangSlot PathFromSlash(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "fromSlash", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "fromSlash requires a string argument");
    return api->MakeVoid(api);
  }
  return MkStr(api, ToNative(args[0].value.strVal).c_str());
}

// path.expanduser(p) — expand ~ to home directory (pure getenv, no fs access)
LangSlot PathExpandUser(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "expandUser", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "expandUser requires a string argument");
    return api->MakeVoid(api);
  }
  const char *path = args[0].value.strVal;
  if (path == nullptr || path[0] != '~') {
    return MkStr(api, path ? path : "");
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
    if (home == nullptr) {
      // no silent passthrough when the home directory
      // cannot be determined.
      RaiseErr(api, "OSError", "expandUser: cannot determine home directory");
      return api->MakeString(api, "", 0);
    }
    homeDir = home;
  } else {
#ifdef _WIN32
    // ~user lookup requires the POSIX passwd database.
    RaiseErr(api, "OSError", "expandUser: ~user expansion is not supported on Windows");
    return api->MakeString(api, "", 0);
#else
    // Reentrant lookup: getpwnam returns a static buffer that two workers
    // expanding ~user concurrently would tear (fs/os use _r for the same
    // reason).
    struct passwd pw;
    struct passwd *pwResult = nullptr;
    char buf[16384];
    if (getpwnam_r(userPart.c_str(), &pw, buf, sizeof(buf), &pwResult) != 0 || pwResult == nullptr ||
        pw.pw_dir == nullptr || pw.pw_dir[0] == '\0') {
      std::string msg = "expandUser: unknown user '" + userPart + "'";
      RaiseErr(api, "OSError", msg.c_str());
      return api->MakeString(api, "", 0);
    }
    homeDir = pw.pw_dir;
#endif
  }

  result = homeDir + (slashPos == std::string::npos ? "" : result.substr(slashPos));
  return MkStr(api, ToSlash(result).c_str());
}

// ============================================================
// New functions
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
LangSlot PathCommonPath(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "commonPath", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc < 2) {
    RaiseErr(api, "TypeError", "commonPath requires at least two paths");
    return api->MakeVoid(api);
  }
  std::vector<std::vector<std::string>> all;
  for (int i = 0; i < argc; ++i) {
    if (args[i].type != LANG_SLOT_STRING) {
      RaiseErr(api, "TypeError", "commonPath requires string paths");
      return api->MakeVoid(api);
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
  // Absolute and relative inputs share no root: treating their segment
  // overlap as common produced "a/b" for ("/a/b", "a/b").
  bool anyAbsolute = false;
  bool anyRelative = false;
  for (int i = 0; i < argc; ++i) {
    char c0 = args[i].value.strVal[0];
    if (c0 == '/' || c0 == '\\') {
      anyAbsolute = true;
    } else {
      anyRelative = true;
    }
  }
  if (anyAbsolute && anyRelative) {
    return api->MakeString(api, "", 0);
  }
  bool allAbsolute = anyAbsolute;
  if (common.empty()) {
    // No shared segments. One input being the root itself still makes the
    // root the common prefix ("/" vs "/a" -> "/"); two absolute paths that
    // only share the root have no common path ("/a/b" vs "/c/d" -> "").
    for (int i = 0; i < argc; ++i) {
      const std::string &v = args[i].value.strVal;
      if (v == "/" || v == "\\") {
        return MkStr(api, "/");
      }
    }
    return api->MakeString(api, "", 0);
  }
  std::string out;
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
  return api->MakeString(api, out.data(), out.size());
}

// sameFile(a, b) — canonical comparison (resolves symlinks/relative paths)
LangSlot PathSameFile(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "sameFile", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 2 || args[0].type != LANG_SLOT_STRING || args[1].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "sameFile requires two string paths");
    return api->MakeBool(api, 0);
  }
  // Use separate error_code variables: a shared one would let cb's success
  // clear ca's failure, then ca (in an unspecified state) would be compared.
  std::error_code ecA, ecB;
  auto ca = fs::weakly_canonical(fs::path(args[0].value.strVal), ecA);
  auto cb = fs::weakly_canonical(fs::path(args[1].value.strVal), ecB);
  if (ecA || ecB) {
    return api->MakeBool(api, 0);
  }
  return api->MakeBool(api, ca == cb ? 1 : 0);
}

// isLink(p) — checks whether the path is a symbolic link (lstat-based).
LangSlot PathIsLink(LangModuleApi *api, void *data, const LangSlot *args, int argc) {
  if (PathArgsHaveNul(api, "isLink", args, argc)) {
    return api->MakeVoid(api);
  }
  if (argc != 1 || args[0].type != LANG_SLOT_STRING) {
    RaiseErr(api, "TypeError", "isLink requires a string path");
    return api->MakeBool(api, 0);
  }
  std::error_code ec;
  return api->MakeBool(api, std::filesystem::is_symlink(args[0].value.strVal, ec) ? 1 : 0);
}
