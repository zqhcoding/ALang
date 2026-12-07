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

#include "parser/module_loader.h"
#include "common/path_utf8.h"

#include <cstdlib>
#include <filesystem>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <climits>

#include "common/common.h"
#include "common/diagnostic.h"
#include "common/logger.h"
#include "lexer/lexer.h"
#include "parser/parser.h"

namespace lang {
namespace parser {

namespace fs = std::filesystem;

bool IsBuiltinNativeModuleName(const std::string &moduleName) {
  // The memory-governance facade module: bound by the VM itself (no shared
  // library, no .al source), so the import classification must not spend the
  // filesystem searches on it.
  if (moduleName == "gc") {
    return true;
  }
  // The capability-governance facade module: query/request/
  // revoke over the host-injected policy; also VM-bound.
  return moduleName == "capability";
}

ModuleLoader::ModuleLoader() {
  // No cwd in importPaths_ — entry directory (set by SetEntryDirectory)
  // replaces cwd as the primary search path, making import resolution
  // independent of where the user runs the program.

  // Add paths from environment variable if set. Multi-path value: separated
  // by ':' on POSIX and ';' on Windows (same convention as sys.path in
  // modules/sys_adapter.cc - keep the two in sync: sys.path lists the entry
  // directory, these entries, the exe-relative lib directory and the POSIX
  // system module directory, in this order). Empty entries are
  // skipped; order is preserved and the first matching entry wins.
  const char *langPath = std::getenv("AL_MODULE_PATH");
  if (langPath != nullptr) {
    std::string paths(langPath);
    size_t start = 0;
    while (start <= paths.size()) {
      size_t end = paths.find_first_of(
#ifdef _WIN32
        ";"
#else
        ":"
#endif
        ,
        start);
      std::string entry = (end == std::string::npos) ? paths.substr(start) : paths.substr(start, end - start);
      if (!entry.empty()) {
        importPaths_.push_back(entry);
      }
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
  }

  // Add path relative to the al binary's directory
  // Layout: bin/al + lib/libsocket.so  → binary_dir/../lib/
  // Works for both system install (/usr/local/bin/al → /usr/local/lib/)
  // and standalone (./output/bin/al → ./output/lib/)
#ifdef _WIN32
  char selfPath[MAX_PATH];
  DWORD len = GetModuleFileNameA(NULL, selfPath, sizeof(selfPath) - 1);
  if (len > 0) {
    selfPath[len] = '\0';
    fs::path binDir = fs::path(selfPath).parent_path();
    importPaths_.push_back((binDir / ".." / "lib").lexically_normal().string());
  }
#elif defined(__APPLE__)
  char selfPath[PATH_MAX];
  uint32_t size = sizeof(selfPath) - 1;
  if (_NSGetExecutablePath(selfPath, &size) == 0) {
    selfPath[sizeof(selfPath) - 1] = '\0';
    fs::path binDir = fs::path(selfPath).parent_path();
    importPaths_.push_back((binDir / ".." / "lib").lexically_normal().string());
  }
#else
  char selfPath[PATH_MAX];
  ssize_t len = readlink("/proc/self/exe", selfPath, sizeof(selfPath) - 1);
  if (len > 0) {
    selfPath[len] = '\0';
    fs::path binDir = fs::path(selfPath).parent_path();
    importPaths_.push_back((binDir / ".." / "lib").lexically_normal().string());
  }
#endif

  // Add system path for native modules
  importPaths_.push_back("/usr/lib/alang");
}

void ModuleLoader::SetEntryDirectory(const std::string &entryDir) {
  if (!entryDir.empty()) {
    // Non-throwing probing throughout: a path that cannot be canonicalized
    // or stat'ed falls back to the cwd, never a process-fatal error.
    std::error_code ec;
    fs::path canonicalPath = fs::weakly_canonical(Utf8ToPath(entryDir), ec);
    std::string canonical = ec ? std::string() : PathToU8(canonicalPath);
    bool isDir = !ec && fs::is_directory(canonicalPath, ec) && !ec;
    if (canonical.empty() || canonical == "." || !isDir) {
#ifdef _WIN32
      char cwdBuf[MAX_PATH];
      if (_getcwd(cwdBuf, sizeof(cwdBuf)) != nullptr) {
        canonical = cwdBuf;
      } else {
        return;
      }
#else
      char cwdBuf[PATH_MAX];
      if (getcwd(cwdBuf, sizeof(cwdBuf)) != nullptr) {
        canonical = cwdBuf;
      } else {
        return;
      }
#endif
    }
    entryDirectory_ = canonical;
    // Remove any previously set entry directory from importPaths_
    if (!importPaths_.empty() && importPaths_[0] == entryDirectory_) {
      importPaths_[0] = canonical;
    } else {
      // Insert at front (highest priority after source-relative search)
      importPaths_.insert(importPaths_.begin(), canonical);
    }
  }
}

std::string ModuleLoader::GetEntryDirectory() const { return entryDirectory_; }

ModuleLoader::~ModuleLoader() { LOG_D << "Call ~ModuleLoader"; }

void ModuleLoader::AddImportPath(const std::string &path) { importPaths_.push_back(path); }

ModuleInfo *ModuleLoader::LoadModule(const std::string &moduleName, const std::string &currentFile) {
  // Check if already loaded
  if (IsLoaded(moduleName)) {
    return GetModule(moduleName);
  }

  // Find module file
  std::string filepath = FindModuleFile(moduleName, currentFile);
  if (filepath.empty()) {
    std::stringstream ss;
    ss << "cannot find module '" << moduleName << "'";
    frontend::RaiseFrontendFatal(currentFile, 0, 0, 1, ss.str());
  }

  // Check if native module (any shared-library extension)
  if (HasNativeLibExt(filepath)) {
    // Create ModuleInfo for native module (no parsing needed)
    auto info = std::make_unique<ModuleInfo>();
    info->name = moduleName;
    info->filepath = filepath;
    info->isNative = true;
    info->nativePath = filepath;
    loadedModules_[moduleName] = std::move(info);
    LOG_D << "Loading native module: " << moduleName << " from " << filepath;
    return loadedModules_[moduleName].get();
  }

  // Check if pre-compiled bytecode module (.alc)
  bool isAlc = filepath.size() >= 4 && filepath.substr(filepath.size() - 4) == ".alc";

  if (isAlc) {
    // Create ModuleInfo for pre-compiled .alc module (no parsing needed)
    auto info = std::make_unique<ModuleInfo>();
    info->name = moduleName;
    info->filepath = filepath;
    info->isAlc = true;
    info->isNative = false;  // .alc is bytecode, not native .so
    info->nativePath = filepath;
    loadedModules_[moduleName] = std::move(info);
    LOG_D << "Loading pre-compiled .alc module: " << moduleName << " from " << filepath;
    return loadedModules_[moduleName].get();
  }

  // Parse and load .al module
  return ParseModuleFile(filepath, moduleName);
}

ModuleInfo *ModuleLoader::GetModule(const std::string &moduleName) {
  auto it = loadedModules_.find(moduleName);
  if (it != loadedModules_.end()) {
    return it->second.get();
  }
  return nullptr;
}

bool ModuleLoader::IsLoaded(const std::string &moduleName) {
  return loadedModules_.find(moduleName) != loadedModules_.end();
}

const std::map<std::string, std::unique_ptr<ModuleInfo>> &ModuleLoader::GetLoadedModules() const {
  return loadedModules_;
}

std::string ModuleLoader::FindModuleFile(const std::string &moduleName, const std::string &currentFile) {
  // VM built-in native modules have no gc.al / gc.so of their own to find
  // (the VM loader binds the module itself; see EnsureNativeModuleLoaded),
  // but a user source file of the same name still wins the bare-name
  // resolution: the import order puts "the current file's directory" first
  // for .al sources (module_loader.cc search chain).
  // Only when no .al source exists anywhere in the search chain does the
  // sentinel short-circuit the remaining .alc/.so probes, which would be
  // futile for a VM-bound facade.
  if (IsBuiltinNativeModuleName(moduleName)) {
    std::string alPath = FindAlModuleFile(moduleName, currentFile);
    if (!alPath.empty()) {
      return alPath;
    }
    return std::string(kBuiltinModuleSentinelPrefix) + moduleName + ".so";
  }

  // First, try .al (source module — preferred)
  std::string alPath = FindAlModuleFile(moduleName, currentFile);
  if (!alPath.empty()) {
    return alPath;
  }

  // Then, try .alc (bytecode cache module — for stdlib .al modules compiled to .alc)
  std::string alcPath = FindAlcModuleFile(moduleName, currentFile);
  if (!alcPath.empty()) {
    return alcPath;
  }

  // Then, try .so (native module)
  std::string soPath = FindNativeModuleFile(moduleName, currentFile);
  if (!soPath.empty()) {
    return soPath;
  }

  // Not found
  return "";
}

// Probe one module-search candidate: canonicalize, test existence and
// return the UTF-8 form. All filesystem probing uses the non-throwing
// overloads - a search root that cannot be probed (permissions, bad
// encoding) is skipped, never a process-fatal error.
static bool ProbeCandidate(const fs::path &dir, const std::string &leaf, std::string &out) {
  std::error_code ec;
  fs::path candidate = fs::weakly_canonical(dir / Utf8ToPath(leaf), ec);
  if (ec) {
    return false;
  }
  // Regular files only: a DIRECTORY named "<mod>.al" must not pass the
  // probe (the old exists() check let it hijack resolution and the lexer
  // failed later with a misleading "fail to read line").
  const bool regular = fs::is_regular_file(candidate, ec);
  if (ec || !regular) {
    return false;
  }
  out = PathToU8(candidate);
  return true;
}

std::string ModuleLoader::FindAlModuleFile(const std::string &moduleName, const std::string &currentFile) {
  std::string moduleFile = moduleName + ".al";

  std::string found;
  // Search relative to current file's directory
  if (!currentFile.empty() && ProbeCandidate(Utf8ToPath(currentFile).parent_path(), moduleFile, found)) {
    return found;
  }

  // Search in import paths
  for (const auto &path : importPaths_) {
    if (ProbeCandidate(Utf8ToPath(path), moduleFile, found)) {
      return found;
    }
  }

  return "";
}

std::string ModuleLoader::FindAlcModuleFile(const std::string &moduleName, const std::string &currentFile) {
  std::string moduleFile = moduleName + ".alc";

  std::string found;
  // Search relative to current file's directory (same order as FindAlModuleFile)
  if (!currentFile.empty()) {
    const fs::path currentDir = Utf8ToPath(currentFile).parent_path();
    if (ProbeCandidate(currentDir, moduleFile, found)) {
      return found;
    }
    // Also check .alc/ cache directory structure under current file's directory
    if (ProbeCandidate(currentDir, ".alc/" + moduleFile, found)) {
      return found;
    }
  }

  // Search in import paths
  for (const auto &path : importPaths_) {
    const fs::path root = Utf8ToPath(path);
    // Direct search: importPath/<moduleName>.alc
    if (ProbeCandidate(root, moduleFile, found)) {
      return found;
    }
    // Cache directory search: importPath/.alc/<moduleName>.alc
    if (ProbeCandidate(root, ".alc/" + moduleFile, found)) {
      return found;
    }
  }

  return "";
}

std::string ModuleLoader::FindNativeModuleFile(const std::string &moduleName, const std::string &currentFile) {
  // Shared-library extensions across platforms; the host platform's own
  // extension is tried first, the others afterwards so fixtures and module
  // trees built for a different platform still resolve (the OS loader then
  // decides whether the file is actually loadable).
#ifdef _WIN32
  static constexpr const char *kLibExts[] = {".dll", ".dylib", ".so"};
#elif defined(__APPLE__)
  static constexpr const char *kLibExts[] = {".dylib", ".so", ".dll"};
#else
  static constexpr const char *kLibExts[] = {".so", ".dylib", ".dll"};
#endif
  for (const char *kLibExt : kLibExts) {
    // Try both lib<name>.<ext> and <name>.<ext> patterns
    std::string patterns[] = {"lib" + moduleName + kLibExt, moduleName + kLibExt};
    std::string found;
    for (const auto &moduleFile : patterns) {
      // Search relative to current file's directory
      if (!currentFile.empty() && ProbeCandidate(Utf8ToPath(currentFile).parent_path(), moduleFile, found)) {
        return found;
      }

      // Search in import paths
      for (const auto &path : importPaths_) {
        if (ProbeCandidate(Utf8ToPath(path), moduleFile, found)) {
          return found;
        }
      }
    }
  }

  return "";
}

bool ModuleLoader::HasNativeLibExt(const std::string &path) {
  static constexpr const char *kNativeLibExts[] = {".dll", ".dylib", ".so"};
  for (const char *ext : kNativeLibExts) {
    const size_t extLen = std::char_traits<char>::length(ext);
    if (path.size() >= extLen && path.compare(path.size() - extLen, extLen, ext) == 0) {
      return true;
    }
  }
  return false;
}

ModuleInfo *ModuleLoader::ParseModuleFile(const std::string &filepath, const std::string &moduleName) {
  LOG_D << "Loading module: " << moduleName << " from " << filepath;

  // Create Lexer and Parser for module file
  Lexer lexer(filepath);
  Parser parser(&lexer);

  // Parse module
  StmtConstPtr moduleStmt = parser.ParseCode();
  if (moduleStmt == nullptr || moduleStmt->type != StmtType_Module) {
    std::stringstream ss;
    ss << "failed to parse module '" << moduleName << "'";
    frontend::RaiseFrontendFatal(filepath, 0, 0, 1, ss.str());
  }

  // Create ModuleInfo
  auto info = std::make_unique<ModuleInfo>();
  info->name = moduleName;
  info->filepath = filepath;

  // Extract exported symbols directly from AST
  for (size_t i = 0; i < moduleStmt->stmt.Module.len; ++i) {
    StmtConstPtr child = moduleStmt->stmt.Module.body[i];
    if (child == nullptr) {
      continue;
    }

    if (child->type == StmtType_Assign && child->stmt.Assign.target != nullptr &&
        child->stmt.Assign.target->type == ExprType_Name) {
      info->exportedVars.push_back(*child->stmt.Assign.target->expr.Name.identifier);
    } else if (child->type == StmtType_Function && child->stmt.Function.name != nullptr &&
               child->stmt.Function.name->type == ExprType_Name) {
      info->exportedFuncs.push_back(*child->stmt.Function.name->expr.Name.identifier);
    } else if (child->type == StmtType_Class && child->stmt.Class.name != nullptr &&
               child->stmt.Class.name->type == ExprType_Name) {
      info->exportedClasses.push_back(*child->stmt.Class.name->expr.Name.identifier);
    }
  }

  // Cache the module
  loadedModules_[moduleName] = std::move(info);

  LOG_D << "Module '" << moduleName << "' exports: " << loadedModules_[moduleName]->exportedVars.size() << " vars, "
        << loadedModules_[moduleName]->exportedFuncs.size() << " funcs, "
        << loadedModules_[moduleName]->exportedClasses.size() << " classes";

  return loadedModules_[moduleName].get();
}

}  // namespace parser
}  // namespace lang