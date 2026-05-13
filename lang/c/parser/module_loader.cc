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

#include "common/common.h"
#include "common/logger.h"
#include "lexer/lexer.h"
#include "parser/parser.h"

namespace lang {
namespace parser {

namespace fs = std::filesystem;

ModuleLoader::ModuleLoader() {
  // Add default import paths
  importPaths_.push_back(".");  // Current directory

  // Add path from environment variable if set
  const char* alangPath = std::getenv("ALANG_PATH");
  if (alangPath != nullptr) {
    importPaths_.push_back(alangPath);
  }
}

ModuleLoader::~ModuleLoader() {
  LOG_OUT << "Call ~ModuleLoader";
}

void ModuleLoader::AddImportPath(const std::string& path) {
  importPaths_.push_back(path);
}

ModuleInfo* ModuleLoader::LoadModule(const std::string& moduleName, const std::string& currentFile) {
  // Check if already loaded
  if (IsLoaded(moduleName)) {
    return GetModule(moduleName);
  }

  // Find module file
  std::string filepath = FindModuleFile(moduleName, currentFile);
  if (filepath.empty()) {
    std::stringstream ss;
    ss << "error: cannot find module '" << moduleName << "'";
    CompileMessage(currentFile, ss.str());
    exit(EXIT_FAILURE);
  }

  // Parse and load module
  return ParseModuleFile(filepath, moduleName);
}

ModuleInfo* ModuleLoader::GetModule(const std::string& moduleName) {
  auto it = loadedModules_.find(moduleName);
  if (it != loadedModules_.end()) {
    return it->second.get();
  }
  return nullptr;
}

bool ModuleLoader::IsLoaded(const std::string& moduleName) {
  return loadedModules_.find(moduleName) != loadedModules_.end();
}

const std::map<std::string, std::unique_ptr<ModuleInfo>>& ModuleLoader::GetLoadedModules() const {
  return loadedModules_;
}

std::string ModuleLoader::FindModuleFile(const std::string& moduleName, const std::string& currentFile) {
  // Module filename: moduleName.al
  std::string moduleFile = moduleName + ".al";

  // First, search relative to current file's directory
  if (!currentFile.empty()) {
    fs::path currentDir = fs::path(currentFile).parent_path();
    fs::path candidate = currentDir / moduleFile;
    if (fs::exists(candidate)) {
      return candidate.string();
    }
  }

  // Then search in import paths
  for (const auto& path : importPaths_) {
    fs::path candidate = fs::path(path) / moduleFile;
    if (fs::exists(candidate)) {
      return candidate.string();
    }
  }

  // Not found
  return "";
}

ModuleInfo* ModuleLoader::ParseModuleFile(const std::string& filepath, const std::string& moduleName) {
  LOG_OUT << "Loading module: " << moduleName << " from " << filepath;

  // Create Lexer and Parser for module file
  Lexer lexer(filepath);
  Parser parser(&lexer);

  // Parse module
  StmtConstPtr moduleStmt = parser.ParseCode();
  if (moduleStmt == nullptr || moduleStmt->type != StmtType_Module) {
    std::stringstream ss;
    ss << "error: failed to parse module '" << moduleName << "'";
    CompileMessage(filepath, ss.str());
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

  LOG_OUT << "Module '" << moduleName << "' exports: "
          << loadedModules_[moduleName]->exportedVars.size() << " vars, "
          << loadedModules_[moduleName]->exportedFuncs.size() << " funcs, "
          << loadedModules_[moduleName]->exportedClasses.size() << " classes";

  return loadedModules_[moduleName].get();
}

void ModuleLoader::ExtractExports(ModuleInfo* info) {
  // Deprecated - symbols extracted directly in ParseModuleFile
}

}  // namespace parser
}  // namespace lang