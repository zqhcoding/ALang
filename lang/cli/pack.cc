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

#include "pack.h"

#include "common/common.h"
#include "compiler/cache/bundle_cache.h"
#include "compiler/cache/bytecode_cache.h"
#include "compiler/compiler.h"
#include "parser/module_loader.h"
#include "self_extract.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <random>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#define LANG_PACK_ENVIRON (*_NSGetEnviron())
#else
extern char **environ;
#define LANG_PACK_ENVIRON environ
#endif
#endif

namespace fs = std::filesystem;

using namespace lang;

namespace lang {
namespace pack {

bool BuildBundleDir(compiler::Compiler *compiler, const std::string &mainModuleName, const std::string &bundleDir,
                    std::string &errOut, size_t *moduleCount) {
  if (moduleCount != nullptr) {
    *moduleCount = 0;
  }
  // The parser accepts '..' segments in import statements ("import ../evil"
  // is legal source syntax), so module names must never be joined onto the
  // bundle directory unchecked — that would write .alc files outside the
  // bundle root (and, for --pack, outside the temp workspace entirely).
  if (!IsSafeModuleRelPath(mainModuleName)) {
    errOut = "unsafe module name for bundle layout: '" + mainModuleName + "'";
    return false;
  }
  std::error_code ec;
  fs::create_directories(bundleDir, ec);
  if (ec) {
    errOut = "cannot create bundle dir " + bundleDir + ": " + ec.message();
    return false;
  }

  // Save main module as standalone .alc (no source dependency)
  compiler::BytecodeCache mainAlcCache;
  std::string mainAlcPath = bundleDir + "/main.alc";
  const std::vector<compiler::Code> mainCodesSnapshot(compiler->codes().begin(), compiler->codes().end());
  if (!mainAlcCache.SaveStandalone(mainAlcPath, mainCodesSnapshot, mainModuleName)) {
    errOut = "cannot save standalone main.alc to " + mainAlcPath;
    return false;
  }

  // Collect all transitive module codes
  auto allModuleCodes = compiler->CollectTransitiveModuleCodes();

  // Build manifest module entries
  compiler::BundleManifest manifest;
  manifest.mainModule = mainModuleName;
  compiler::BundleModuleEntry mainEntry;
  mainEntry.moduleName = mainModuleName;
  mainEntry.alcRelativePath = "main.alc";
  mainEntry.dependencies = compiler::BytecodeCache::ExtractDependencies(mainCodesSnapshot);
  manifest.modules.push_back(mainEntry);

  // Save each imported module as standalone .alc (preserving path hierarchy)
  for (const auto &[modName, modCodes] : allModuleCodes) {
    if (!IsSafeModuleRelPath(modName)) {
      errOut = "unsafe module name for bundle layout: '" + modName +
               "' (check import statements for '..' segments or absolute paths)";
      return false;
    }
    // Convert module name to file path: "subpkg/helper" → "subpkg/helper.alc"
    std::string alcRelPath = modName + ".alc";
    std::string alcFullPath = bundleDir + "/" + alcRelPath;

    // Create subdirectories for hierarchical module names
    fs::path alcDir = fs::path(alcFullPath).parent_path();
    if (!alcDir.empty()) {
      fs::create_directories(alcDir, ec);
      if (ec) {
        errOut = "cannot create module dir " + alcDir.string() + ": " + ec.message();
        return false;
      }
    }

    compiler::BytecodeCache modAlcCache;
    if (!modAlcCache.SaveStandalone(alcFullPath, modCodes, modName)) {
      errOut = "cannot save standalone module .alc to " + alcFullPath;
      return false;
    }

    compiler::BundleModuleEntry entry;
    entry.moduleName = modName;
    entry.alcRelativePath = alcRelPath;
    entry.dependencies = compiler::BytecodeCache::ExtractDependencies(modCodes);
    manifest.modules.push_back(entry);
  }

  // Write manifest
  compiler::BundleCache bundleCache;
  std::string manifestPath = bundleDir + "/manifest.alb";
  if (!bundleCache.SaveManifest(manifestPath, manifest)) {
    errOut = "cannot save bundle manifest to " + manifestPath;
    return false;
  }
  if (moduleCount != nullptr) {
    *moduleCount = manifest.modules.size();
  }
  return true;
}

// ---------------------------------------------------------------------------
// Runtime closure collection
// ---------------------------------------------------------------------------

namespace {

// A pending file addition to the payload keyed by lowercase entry name for
// deduplication.
struct FlatFiles {
  std::vector<sfx::AlpaSource> files;
  std::set<std::string> seenNames;
  std::set<std::string> seenPaths;

  void Add(const std::string &entryName, const std::string &sourcePath) {
    std::string lower = ToLower(entryName);
    if (seenNames.count(lower) || seenPaths.count(sourcePath)) {
      return;
    }
    seenNames.insert(lower);
    seenPaths.insert(sourcePath);
    files.push_back({entryName, sourcePath, sfx::SourceIsExecutable(sourcePath)});
  }

  static std::string ToLower(std::string s) {
    for (char &ch : s) {
      if (ch >= 'A' && ch <= 'Z') {
        ch = static_cast<char>(ch - 'A' + 'a');
      }
    }
    return s;
  }
};

#ifdef _WIN32

// Quote a single argument for CreateProcess: the child's argv[0] parsing is
// the CRT's, so backslashes before a quote are doubled and inner quotes are
// doubled-escaped. No shell is involved, so metacharacters (&, ^, %VAR%,
// $(), backticks) are passed through literally.
std::string QuoteArg(const std::string &arg) {
  if (!arg.empty() && arg.find_first_of(" \t\"") == std::string::npos) {
    return arg;
  }
  std::string out = "\"";
  size_t backslashes = 0;
  for (char c : arg) {
    if (c == '\\') {
      ++backslashes;
      continue;
    }
    if (c == '"') {
      out.append(backslashes * 2 + 1, '\\');
      out.push_back('"');
    } else {
      if (backslashes > 0) {
        out.append(backslashes, '\\');
      }
      out.push_back(c);
    }
    backslashes = 0;
  }
  if (backslashes > 0) {
    out.append(backslashes * 2, '\\');
  }
  out.push_back('"');
  return out;
}

#endif

// Run args[0] with the remaining elements as arguments and capture stdout
// (plus stderr when mergeStderr) into `output`. The child is spawned directly
// via argv — never through a shell — so file paths and tool output that
// contain spaces, quotes, or shell metacharacters cannot inject commands.
// Returns false only when the process could not be spawned. `exitCode` (when
// non-null) receives the child's exit status; callers that ignore the exit
// status keep the pre-helper popen() behavior.
bool RunCapture(const std::vector<std::string> &args, std::string &output, bool mergeStderr, std::string &errOut,
                int *exitCode = nullptr) {
  output.clear();
  if (exitCode != nullptr) {
    *exitCode = -1;
  }
#ifdef _WIN32
  SECURITY_ATTRIBUTES sa;
  sa.nLength = sizeof(sa);
  sa.lpSecurityDescriptor = nullptr;
  sa.bInheritHandle = TRUE;
  HANDLE rd = nullptr;
  HANDLE wr = nullptr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) {
    errOut = "CreatePipe failed";
    return false;
  }
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOA si;
  ZeroMemory(&si, sizeof(si));
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = wr;
  si.hStdError = mergeStderr ? wr : GetStdHandle(STD_ERROR_HANDLE);
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  PROCESS_INFORMATION pi;
  ZeroMemory(&pi, sizeof(pi));
  std::string cmdline = QuoteArg(args[0]);
  for (size_t i = 1; i < args.size(); ++i) {
    cmdline += " ";
    cmdline += QuoteArg(args[i]);
  }
  std::vector<char> cmdBuf(cmdline.begin(), cmdline.end());
  cmdBuf.push_back('\0');
  BOOL ok = CreateProcessA(nullptr, cmdBuf.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
  if (!ok) {
    CloseHandle(rd);
    CloseHandle(wr);
    errOut = "cannot spawn " + args[0];
    return false;
  }
  CloseHandle(wr);
  char buf[4096];
  DWORD got = 0;
  while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got > 0) {
    output.append(buf, got);
  }
  CloseHandle(rd);
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  if (exitCode != nullptr) {
    *exitCode = static_cast<int>(code);
  }
  return true;
#else
  int fds[2];
  if (pipe(fds) != 0) {
    errOut = "pipe() failed";
    return false;
  }
  posix_spawn_file_actions_t actions;
  if (posix_spawn_file_actions_init(&actions) != 0) {
    close(fds[0]);
    close(fds[1]);
    errOut = "posix_spawn_file_actions_init failed";
    return false;
  }
  posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
  if (mergeStderr) {
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDERR_FILENO);
  }
  posix_spawn_file_actions_addclose(&actions, fds[0]);
  posix_spawn_file_actions_addclose(&actions, fds[1]);
  std::vector<char *> argv;
  argv.reserve(args.size() + 1);
  for (const auto &a : args) {
    argv.push_back(const_cast<char *>(a.c_str()));
  }
  argv.push_back(nullptr);
  pid_t pid = 0;
  if (posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), LANG_PACK_ENVIRON) != 0) {
    close(fds[0]);
    close(fds[1]);
    posix_spawn_file_actions_destroy(&actions);
    errOut = "cannot spawn " + args[0];
    return false;
  }
  posix_spawn_file_actions_destroy(&actions);
  close(fds[1]);
  char buf[4096];
  for (;;) {
    ssize_t got = read(fds[0], buf, sizeof(buf));
    if (got > 0) {
      output.append(buf, static_cast<size_t>(got));
      continue;
    }
    if (got < 0 && errno == EINTR) {
      continue;
    }
    break;
  }
  close(fds[0]);
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
  }
  if (exitCode != nullptr) {
    *exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  }
  return true;
#endif
}

// Walk the import closure beyond the bundle: for every module name reachable
// from the manifest (directly or through an external stdlib .alc header),
// collect its native library or its external precompiled .alc. Bundle-
// internal modules (SaveStandalone .alc already in the bundle) are skipped.
bool CollectModuleClosure(const std::string &entryFile, const std::string &bundleDir, FlatFiles &flat,
                          std::string &errOut) {
  parser::ModuleLoader loader;
  compiler::BundleCache bundleCache;
  compiler::BundleManifest manifest;
  if (!bundleCache.LoadManifest(bundleDir + "/manifest.alb", manifest)) {
    errOut = "cannot load freshly built bundle manifest";
    return false;
  }

  std::set<std::string> visited;
  std::vector<std::string> queue;
  for (const auto &entry : manifest.modules) {
    if (visited.insert(entry.moduleName).second) {
      queue.push_back(entry.moduleName);
    }
    // Dependencies recorded in the manifest may point at modules that were
    // not compiler-compiled (external stdlib .alc / native) — walk them too.
    for (const auto &dep : entry.dependencies) {
      if (visited.insert(dep).second) {
        queue.push_back(dep);
      }
    }
  }
  while (!queue.empty()) {
    std::string modName = queue.back();
    queue.pop_back();

    // Bundle-internal module: preloaded at runtime from the manifest.
    std::error_code ec;
    if (fs::is_regular_file(fs::path(bundleDir) / (modName + ".alc"), ec)) {
      continue;
    }

    // Native module: collect the shared library.
    std::string nativePath = loader.FindNativeModuleFile(modName, entryFile);
    if (!nativePath.empty()) {
      flat.Add(fs::path(nativePath).filename().string(), nativePath);
      continue;
    }

    // External precompiled .alc (stdlib or AL_MODULE_PATH cache): collect it and
    // walk its own dependencies from the cache header.
    std::string alcPath = loader.FindAlcModuleFile(modName, entryFile);
    if (alcPath.empty()) {
      std::cerr << "warning: module '" << modName << "' not found while packing "
                << "(runtime import may fail in the packed app)" << std::endl;
      continue;
    }
    flat.Add(modName + ".alc", alcPath);

    compiler::BytecodeCache alcCache;
    std::vector<compiler::Code> codes;
    compiler::CachedHeader header;
    if (alcCache.IsValid(alcPath, "", true) && alcCache.Load(alcPath, codes, header)) {
      // Re-extract from the loaded instruction streams instead of trusting
      // the stored header: pre-built stdlib .alc files may carry headers
      // written by an older compiler whose dependency scan missed native
      // imports (Inst_ImportNativeModule pairs).
      for (const auto &dep : compiler::BytecodeCache::ExtractDependencies(codes)) {
        if (visited.insert(dep).second) {
          queue.push_back(dep);
        }
      }
    } else {
      std::cerr << "warning: cannot read .alc header for module '" << modName << "' (" << alcPath
                << "); its dependencies were not collected" << std::endl;
    }
  }
  return true;
}

// ---------------------------------------------------------------------------
// Per-platform dynamic-library dependency closure
// ---------------------------------------------------------------------------

#ifdef _WIN32

// True for inbox OS DLLs that every Windows installation provides (never
// packed). VC runtime DLLs are deliberately NOT listed: a clean machine may
// lack them, so they are collected into the payload.
bool IsSystemDll(const std::string &lowerName) {
  static const std::set<std::string> kSystem = {
    "kernel32.dll", "user32.dll",   "gdi32.dll",    "shell32.dll",  "advapi32.dll", "ole32.dll",
    "oleaut32.dll", "ws2_32.dll",   "ntdll.dll",    "ucrtbase.dll", "rpcrt4.dll",   "sechost.dll",
    "combase.dll",  "comdlg32.dll", "winmm.dll",    "bcrypt.dll",   "crypt32.dll",  "wldap32.dll",
    "normaliz.dll", "msvcrt.dll",   "shlwapi.dll",  "version.dll",  "psapi.dll",    "userenv.dll",
    "dbghelp.dll",  "setupapi.dll", "cfgmgr32.dll", "powrprof.dll", "iphlpapi.dll", "dnsapi.dll",
  };
  if (kSystem.count(lowerName) != 0) {
    return true;
  }
  // CRT forwarder sets (api-ms-win-crt-*.dll etc.) are inbox.
  return lowerName.rfind("api-ms-win-", 0) == 0;
}

// Locate dumpbin.exe via vswhere (standard installer location). Returns ""
// when unavailable.
std::string FindDumpbin() {
  static std::string cached;
  if (!cached.empty()) {
    return cached;
  }
  const char *pf86 = getenv("ProgramFiles(x86)");
  if (pf86 == nullptr) {
    return "";
  }
  std::string vswhere = std::string(pf86) + "\\Microsoft Visual Studio\\Installer\\vswhere.exe";
  std::error_code existsEc;
  if (!fs::exists(vswhere, existsEc) || existsEc) {
    return "";
  }
  // _popen runs via `cmd /c`, which strips the first and last quote when the
  // command starts with a quoted path — wrap the whole command in an extra
  // quote pair (same trick as the unit test's RunCapture).
  // The strict -requires component filter is not reliably registered by every
  // installer layout; retry without it and validate the MSVC tools dir below.
  const char *vswhereArgs[] = {
    " -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath",
    " -latest -products * -property installationPath",
  };
  std::string root;
  std::error_code ec;
  for (const char *args : vswhereArgs) {
    std::string cmd = "\"" + vswhere + "\"" + args;
    std::string wrapped = "\"" + cmd + "\"";
    FILE *pipe = _popen(wrapped.c_str(), "rb");
    if (pipe == nullptr) {
      return "";
    }
    char buf[512];
    while (fgets(buf, sizeof(buf), pipe) != nullptr) {
      std::string line(buf);
      while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
        line.pop_back();
      }
      if (!line.empty()) {
        root = line;
        break;
      }
    }
    _pclose(pipe);
    if (!root.empty() && fs::is_directory(fs::path(root) / "VC" / "Tools" / "MSVC", ec)) {
      break;
    }
    root.clear();
  }
  if (root.empty()) {
    return "";
  }

  // Pick the highest MSVC toolset version that ships dumpbin.
  fs::path msvcRoot = fs::path(root) / "VC" / "Tools" / "MSVC";
  std::string best;
  for (const auto &it : fs::directory_iterator(msvcRoot, ec)) {
    std::error_code ec2;
    fs::path candidate = it.path() / "bin" / "Hostx64" / "x64" / "dumpbin.exe";
    if (fs::is_regular_file(candidate, ec2) && it.path().filename().string() > best) {
      best = candidate.string();
    }
  }
  cached = best;
  return cached;
}

// Read the import table of `file` via dumpbin /DEPENDENTS.
bool ListDllDependents(const std::string &dumpbin, const std::string &file, std::vector<std::string> &out,
                       std::string &errOut) {
  std::string text;
  if (!RunCapture({dumpbin, "/DEPENDENTS", "/IGNORE:40006", file}, text, false, errOut)) {
    errOut = "cannot run dumpbin";
    return false;
  }

  bool inDeps = false;
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t eol = text.find('\n', pos);
    std::string line = text.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.find("Image has the following dependencies") != std::string::npos) {
      inDeps = true;
    } else if (inDeps) {
      size_t first = line.find_first_not_of(" \t");
      if (first != std::string::npos) {
        std::string token = line.substr(first, line.find_last_not_of(" \t") - first + 1);
        // Dep names are PE import strings and always carry the .dll suffix.
        // Blank lines appear both right after the header and before the
        // Summary section, so only a non-import line terminates the block.
        std::string lowerToken = FlatFiles::ToLower(token);
        if (lowerToken.size() >= 4 && lowerToken.compare(lowerToken.size() - 4, 4, ".dll") == 0) {
          out.push_back(token);
        } else {
          break;
        }
      }
    }
    if (eol == std::string::npos) {
      break;
    }
    pos = eol + 1;
  }
  return true;
}

// Resolve a dependent DLL name to a real file: first next to the importing
// binary, then the standard search path (PATH).
std::string ResolveDllFile(const std::string &name, const std::string &siblingDir) {
  std::error_code ec;
  fs::path candidate = fs::path(siblingDir) / name;
  if (fs::is_regular_file(candidate, ec)) {
    return candidate.string();
  }
  char buf[MAX_PATH];
  char *filePart = nullptr;
  DWORD n = SearchPathA(nullptr, name.c_str(), nullptr, MAX_PATH, buf, &filePart);
  if (n > 0 && n < MAX_PATH) {
    return std::string(buf);
  }
  return "";
}

// BFS over dumpbin /DEPENDENTS starting from the collected libraries and the
// interpreter itself. VC runtime DLLs resolve from the toolchain machine and
// are packed; inbox system DLLs are skipped.
bool CloseDllDependencies(const std::vector<std::string> &roots, FlatFiles &flat, std::string &errOut) {
  std::string dumpbin = FindDumpbin();
  if (dumpbin.empty()) {
    std::cerr << "warning: dumpbin.exe not found (VS Build Tools); "
              << "skipping native DLL dependency closure" << std::endl;
    return true;
  }
  std::vector<std::string> queue = roots;
  while (!queue.empty()) {
    std::string file = queue.back();
    queue.pop_back();
    std::vector<std::string> deps;
    if (!ListDllDependents(dumpbin, file, deps, errOut)) {
      return false;
    }
    for (const auto &dep : deps) {
      std::string lower = FlatFiles::ToLower(dep);
      if (IsSystemDll(lower) || flat.seenNames.count(lower) != 0) {
        continue;
      }
      std::string resolved = ResolveDllFile(dep, fs::path(file).parent_path().string());
      if (resolved.empty()) {
        std::cerr << "warning: dependency '" << dep << "' of '" << file << "' not found; "
                  << "the packed app needs it on the target machine" << std::endl;
        continue;
      }
      flat.Add(dep, resolved);
      queue.push_back(resolved);
    }
  }
  return true;
}

#elif defined(__APPLE__)

bool IsSystemDylib(const std::string &path) {
  return path.rfind("/usr/lib/", 0) == 0 || path.rfind("/System/", 0) == 0;
}

// BFS over `otool -L` for collected dylibs and the interpreter. Non-system
// absolute-path dependencies are packed; @rpath/@loader_path entries are
// warned about (v1 expects libraries whose deps resolve via their own dir).
bool CloseDylibDependencies(const std::vector<std::string> &roots, FlatFiles &flat, std::string &errOut) {
  std::vector<std::string> queue = roots;
  while (!queue.empty()) {
    std::string file = queue.back();
    queue.pop_back();
    std::string text;
    std::string spawnErr;
    if (!RunCapture({"otool", "-L", file}, text, false, spawnErr)) {
      errOut = "cannot run otool";
      return false;
    }

    size_t pos = 0;
    while (pos <= text.size()) {
      size_t eol = text.find('\n', pos);
      std::string line = text.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
      size_t first = line.find_first_not_of(" \t");
      if (first != std::string::npos) {
        size_t last = line.find_last_not_of(" \t\r");
        std::string token = line.substr(first, last - first + 1);
        size_t sp = token.find(' ');
        if (sp != std::string::npos) {
          token = token.substr(0, sp);
        }
        // otool prints the header line as "<path>:" — strip the trailing
        // colon before the self-comparison below. With the colon left in,
        // `token != file` never matches and the file queues itself as a
        // dependency: otool then fails on the colon-suffixed path and the
        // bogus "libX.dylib:" entry name is rejected by IsSafeEntryName.
        if (!token.empty() && token.back() == ':') {
          token.pop_back();
        }
        // @loader_path/@executable_path deps are laid out side-by-side in
        // output/lib (build.sh rewrites Homebrew OpenSSL refs to
        // @loader_path). Linux ldd prints resolved absolute paths, but
        // otool keeps the install name — resolve it against the dependent
        // file's directory so libhv/libssl/libcrypto of libhttp.dylib are
        // packed instead of silently skipped.
        if (token.rfind("@loader_path/", 0) == 0) {
          token = fs::path(file).parent_path().string() + "/" + token.substr(strlen("@loader_path/"));
        } else if (token.rfind("@executable_path/", 0) == 0) {
          token = fs::path(file).parent_path().string() + "/" + token.substr(strlen("@executable_path/"));
        }
        // Skip the header line (the first entry is the file itself) and
        // unresolvable @-prefixed install names (@rpath has no single
        // resolution here — warn, matching the v1 contract).
        std::error_code depEc;
        if (!token.empty() && token[0] != '@' && token != file && token.find(".dylib") != std::string::npos) {
          if (IsSystemDylib(token)) {
            // inbox system library: skip
          } else if (fs::is_regular_file(token, depEc) && !depEc) {
            if (flat.seenPaths.count(token) == 0) {
              flat.Add(fs::path(token).filename().string(), token);
              queue.push_back(token);
            }
          } else {
            std::cerr << "warning: dependency '" << token << "' of '" << file
                      << "' not found next to the library; the packed app needs it on the target machine" << std::endl;
          }
        }
      }
      if (eol == std::string::npos) {
        break;
      }
      pos = eol + 1;
    }
  }
  (void)errOut;
  return true;
}

#else  // Linux

bool IsSystemSo(const std::string &soname) {
  // libstdc++/libgcc_s are deliberately NOT on this list: the C++ runtime
  // must travel with the payload. The interpreter and the dlopen'd native
  // modules have to share one runtime instance in the process -- a static
  // runtime inside the interpreter plus a system one loaded by the modules
  // is two instances and aborts at startup. Shipping the builder's runtime
  // also pins the symbol version instead of the target machine's.
  static const char *kSystemPrefixes[] = {
    "linux-vdso", "ld-linux-", "libc.so",   "libm.so", "libpthread",
    "libdl.so",   "librt.so",  "libresolv", "libnsl",  "libcrypt",
  };
  for (const char *prefix : kSystemPrefixes) {
    if (soname.rfind(prefix, 0) == 0) {
      return true;
    }
  }
  return false;
}

// BFS over `ldd` for collected shared objects and the interpreter. Entries
// of the form "libfoo.so.1 => /path (addr)" outside the deny-list are packed
// under their SONAME.
bool CloseSoDependencies(const std::vector<std::string> &roots, FlatFiles &flat, std::string &errOut) {
  std::vector<std::string> queue = roots;
  while (!queue.empty()) {
    std::string file = queue.back();
    queue.pop_back();
    std::string text;
    std::string spawnErr;
    // ldd prints "not a dynamic executable"/loader errors on stderr; merge it
    // so the parser below sees the same text the old shell `2>&1` produced.
    if (!RunCapture({"ldd", file}, text, true, spawnErr)) {
      errOut = "cannot run ldd";
      return false;
    }

    size_t pos = 0;
    while (pos <= text.size()) {
      size_t eol = text.find('\n', pos);
      std::string line = text.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
      size_t arrow = line.find(" => ");
      if (arrow != std::string::npos) {
        size_t first = line.find_first_not_of(" \t");
        if (first != std::string::npos && first < arrow) {
          std::string soname = line.substr(first, arrow - first);
          std::string rest = line.substr(arrow + 4);
          size_t pathStart = rest.find_first_not_of(" \t");
          size_t pathEnd = rest.find(" (", pathStart == std::string::npos ? 0 : pathStart);
          std::string soPath = (pathStart == std::string::npos) ? "" : rest.substr(pathStart, pathEnd - pathStart);
          if (!IsSystemSo(soname) && !soPath.empty() && soPath[0] == '/' && flat.seenPaths.count(soPath) == 0) {
            flat.Add(soname, soPath);
            queue.push_back(soPath);
          } else if (soPath.find("not found") != std::string::npos) {
            std::cerr << "warning: dependency '" << soname << "' of '" << file << "' not found by ldd" << std::endl;
          }
        }
      }
      if (eol == std::string::npos) {
        break;
      }
      pos = eol + 1;
    }
  }
  return true;
}

#endif

}  // namespace

int PackApp(compiler::Compiler *compiler, const std::string &mainModuleName, const std::string &entryFile,
            const std::string &outputPath, const std::vector<std::string> &extraLibs,
            const std::vector<std::string> &extraDirs, bool silent, const std::string &appTagOverride,
            const std::string &appVersionOverride) {
  std::string interpreter = sfx::SelfExePath();
  if (interpreter.empty()) {
    std::cerr << "cannot determine the running interpreter path" << std::endl;
    return EXIT_FAILURE;
  }

  // Same-file guard, checked before any workspace work: `-o` pointing at the
  // running interpreter would open the output stream first (truncating the
  // interpreter to zero bytes) and then fail reading the now-empty source -
  // a destroyed installation. fs::equivalent also catches symlink aliases;
  // a missing output path skips the check (normal first-pack case).
  {
    std::error_code eq;
    if (fs::exists(fs::path(outputPath), eq) && fs::equivalent(fs::path(outputPath), fs::path(interpreter), eq) &&
        !eq) {
      std::cerr << "output path is the running interpreter binary; choose a different -o target: " << outputPath
                << std::endl;
      return EXIT_FAILURE;
    }
  }

  // 1. Build the bundle in a temp workspace. The workspace name carries a
  // random suffix and must be created fresh: a predictable PID-only name in
  // a sticky /tmp let a same-machine attacker pre-create the directory,
  // watch the old remove_all fail silently (the error_code was discarded),
  // and then swap module bytecode before the payload was assembled — the
  // resulting image hashed the injected content and looked self-consistent.
  unsigned long pid = static_cast<unsigned long>(SfxGetPid());
  std::error_code ec;
  fs::path tempBase = fs::temp_directory_path(ec);
  if (ec) {
    std::cerr << "cannot resolve temp directory: " << ec.message() << std::endl;
    return EXIT_FAILURE;
  }
  fs::path tempRoot;
  {
    std::random_device rd;
    for (int attempt = 0; attempt < 8; ++attempt) {
      uint64_t rnd = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
      char suffix[24];
      snprintf(suffix, sizeof(suffix), "%012llx", static_cast<unsigned long long>(rnd));
      fs::path candidate = tempBase / ("alang-pack-" + std::to_string(pid) + "-" + suffix);
      ec.clear();
      // create_directories returns true only when it actually created the
      // directory — an existing candidate (collision or pre-planted) is
      // skipped, never reused.
      if (fs::create_directories(candidate, ec) && !ec) {
        tempRoot = candidate;
        break;
      }
      if (attempt == 7) {
        std::cerr << "cannot create a fresh pack workspace under " << tempBase.string() << std::endl;
        return EXIT_FAILURE;
      }
    }
  }
  // Best-effort cleanup that never stays silent: failing to remove the
  // workspace (e.g. someone else owns the directory) must be visible.
  auto cleanupTemp = [&tempRoot]() {
    std::error_code rmEc;
    fs::remove_all(tempRoot, rmEc);
    if (rmEc) {
      std::cerr << "warning: cannot remove pack workspace " << tempRoot.string() << ": " << rmEc.message() << std::endl;
    }
  };

  std::string bundleDir = (tempRoot / "bundle").string();
  std::string err;
  if (!BuildBundleDir(compiler, mainModuleName, bundleDir, err)) {
    std::cerr << "" << err << std::endl;
    cleanupTemp();
    return EXIT_FAILURE;
  }

  // 2. Collect the runtime closure beyond the bundle: external stdlib .alc
  //    modules, native module libraries and their dependency closure.
  FlatFiles flat;
  if (!CollectModuleClosure(entryFile, bundleDir, flat, err)) {
    std::cerr << "" << err << std::endl;
    cleanupTemp();
    return EXIT_FAILURE;
  }

  // 3. Explicit extra files (--pack-lib).
  for (const auto &lib : extraLibs) {
    if (!fs::is_regular_file(lib, ec)) {
      std::cerr << "--pack-lib file not found: " << lib << std::endl;
      cleanupTemp();
      return EXIT_FAILURE;
    }
    std::string name = fs::path(lib).filename().string();
    if (!sfx::IsSafeEntryName(name)) {
      std::cerr << "--pack-lib file name is not payload-safe: " << name << std::endl;
      cleanupTemp();
      return EXIT_FAILURE;
    }
    flat.Add(name, fs::weakly_canonical(lib, ec).string());
  }

  // 3b. Directory trees (--pack-dir): every regular file below the directory
  //     enters the payload under its path relative to the directory. The
  //     extractor creates the parent directories of such entries.
  for (const auto &dir : extraDirs) {
    std::vector<sfx::AlpaSource> sources;
    std::string err;
    if (!sfx::CollectDirSources(dir, sources, err)) {
      std::cerr << "--pack-dir " << err << std::endl;
      cleanupTemp();
      return EXIT_FAILURE;
    }
    for (const auto &src : sources) {
      if (!sfx::IsSafeEntryName(src.name)) {
        std::cerr << "--pack-dir entry name is not payload-safe: " << src.name << std::endl;
        cleanupTemp();
        return EXIT_FAILURE;
      }
      flat.Add(src.name, src.sourcePath);
    }
  }

  // 4. Dynamic-library dependency closure of the collected native libraries
  //    and of the interpreter itself (VC runtime etc.). Every non-bytecode
  //    payload file is a closure root: versioned SONAMEs (libssl.so.3) do not
  //    end in the platform extension, so a suffix filter would miss them.
  std::vector<std::string> depRoots;
  for (const auto &src : flat.files) {
    bool isAlc = src.name.size() >= 4 && src.name.compare(src.name.size() - 4, 4, ".alc") == 0;
    if (!isAlc) {
      depRoots.push_back(src.sourcePath);
    }
  }
  depRoots.push_back(interpreter);
#ifdef _WIN32
  if (!CloseDllDependencies(depRoots, flat, err)) {
    std::cerr << "" << err << std::endl;
    cleanupTemp();
    return EXIT_FAILURE;
  }
#elif defined(__APPLE__)
  if (!CloseDylibDependencies(depRoots, flat, err)) {
    std::cerr << "" << err << std::endl;
    cleanupTemp();
    return EXIT_FAILURE;
  }
#else
  if (!CloseSoDependencies(depRoots, flat, err)) {
    std::cerr << "" << err << std::endl;
    cleanupTemp();
    return EXIT_FAILURE;
  }
#endif

  // 5. Assemble the payload: bundle files first, then flat additions.
  std::vector<sfx::AlpaSource> sources;
  if (!sfx::CollectDirSources(bundleDir, sources, err)) {
    std::cerr << "" << err << std::endl;
    cleanupTemp();
    return EXIT_FAILURE;
  }
  sources.insert(sources.end(), flat.files.begin(), flat.files.end());
  std::sort(sources.begin(), sources.end(),
            [](const sfx::AlpaSource &a, const sfx::AlpaSource &b) { return a.name < b.name; });

  std::string payload;
  if (!sfx::BuildAlpaPayload(sources, payload, err)) {
    std::cerr << "" << err << std::endl;
    cleanupTemp();
    return EXIT_FAILURE;
  }

  // 6. Output path + app tag. `-o dist/lama` packs to dist/lama(.exe) with
  //    app tag "lama"; default output is <entry-stem> in the current dir.
  fs::path outPath(outputPath);
#ifdef _WIN32
  if (outPath.extension() != ".exe") {
    outPath += ".exe";
  }
#endif
  // The tag identifies the app, not the release: uninstall sweeps every
  // extraction cache under <tag>-*, so embedding the version would strand
  // the previous release's cache. An explicit --app-tag wins; the fallback
  // takes the output name (POSIX keeps the full name, Windows strips the
  // forced .exe suffix only).
  std::string appTag = appTagOverride;
  if (appTag.empty()) {
#ifdef _WIN32
    appTag = outPath.stem().string();
#else
    appTag = outPath.filename().string();
#endif
  }
  std::string appVersion = appVersionOverride;

  fs::path outParent = outPath.parent_path();
  if (!outParent.empty()) {
    fs::create_directories(outParent, ec);
    if (ec) {
      std::cerr << "cannot create output dir " << outParent.string() << ": " << ec.message() << std::endl;
      cleanupTemp();
      return EXIT_FAILURE;
    }
  }

  // 7. Write the packed image: interpreter + payload + trailer.
  if (!sfx::WriteSfxImage(interpreter, payload, appTag, appVersion, outPath.string(), err)) {
    std::cerr << "" << err << std::endl;
    cleanupTemp();
    return EXIT_FAILURE;
  }
#ifdef __APPLE__
  // A Mach-O with an appended payload has an invalid signature; re-sign
  // ad-hoc or the kernel refuses to exec it. Failure is a warning only.
  int signRc = -1;
  std::string signOut;
  std::string signErr;
  RunCapture({"codesign", "--force", "--sign", "-", outPath.string()}, signOut, true, signErr, &signRc);
  if (signRc != 0) {
    std::cerr << "warning: ad-hoc codesign failed; run it manually before distribution" << std::endl;
  }
#endif

#ifdef __APPLE__
  // macOS kills unsigned executables named *.app with SIGKILL at exec time
  // (LaunchServices treats the extension as an application bundle and applies
  // Gatekeeper policy that strict-validation-failing SFX images cannot pass).
  // The image bytes are fine — warn so the user picks a different name.
  if (outPath.extension() == ".app") {
    std::cerr << "warning: output name ends in '.app'; macOS refuses to exec unsigned '.app' "
                 "binaries (SIGKILL) — choose a different output name"
              << std::endl;
  }
#endif

  if (!silent) {
    std::cout << "Packed " << outPath.string() << " (" << payload.size() << " bytes payload, " << sources.size()
              << " files) app tag '" << appTag << "'" << std::endl;
  }

  cleanupTemp();
  return EXIT_SUCCESS;
}

}  // namespace pack
}  // namespace lang
