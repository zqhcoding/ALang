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

#ifndef __PARSER_MODULE_LOADER_H__
#define __PARSER_MODULE_LOADER_H__

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "parser/ast_node.h"

namespace lang {
namespace parser {

// VM built-in native modules (no shared library on disk; the VM loader binds
// them itself - see VM::EnsureNativeModuleLoaded's built-in branch). Shared
// by the parser/compiler import classification and the VM's module loader.
bool IsBuiltinNativeModuleName(const std::string &moduleName);
// Sentinel path FindModuleFile returns for a built-in module: carries a
// native shared-library extension so both the parser's LoadModule and the
// compiler's import classification treat the name as a native module without
// any filesystem probe.
constexpr const char *kBuiltinModuleSentinelPrefix = "<builtin>/";

// Module info: stores parsed module and its exported symbols
struct ModuleInfo {
  std::string name;        // Module name (e.g., "module_a")
  std::string filepath;    // Full path to module file
  bool isNative{false};    // true for .so native modules
  bool isAlc{false};       // true for .alc pre-compiled bytecode modules
  std::string nativePath;  // Path to .so/.alc file (if isNative or isAlc)

  // Exported symbols (collected from module-level statements)
  std::vector<std::string> exportedVars;     // Global variables
  std::vector<std::string> exportedFuncs;    // Functions
  std::vector<std::string> exportedClasses;  // Classes

  // Compiled codes (bytecode) - deep copied to avoid memory issues
  std::vector<std::vector<std::string>> codeSymbols;   // Symbol pools for each code
  std::vector<std::vector<std::string>> codeArgNames;  // Argument names for each code
};

class ModuleLoader {
 public:
  ModuleLoader();
  ~ModuleLoader();

  // Load a module by name (searches in current directory and import paths)
  ModuleInfo *LoadModule(const std::string &moduleName, const std::string &currentFile);

  // Get already loaded module
  ModuleInfo *GetModule(const std::string &moduleName);

  // Check if module is already loaded
  bool IsLoaded(const std::string &moduleName);

  // Add import search path
  void AddImportPath(const std::string &path);

  // Set the entry script directory (replaces cwd as primary search path)
  void SetEntryDirectory(const std::string &entryDir);

  // Get the entry script directory
  std::string GetEntryDirectory() const;

  // Get all loaded modules
  const std::map<std::string, std::unique_ptr<ModuleInfo>> &GetLoadedModules() const;

  // Find module file by name (public for direct use)
  std::string FindModuleFile(const std::string &moduleName, const std::string &currentFile);

  // Find native .so module file by name
  std::string FindNativeModuleFile(const std::string &moduleName, const std::string &currentFile);

  // True when path ends with any platform's shared-library extension
  // (.dll/.dylib/.so). Module trees and test fixtures may carry a foreign
  // platform's extension; the loader resolves them all, the OS loader decides
  // loadability.
  static bool HasNativeLibExt(const std::string &path);

  // Find .al module file by name
  std::string FindAlModuleFile(const std::string &moduleName, const std::string &currentFile);

  // Find .alc bytecode cache file by name (mirrors FindAlModuleFile search order)
  std::string FindAlcModuleFile(const std::string &moduleName, const std::string &currentFile);

 private:
  // Parse module and extract exported symbols
  ModuleInfo *ParseModuleFile(const std::string &filepath, const std::string &moduleName);

  // Import search paths
  std::vector<std::string> importPaths_;

  // Entry script directory (replaces cwd as primary module search path)
  std::string entryDirectory_;

  // Loaded modules cache
  std::map<std::string, std::unique_ptr<ModuleInfo>> loadedModules_;
};

}  // namespace parser
}  // namespace lang

#endif  // __PARSER_MODULE_LOADER_H__