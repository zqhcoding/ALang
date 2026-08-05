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
#include "common/logger.h"
#include "lexer/lexer.h"
#include "parser/parser.h"

namespace lang {
namespace parser {

namespace fs = std::filesystem;

ModuleLoader::ModuleLoader() {
  // No cwd in importPaths_ — entry directory (set by SetEntryDirectory)
  // replaces cwd as the primary search path, making import resolution
  // independent of where the user runs the program.

  // Add path from environment variable if set
  const char *alangPath = std::getenv("ALANG_PATH");
  if (alangPath != nullptr) {
    importPaths_.push_back(alangPath);
  }

  // Add path relative to the alang binary's directory
  // Layout: bin/alang + lib/libsocket.so  → binary_dir/../lib/
  // Works for both system install (/usr/local/bin/alang → /usr/local/lib/)
  // and standalone (./output/bin/alang → ./output/lib/)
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
    std::string canonical = fs::weakly_canonical(entryDir).string();
    if (canonical.empty() || canonical == "." || !fs::is_directory(canonical)) {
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

ModuleLoader::~ModuleLoader() { LOG_OUT << "Call ~ModuleLoader"; }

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
    ss << "error: cannot find module '" << moduleName << "'";
    ReportError(currentFile, 0, 0, 1, ss.str());
    exit(EXIT_FAILURE);
  }

  // Check if native module (<platform_ext>)
#ifdef _WIN32
  static constexpr const char kNativeExt[] = ".dll";
#elif defined(__APPLE__)
  static constexpr const char kNativeExt[] = ".dylib";
#else
  static constexpr const char kNativeExt[] = ".so";
#endif
  size_t nativeExtLen = sizeof(kNativeExt) - 1;
  bool isNative = filepath.size() >= nativeExtLen && filepath.substr(filepath.size() - nativeExtLen) == kNativeExt;

  // Check if pre-compiled bytecode module (.alc)
  bool isAlc = filepath.size() >= 4 && filepath.substr(filepath.size() - 4) == ".alc";

  if (isNative) {
    // Create ModuleInfo for native module (no parsing needed)
    auto info = std::make_unique<ModuleInfo>();
    info->name = moduleName;
    info->filepath = filepath;
    info->isNative = true;
    info->nativePath = filepath;
    loadedModules_[moduleName] = std::move(info);
    LOG_OUT << "Loading native module: " << moduleName << " from " << filepath;
    return loadedModules_[moduleName].get();
  }

  if (isAlc) {
    // Create ModuleInfo for pre-compiled .alc module (no parsing needed)
    auto info = std::make_unique<ModuleInfo>();
    info->name = moduleName;
    info->filepath = filepath;
    info->isAlc = true;
    info->isNative = false;  // .alc is bytecode, not native .so
    info->nativePath = filepath;
    loadedModules_[moduleName] = std::move(info);
    LOG_OUT << "Loading pre-compiled .alc module: " << moduleName << " from " << filepath;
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

std::string ModuleLoader::FindAlModuleFile(const std::string &moduleName, const std::string &currentFile) {
  std::string moduleFile = moduleName + ".al";

  // Search relative to current file's directory
  if (!currentFile.empty()) {
    fs::path currentDir = fs::path(currentFile).parent_path();
    fs::path candidate = fs::weakly_canonical(currentDir / moduleFile);
    if (fs::exists(candidate)) {
      return candidate.string();
    }
  }

  // Search in import paths
  for (const auto &path : importPaths_) {
    fs::path candidate = fs::weakly_canonical(fs::path(path) / moduleFile);
    if (fs::exists(candidate)) {
      return candidate.string();
    }
  }

  return "";
}

std::string ModuleLoader::FindAlcModuleFile(const std::string &moduleName, const std::string &currentFile) {
  std::string moduleFile = moduleName + ".alc";

  // Search relative to current file's directory (same order as FindAlModuleFile)
  if (!currentFile.empty()) {
    fs::path currentDir = fs::path(currentFile).parent_path();
    fs::path candidate = fs::weakly_canonical(currentDir / moduleFile);
    if (fs::exists(candidate)) {
      return candidate.string();
    }
    // Also check .alc/ cache directory structure under current file's directory
    fs::path cacheCandidate = fs::weakly_canonical(currentDir / ".alc" / moduleFile);
    if (fs::exists(cacheCandidate)) {
      return cacheCandidate.string();
    }
  }

  // Search in import paths
  for (const auto &path : importPaths_) {
    // Direct search: importPath/<moduleName>.alc
    fs::path candidate = fs::weakly_canonical(fs::path(path) / moduleFile);
    if (fs::exists(candidate)) {
      return candidate.string();
    }
    // Cache directory search: importPath/.alc/<moduleName>.alc
    fs::path cacheCandidate = fs::weakly_canonical(fs::path(path) / ".alc" / moduleFile);
    if (fs::exists(cacheCandidate)) {
      return cacheCandidate.string();
    }
  }

  return "";
}

std::string ModuleLoader::FindNativeModuleFile(const std::string &moduleName, const std::string &currentFile) {
  // Platform-specific shared library extension
#ifdef _WIN32
  const char *kLibExt = ".dll";
#elif defined(__APPLE__)
  const char *kLibExt = ".dylib";
#else
  const char *kLibExt = ".so";
#endif
  // Try both lib<name>.<ext> and <name>.<ext> patterns
  std::string patterns[] = {"lib" + moduleName + kLibExt, moduleName + kLibExt};

  for (const auto &moduleFile : patterns) {
    // Search relative to current file's directory
    if (!currentFile.empty()) {
      fs::path currentDir = fs::path(currentFile).parent_path();
      fs::path candidate = fs::weakly_canonical(currentDir / moduleFile);
      if (fs::exists(candidate)) {
        return candidate.string();
      }
    }

    // Search in import paths
    for (const auto &path : importPaths_) {
      fs::path candidate = fs::weakly_canonical(fs::path(path) / moduleFile);
      if (fs::exists(candidate)) {
        return candidate.string();
      }
    }
  }

  return "";
}

ModuleInfo *ModuleLoader::ParseModuleFile(const std::string &filepath, const std::string &moduleName) {
  LOG_OUT << "Loading module: " << moduleName << " from " << filepath;

  // Create Lexer and Parser for module file
  Lexer lexer(filepath);
  Parser parser(&lexer);

  // Parse module
  StmtConstPtr moduleStmt = parser.ParseCode();
  if (moduleStmt == nullptr || moduleStmt->type != StmtType_Module) {
    std::stringstream ss;
    ss << "error: failed to parse module '" << moduleName << "'";
    ReportError(filepath, 0, 0, 1, ss.str());
    exit(EXIT_FAILURE);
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

  LOG_OUT << "Module '" << moduleName << "' exports: " << loadedModules_[moduleName]->exportedVars.size() << " vars, "
          << loadedModules_[moduleName]->exportedFuncs.size() << " funcs, "
          << loadedModules_[moduleName]->exportedClasses.size() << " classes";

  return loadedModules_[moduleName].get();
}

}  // namespace parser
}  // namespace lang