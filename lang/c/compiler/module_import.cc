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

// Module import and extern declarations: StabilizeModuleCodes,
// ComputeImportedClassInits, CompileImport, module top-level name
// collection and the extern warning/store paths, extracted verbatim
// from compiler.cc.

#include "compiler/compiler.h"
#include "cache/bytecode_cache.h"  // BytecodeCache implementation
#include "compiler/cache/module_path.h"
#include "compiler/pass/bytecode_passes.h"

#include "common/common.h"
#include "common/diagnostic.h"
#include "common/env_limits.h"
#include "ops/ops_name.h"
#include "native/native_class.h"
#include "native/exception.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <filesystem>

#define TO_STR(s) #s
#define INSTRUCTION(I) TO_STR(I),

namespace lang {
namespace compiler {

void Compiler::StabilizeModuleCodes(std::vector<Code> &moduleCodes) {
  for (auto &code : moduleCodes) {
    for (auto &cons : code.constants) {
      if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
        if (cons.value.str != nullptr) {
          code.stringPool.emplace_back(ConstantString(cons));
          cons.value.str = code.stringPool.back().c_str();
        }
      } else if (cons.type == ConstType_bytes) {
        if (cons.value.str != nullptr) {
          code.stringPool.emplace_back(cons.value.str, cons.strLen);
          cons.value.str = code.stringPool.back().c_str();
        }
      }
    }
    for (auto &cons : code.argDefaults) {
      if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
        if (cons.value.str != nullptr) {
          code.stringPool.emplace_back(ConstantString(cons));
          cons.value.str = code.stringPool.back().c_str();
        }
      } else if (cons.type == ConstType_bytes) {
        if (cons.value.str != nullptr) {
          code.stringPool.emplace_back(cons.value.str, cons.strLen);
          cons.value.str = code.stringPool.back().c_str();
        }
      } else if ((cons.type == ConstType_list || cons.type == ConstType_set || cons.type == ConstType_dict) &&
                 cons.agg != nullptr) {
        // Container-literal defaults: nested str/bytes leaves point into the
        // deserializer's transient pool - copy them into the Code-owned pool
        // exactly like the flat constants above, or they dangle once the
        // loader's local pool dies. Shared trees mutate once per Code; the
        // VM-side stabilization then re-points into the VM pool idempotently.
        StabilizeAggregateStrings(cons.agg, code.stringPool);
      }
    }
  }
}

// Container-aggregate recursion for StabilizeModuleCodes: re-points every
// nested str/bytes leaf into the Code-owned string pool (deepest first via
// recursion; a shared tree is visited once per carrying Code). The pool is
// a StableVector: element addresses never move, so earlier c_str re-points
// survive later appends.
void Compiler::StabilizeAggregateStrings(const std::shared_ptr<ConstantAggregate> &agg,
                                         vm::StableVector<std::string> &stringPool) {
  if (agg == nullptr) {
    return;
  }
  for (auto &item : agg->items) {
    if ((item.type == ConstType_str || item.type == ConstType_fstr) && item.value.str != nullptr) {
      stringPool.emplace_back(ConstantString(item));
      item.value.str = stringPool.back().c_str();
    } else if (item.type == ConstType_bytes && item.value.str != nullptr) {
      stringPool.emplace_back(item.value.str, item.strLen);
      item.value.str = stringPool.back().c_str();
    } else if ((item.type == ConstType_list || item.type == ConstType_set || item.type == ConstType_dict) &&
               item.agg != nullptr) {
      StabilizeAggregateStrings(item.agg, stringPool);
    }
  }
}

// Compute per-class initializer tables (attribute names + has-default flags)
// for every class in a module's codes. Consumed by the imported-class
// construction paths so argument counts and bare-attribute coverage are
// validated at compile time; derived from serialized state (symbols,
// constants, insts, classMethodNames), so cache-loaded modules get the same
// tables as freshly compiled ones.
static void ComputeImportedClassInits(const vm::StableVector<Code> &codes,
                                      std::unordered_map<std::string, compiler::ImportedClassInit> &out) {
  for (const auto &code : codes) {
    if (code.type != CodeClass) {
      continue;
    }
    compiler::ImportedClassInit init;
    for (size_t si = 0; si < code.symbols.size(); ++si) {
      const auto &sym = code.symbols[si];
      if (code.classMethodNames.count(sym) > 0) {
        continue;  // Methods are not initializer slots
      }
      // Member-access compilation registers non-attribute names (e.g. the
      // last segment of mod.CONST inside a class-body initializer) in the
      // class symbol pool as LoadAttr operands; they are not initializer
      // slots and must not enter the required-attribute table.
      if (code.classAttrNames.count(sym) == 0) {
        continue;
      }
      // Find this symbol's StoreLocal, if any; a DefineClass/DefineFunc right
      // before it marks a nested class / method slot rather than an attribute.
      bool hasStore = false;
      bool isSlotForCallable = false;
      for (size_t ii = 0; ii < code.insts.size(); ++ii) {
        if ((code.insts[ii].inst == Inst_StoreLocal || code.insts[ii].inst == Inst_StoreLocalFast) &&
            static_cast<size_t>(code.insts[ii].offset) == si) {
          hasStore = true;
          if (ii > 0 && (code.insts[ii - 1].inst == Inst_DefineClass || code.insts[ii - 1].inst == Inst_DefineFunc)) {
            isSlotForCallable = true;
          }
          break;
        }
      }
      if (isSlotForCallable) {
        continue;
      }
      bool hasConst = si < code.constants.size() && code.constants[si].type != End;
      init.attrNames.push_back(sym);
      init.hasDefault.push_back(hasConst || hasStore);
      init.isWeak.push_back(code.classWeakAttrNames.count(sym) > 0);
    }
    out[code.name] = std::move(init);
  }
}

// Plain-vector adapter for the cache-loaded module codes: delegates to the
// StableVector overload (the walk above) after converting the container.
static void ComputeImportedClassInits(const std::vector<Code> &codes,
                                      std::unordered_map<std::string, compiler::ImportedClassInit> &out) {
  vm::StableVector<Code> converted;
  for (const auto &c : codes) {
    converted.push_back(c);
  }
  ComputeImportedClassInits(converted, out);
}

bool Compiler::CompileImport(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Import) {
    return false;
  }

  // Get module name
  if (stmt->stmt.Import.moduleName == nullptr || stmt->stmt.Import.moduleName->type != ExprType_Name) {
    return false;
  }

  std::string moduleName = *stmt->stmt.Import.moduleName->expr.Name.identifier;
  const auto lineno = stmt->lineStart;

  // Extract namespace name (last segment after /, or moduleName if no path)
  std::string namespaceName = moduleName;
  size_t lastSlash = moduleName.find_last_of('/');
  if (lastSlash != std::string::npos) {
    namespaceName = moduleName.substr(lastSlash + 1);
  }

  const std::string *symbolName = nullptr;
  if (stmt->stmt.Import.symbolName != nullptr && stmt->stmt.Import.symbolName->type == ExprType_Name) {
    symbolName = stmt->stmt.Import.symbolName->expr.Name.identifier;
  }

  const std::string *alias = nullptr;
  if (stmt->stmt.Import.alias != nullptr && stmt->stmt.Import.alias->type == ExprType_Name) {
    alias = stmt->stmt.Import.alias->expr.Name.identifier;
  }

  ExprConstPtr initializerList = stmt->stmt.Import.initializerList;
  bool isSingleSymbolImport = (symbolName != nullptr);
  std::string bindName =
    isSingleSymbolImport ? ((alias != nullptr) ? *alias : *symbolName) : ((alias != nullptr) ? *alias : namespaceName);

  // Bind the namespace/symbol name to the FINAL module name for this import.
  // Every registration goes through this one helper so the maps can never
  // hold the raw import spelling ("../box") while lookups use the canonical
  // id ("__alc_parent_dir__/box") -- that mismatch is what broke cross-module
  // class and function resolution. Called once per import path, after the
  // module name has settled.
  auto bindImportName = [&](const std::string &finalModuleName) {
    importedNamespaceToModule_[bindName] = finalModuleName;
    if (!isSingleSymbolImport) {
      moduleAliasToName_[bindName] = finalModuleName;
    }
  };

  int importColLen = stmt->columnEnd - stmt->columnStart;
  if (importColLen < 1) {
    importColLen = 1;
  }

  auto emitImport = [&]() {
    // Emit module name string constant for ImportModule
    Constant moduleNameConst;
    moduleNameConst.type = ConstType_str;
    moduleNameConst.value.str = InternString(moduleName);
    ssize_t moduleNameConstIndex = static_cast<ssize_t>(CurrentCode().constants.size());
    CurrentCode().constants.emplace_back(moduleNameConst);

    // Push initializer pairs onto stack (before ImportModule instruction)
    size_t initializerPairCount = 0;
    if (initializerList != nullptr) {
      if (isSingleSymbolImport) {
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, stmt->columnStart, 1,
                                     "symbol import does not support module initializer");
      }
      if (initializerList->type == ExprType_List) {
        const auto &listExpr = initializerList->expr.List;
        for (size_t i = 0; i < listExpr.len; ++i) {
          ExprConstPtr elem = listExpr.values[i];
          if (elem == nullptr || elem->type != ExprType_Call || elem->expr.Call.function == nullptr ||
              elem->expr.Call.function->type != ExprType_Name) {
            frontend::RaiseFrontendFatal(parser_->filename(), lineno, stmt->columnStart, 1,
                                         "invalid module initializer");
          }
          const auto &varName = *elem->expr.Call.function->expr.Name.identifier;
          Constant nameConst;
          nameConst.type = ConstType_str;
          nameConst.value.str = InternString(varName);
          ssize_t constIndex = CurrentCode().constants.size();
          CurrentCode().constants.emplace_back(nameConst);
          InstCall loadName = {.inst = Inst_LoadConst,
                               .offset = constIndex,
                               .lineno = lineno,
                               .colStart = stmt->columnStart,
                               .colLen = importColLen};
          AddInstruction(loadName);
          CallExprHandler(elem->expr.Call.list);
          ++initializerPairCount;
        }
      }
    }

    // Fused ImportModule: offset packs (constIdx << 20) | pairCount. The
    // pair count owns the low 20 bits; a larger count would spill into the
    // module-name index, so the emitter rejects it at compile time.
    if (initializerPairCount >= (static_cast<size_t>(1) << 20)) {
      frontend::RaiseFrontendFatal(parser_->filename(), lineno, stmt->columnStart, importColLen,
                                   "module initializer element count exceeds the import encoding limit");
    }
    ssize_t packedOffset =
      (static_cast<ssize_t>(moduleNameConstIndex) << 20) | static_cast<ssize_t>(initializerPairCount);
    InstCall importModule = {.inst = Inst_ImportModule,
                             .offset = packedOffset,
                             .lineno = lineno,
                             .colStart = stmt->columnStart,
                             .colLen = importColLen};
    AddInstruction(importModule);

    if (isSingleSymbolImport) {
      ssize_t attrIndex = AddSymbol(*symbolName);
      InstCall loadAttr = {.inst = Inst_LoadAttr,
                           .offset = attrIndex,
                           .lineno = lineno,
                           .colStart = stmt->columnStart,
                           .colLen = importColLen};
      AddInstruction(loadAttr);
    }

    ssize_t bindIndex = FindSymbolIndex(bindName);
    if (bindIndex == -1) {
      bindIndex = AddSymbol(bindName);
      CurrentCode().localDeclNames.insert(bindName);
      NoteModuleFuncRebind(bindName);
    }
    InstCall store = {.inst = Inst_StoreLocal,
                      .offset = bindIndex,
                      .lineno = lineno,
                      .colStart = stmt->columnStart,
                      .colLen = importColLen};
    AddInstruction(store);
    // A module import whose bound name collides with an intrinsic (e.g.
    // 'import x/input' binding the name 'input') shadows the intrinsic for
    // the whole module, same as a module-level assignment would. Register the
    // slot so CompileName emits LoadLocal/LoadGlobal instead of LoadIntrin.
    if (CurrentCode().type == CodeModule && bindIndex >= 0 && bindIndex < intrinsicSize_) {
      moduleScopeShadowedIntrinsics_.insert(bindIndex);
    }
    // Function-scope import binding an intrinsic name (e.g. 'import
    // mod.Add as sum'): record the name so CompileCall skips the
    // intrinsic fast-path and loads the imported local instead.
    if (CurrentCode().type != CodeModule) {
      auto gidx = FindGlobalSymbolIndex(bindName);
      if (gidx != -1 && gidx < intrinsicSize_) {
        functionShadowedIntrinsics_.insert(bindName);
      }
    }
  };

  auto existingModuleIter = sharedModuleData_->infos.find(moduleName);
  if (existingModuleIter != sharedModuleData_->infos.end()) {
    // infos keys are canonical ids, so a hit here means the raw import
    // spelling already matches; bind under it before either early return.
    bindImportName(moduleName);
    if (existingModuleIter->second.isNative) {
      if (!isSingleSymbolImport) {
        nativeNamespaceImports_[bindName] = moduleName;
      }
      // Native module: re-emit LoadConst + ImportNativeModule + StoreLocal
      auto emitNativeImport = [&]() {
        Constant nameConst;
        nameConst.type = ConstType_str;
        nameConst.value.str = InternString(moduleName);
        ssize_t constIndex = static_cast<ssize_t>(CurrentCode().constants.size());
        CurrentCode().constants.emplace_back(nameConst);
        AddInstruction({.inst = Inst_LoadConst,
                        .offset = constIndex,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = importColLen});

        AddInstruction({.inst = Inst_ImportNativeModule,
                        .offset = 0,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = importColLen});

        // Symbol imports read the member off the pushed namespace object,
        // exactly like the source-module path: the alias binds the symbol
        // value itself, and an unknown member raises at the
        // import with the same AttributeError a source module produces.
        if (isSingleSymbolImport) {
          ssize_t attrIndex = AddSymbol(*symbolName);
          AddInstruction({.inst = Inst_LoadAttr,
                          .offset = attrIndex,
                          .lineno = lineno,
                          .colStart = stmt->columnStart,
                          .colLen = importColLen});
        }

        ssize_t bindIndex = FindSymbolIndex(bindName);
        if (bindIndex == -1) {
          bindIndex = AddSymbol(bindName);
          CurrentCode().localDeclNames.insert(bindName);
          NoteModuleFuncRebind(bindName);
        }
        AddInstruction({.inst = Inst_StoreLocal,
                        .offset = bindIndex,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = importColLen});
        if (CurrentCode().type == CodeModule && bindIndex >= 0 && bindIndex < intrinsicSize_) {
          moduleScopeShadowedIntrinsics_.insert(bindIndex);
        }
        if (CurrentCode().type != CodeModule) {
          auto gidx = FindGlobalSymbolIndex(bindName);
          if (gidx != -1 && gidx < intrinsicSize_) {
            functionShadowedIntrinsics_.insert(bindName);
          }
        }
      };
      emitNativeImport();
      LOG_D << "Native module '" << moduleName << "' re-imported (cached at VM level)";
      return true;
    }
    emitImport();
    // Register class alias for imported class symbol
    if (symbolName != nullptr) {
      auto infoIter = sharedModuleData_->infos.find(moduleName);
      if (infoIter != sharedModuleData_->infos.end() && infoIter->second.classNames.count(*symbolName) > 0) {
        aliasToClass_[bindName] = *symbolName;
        aliasToClassModule_[bindName] = moduleName;
        importedClassInits_[bindName] = infoIter->second.classInits[*symbolName];
      }
    }
    LOG_D << "Module '" << moduleName << "' imported from existing module code";
    return true;
  }

  std::string moduleFile = moduleLoader_->FindModuleFile(moduleName, filename_);
  if (moduleFile.empty()) {
    LOG_E << "Module '" << moduleName << "' not found";
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, stmt->columnStart, 1,
                                 "module '" + moduleName + "' not found");
  }

  // Normalize the path for dedup (resolves ../../ relative segments)
  std::string canonicalFile = std::filesystem::weakly_canonical(moduleFile).string();

  // Dedup by canonical file path: check if same .al file was already imported under a different name.
  // The moduleFilePathToName_ map stores canonical-module-name (relative to entryDir, without .al suffix)
  // so that all imports of the same physical file produce the same canonical module name.
  // When dedup triggers, moduleName is overridden with the stored canonical name,
  // ensuring Inst_ImportModule emits a consistent name for VM deduplication.
  {
    auto dedupIter = moduleFilePathToName_->find(canonicalFile);
    if (dedupIter != moduleFilePathToName_->end() && dedupIter->second != moduleName) {
      LOG_D << "Module '" << moduleName << "' reuses '" << dedupIter->second << "' (compiler file-path dedup)";
      moduleName = dedupIter->second;
      bindImportName(moduleName);
      emitImport();
      // Register class alias for imported class symbol. Without this, a
      // single-symbol class import whose module was already compiled under a
      // different relative path spelling loses the class binding, and bare
      // calls to the alias fall through to same-name methods (the
      // name-resolution priority requires a known class name to outrank methods).
      if (symbolName != nullptr) {
        auto infoIter = sharedModuleData_->infos.find(moduleName);
        if (infoIter != sharedModuleData_->infos.end() && infoIter->second.classNames.count(*symbolName) > 0) {
          aliasToClass_[bindName] = *symbolName;
          aliasToClassModule_[bindName] = moduleName;
          importedClassInits_[bindName] = infoIter->second.classInits[*symbolName];
        }
      }
      return true;
    }
  }

  // Compute canonical module name for .al source modules only.
  // For native shared libraries and pre-compiled .alc modules, keep the
  // original moduleName (they are resolved by name at runtime, not by file
  // path). Any platform's shared-library extension counts as native: module
  // trees and fixtures may carry a foreign platform's extension.
  // The canonical name is the entry-anchored, entry-relative path (with ".."
  // segments encoded via "__alc_parent_dir__"), see CanonicalModuleId. This
  // gives every physical module a unique id regardless of the import spelling,
  // and matches the cache path (ModuleCacheFilePath) used at runtime.
  bool isNativeModule = ModuleLoader::HasNativeLibExt(moduleFile);
  bool isAlcModule = moduleFile.size() >= 4 && moduleFile.substr(moduleFile.size() - 4) == ".alc";

  if (!isNativeModule && !isAlcModule) {
    std::string canonicalModName = CanonicalModuleId(canonicalFile, rootEntryDirectory_);
    if (canonicalModName.empty()) {
      canonicalModName = moduleName;
    }
    (*moduleFilePathToName_)[canonicalFile] = canonicalModName;
    moduleName = canonicalModName;
  } else {
    (*moduleFilePathToName_)[canonicalFile] = moduleName;
  }

  // The module name has settled (canonical id for source modules, raw name
  // for native/.alc modules resolved by name); bind the namespace/symbol
  // name to it. Single registration point for freshly compiled modules.
  bindImportName(moduleName);

  // Check if this is a native .so module (isNativeModule/isAlcModule already computed above)
  if (isNativeModule) {
    if (!isSingleSymbolImport) {
      nativeNamespaceImports_[bindName] = moduleName;
    }
    // Native module: emit LoadConst(moduleName) + ImportNativeModule(pairCount)
    // No bytecode compilation needed
    auto emitNativeImport = [&]() {
      // Load module name as string constant
      Constant nameConst;
      nameConst.type = ConstType_str;
      nameConst.value.str = InternString(moduleName);
      ssize_t constIndex = static_cast<ssize_t>(CurrentCode().constants.size());
      CurrentCode().constants.emplace_back(nameConst);
      AddInstruction({.inst = Inst_LoadConst,
                      .offset = constIndex,
                      .lineno = lineno,
                      .colStart = stmt->columnStart,
                      .colLen = importColLen});

      // Push initializer name/value pairs
      size_t initializerPairCount = 0;
      if (initializerList != nullptr) {
        if (initializerList->type == ExprType_List) {
          initializerPairCount = initializerList->expr.List.len;
          for (size_t i = 0; i < initializerPairCount; ++i) {
            ExprConstPtr pairExpr = initializerList->expr.List.values[i];
            if (pairExpr != nullptr && pairExpr->type == ExprType_Call) {
              CallExprHandler(pairExpr->expr.Call.function);
              CallExprHandler(pairExpr->expr.Call.list);
            }
          }
        } else {
          initializerPairCount = 1;
          if (initializerList->type == ExprType_Call) {
            CallExprHandler(initializerList->expr.Call.function);
            CallExprHandler(initializerList->expr.Call.list);
          }
        }
      }

      // Import native module
      AddInstruction({.inst = Inst_ImportNativeModule,
                      .offset = static_cast<ssize_t>(initializerPairCount),
                      .lineno = lineno,
                      .colStart = stmt->columnStart,
                      .colLen = importColLen});

      // Symbol imports read the member off the pushed namespace object,
      // exactly like the source-module path: the alias binds the symbol
      // value itself, and an unknown member raises at the
      // import with the same AttributeError a source module produces.
      if (isSingleSymbolImport) {
        ssize_t attrIndex = AddSymbol(*symbolName);
        AddInstruction({.inst = Inst_LoadAttr,
                        .offset = attrIndex,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = importColLen});
      }

      // Store result with bindName
      ssize_t bindIndex = FindSymbolIndex(bindName);
      if (bindIndex == -1) {
        bindIndex = AddSymbol(bindName);
        CurrentCode().localDeclNames.insert(bindName);
        NoteModuleFuncRebind(bindName);
      }
      InstCall store = {.inst = Inst_StoreLocal,
                        .offset = bindIndex,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = importColLen};
      AddInstruction(store);
    };

    // Cache module info
    ModuleInfo info;
    info.isNative = true;
    info.nativePath = moduleFile;
    sharedModuleData_->infos[moduleName] = info;

    emitNativeImport();
    LOG_D << "Native module '" << moduleName << "' import emitted";
    return true;
  }

  // Handle .alc stdlib modules: emit ImportModule without source compilation
  // The VM will dynamically load the .alc at runtime
  if (isAlcModule) {
    LOG_D << "Detected .alc module: " << moduleFile;
    // A sourceless .alc may still carry full compiled codes: cross-module
    // inheritance against this module needs the parent's class codes (the
    // inherited-attribute merge reads the parent's symbols from
    // sharedModuleData_->codes), and module-qualified resolution needs the
    // class names. Load the cache; fall back to the minimal info when the
    // file is not a readable module cache.
    std::vector<Code> cachedCodes;
    CachedHeader cachedHeader;
    bool cacheLoaded = false;
    if (bytecodeCache_ != nullptr) {
      std::vector<CachedDiagnostic> moduleDiagnostics;
      cacheLoaded = bytecodeCache_->Load(moduleFile, cachedCodes, cachedHeader, &moduleDiagnostics);
    }
    if (cacheLoaded) {
      // Adopt this module's closure from its loaded header: importers of
      // this module assemble their transitive fingerprints from it (same
      // discipline as the source-cache path below).
      {
        std::vector<compiler::DepFingerprintEntry> closure;
        closure.reserve(1 + cachedHeader.headerDependencyNames.size());
        compiler::DepFingerprintEntry self;
        self.name = moduleName;
        self.path = RecordedDepPath(moduleFile, rootEntryDirectory_);
        self.hash = cachedHeader.contentHash;
        closure.push_back(std::move(self));
        for (size_t di = 0; di < cachedHeader.headerDependencyNames.size(); ++di) {
          compiler::DepFingerprintEntry entry;
          entry.name = cachedHeader.headerDependencyNames[di];
          entry.path = cachedHeader.headerDependencyPaths[di];
          entry.hash = cachedHeader.headerDependencyHashes[di];
          closure.push_back(std::move(entry));
        }
        (*sharedModuleData_).moduleClosureEntries[moduleName] = std::move(closure);
      }
      ModuleInfo info;
      info.isAlc = true;
      info.isNative = false;
      info.nativePath = moduleFile;
      const auto &cachedTopCode = cachedCodes[0];
      for (size_t si = 0; si < cachedTopCode.symbols.size(); ++si) {
        info.varNames.emplace_back(cachedTopCode.symbols[si]);
        info.varPrivate.emplace_back(si < cachedTopCode.symbolPrivate.size() ? cachedTopCode.symbolPrivate[si] : false);
      }
      for (size_t ci = 1; ci < cachedCodes.size(); ++ci) {
        if (cachedCodes[ci].type == CodeClass) {
          info.classNames.insert(cachedCodes[ci].name);
        }
      }
      ComputeImportedClassInits(cachedCodes, info.classInits);
      sharedModuleData_->infos[moduleName] = info;
      // Store module codes for PreLoadModules (avoids runtime re-compilation)
      sharedModuleData_->codes[moduleName] = cachedCodes;
      // Stabilize string pointers (BytecodeCache's stablePool_ is local to
      // cache-load scope)
      StabilizeModuleCodes(sharedModuleData_->codes[moduleName]);
      emitImport();
      // Register class alias for imported class symbol
      if (symbolName != nullptr) {
        auto infoIter = sharedModuleData_->infos.find(moduleName);
        if (infoIter != sharedModuleData_->infos.end() && infoIter->second.classNames.count(*symbolName) > 0) {
          aliasToClass_[bindName] = *symbolName;
          aliasToClassModule_[bindName] = moduleName;
          importedClassInits_[bindName] = infoIter->second.classInits[*symbolName];
        }
      }
      LOG_D << "Pre-compiled .alc module '" << moduleName << "' import emitted (codes registered)";
      return true;
    }
    // Store module info (minimal -- no exported symbols known at compile time)
    {
      ModuleInfo info;
      info.isAlc = true;
      info.isNative = false;
      info.nativePath = moduleFile;
      sharedModuleData_->infos[moduleName] = info;
    }

    emitImport();
    LOG_D << "Pre-compiled .alc module '" << moduleName << "' import emitted";
    return true;
  }

  // Check for circular import: if module is already being compiled, report error with full chain
  if (compilingModules_.find(moduleName) != compilingModules_.end()) {
    // Build circular import chain message
    std::stringstream chainMsg;
    chainMsg << "circular import detected:\n";
    chainMsg << "  Import chain: ";
    for (size_t i = 0; i < compilingModulePath_.size(); ++i) {
      chainMsg << compilingModulePath_[i];
      if (i < compilingModulePath_.size() - 1) {
        chainMsg << " -> ";
      }
    }
    chainMsg << " -> " << moduleName << " (circular)\n";
    chainMsg << "  Module '" << moduleName << "' is already being compiled, creating a circular dependency.";

    LOG_E << "Circular import detected: module '" << moduleName << "' creates circular dependency";
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, stmt->columnStart, 1, chainMsg.str());
  }

  LOG_D << "Loading module: " << moduleName << " from " << moduleFile;

  // Check bytecode cache before compiling
  std::vector<Code> cachedCodes;
  CachedHeader cachedHeader;
  bool useCache = false;

  if (bytecodeCache_ != nullptr) {
    std::string cachePath = bytecodeCache_->GetCachePath(moduleName, moduleFile, rootEntryDirectory_);
    if (bytecodeCache_->IsValid(cachePath, moduleFile, false, rootEntryDirectory_)) {
      std::vector<CachedDiagnostic> moduleDiagnostics;
      if (bytecodeCache_->Load(cachePath, cachedCodes, cachedHeader, &moduleDiagnostics)) {
        useCache = true;
        // Adopt this module's closure from its loaded header: the self entry
        // (recorded path + content hash) plus the dependency closure it was
        // compiled against. Importers of this module assemble their own
        // transitive fingerprints from these records. The stored hashes just
        // passed validation, so adopting them verbatim is sound.
        {
          std::vector<compiler::DepFingerprintEntry> closure;
          closure.reserve(1 + cachedHeader.headerDependencyNames.size());
          compiler::DepFingerprintEntry self;
          self.name = moduleName;
          self.path = RecordedDepPath(moduleFile, rootEntryDirectory_);
          self.hash = cachedHeader.contentHash;
          closure.push_back(std::move(self));
          for (size_t di = 0; di < cachedHeader.headerDependencyNames.size(); ++di) {
            compiler::DepFingerprintEntry entry;
            entry.name = cachedHeader.headerDependencyNames[di];
            entry.path = cachedHeader.headerDependencyPaths[di];
            entry.hash = cachedHeader.headerDependencyHashes[di];
            closure.push_back(std::move(entry));
          }
          (*sharedModuleData_).moduleClosureEntries[moduleName] = std::move(closure);
        }
        // Replay the module's stored compile diagnostics: a cache hit must
        // print the same warnings a fresh module compile would.
        if (std::filesystem::exists(moduleFile)) {
          for (const auto &diag : moduleDiagnostics) {
            ReportWarning(diag.filename, static_cast<int>(diag.line), static_cast<int>(diag.col),
                          static_cast<int>(diag.colLen), diag.message);
          }
        }
        LOG_D << "Loaded module '" << moduleName << "' from bytecode cache: " << cachePath;
      }
    }
  }

  if (!useCache) {
    // Mark module as being compiled (for circular import detection). RAII:
    // a failed module compile (syntax error) used to leave the name in the
    // process-level set forever, so the next import reported "circular
    // import detected" instead of the real error.
    compilingModules_.insert(moduleName);
    compilingModulePath_.push_back(moduleName);
    struct CompilingModuleGuard {
      std::set<std::string> &set;
      std::vector<std::string> &path;
      const std::string &name;
      ~CompilingModuleGuard() {
        set.erase(name);
        if (!path.empty()) {
          path.pop_back();
        }
      }
    } compilingModuleGuard{compilingModules_, compilingModulePath_, moduleName};

    // Compile the imported module independently.
    // Module codes stay independent -- not merged into main program codes_.
    // VM will load module codes dynamically at runtime via ImportModule.
    // Use canonicalFile (already normalized) so code.name and code.sourceFile
    // are canonical paths, avoiding "module not found" errors from unresolved
    // relative segments (e.g., "tests/../agent/events.al").
    Compiler moduleCompiler(canonicalFile, false, false, true, true);
    moduleCompiler.currentModuleName_ = moduleName;
    moduleCompiler.moduleFilePathToName_ = moduleFilePathToName_;
    moduleCompiler.sharedModuleData_ = sharedModuleData_;
    moduleCompiler.rootEntryDirectory_ = rootEntryDirectory_;
    if (!rootEntryDirectory_.empty()) {
      moduleCompiler.AddModuleImportPath(rootEntryDirectory_);
    }
    moduleCompiler.Compile();

    // Store module info with private flags from module's top-level code symbols
    {
      ModuleInfo info;
      const auto &moduleTopCode = moduleCompiler.codes()[0];
      for (size_t si = 0; si < moduleTopCode.symbols.size(); ++si) {
        info.varNames.emplace_back(moduleTopCode.symbols[si]);
        info.varPrivate.emplace_back(si < moduleTopCode.symbolPrivate.size() ? moduleTopCode.symbolPrivate[si] : false);
      }
      // Extract class names from compiled module codes
      for (size_t ci = 1; ci < moduleCompiler.codes().size(); ++ci) {
        if (moduleCompiler.codes()[ci].type == CodeClass) {
          info.classNames.insert(moduleCompiler.codes()[ci].name);
        }
      }
      // Extract top-level function names so module-qualified calls from other
      // units (mod.func(..)) resolve at compile time (LoadAttr + DoCall)
      // instead of runtime method dispatch. Bytecode-cached modules skip this
      // extraction and keep using the method-dispatch path.
      for (const auto &fn : moduleCompiler.funcNameToCodeIndex_) {
        info.funcNames.insert(fn.first);
      }
      ComputeImportedClassInits(moduleCompiler.codes(), info.classInits);
      sharedModuleData_->infos[moduleName] = info;
    }

    // Remove from compiling set after compilation completes

    // Store module codes for PreLoadModules (avoids runtime re-compilation)
    // Stabilize string pointers into each Code's stringPool before storing
    // (moduleCompiler is a local -- its pool dies after this scope)
    auto &codes = sharedModuleData_->codes[moduleName];
    codes = std::vector<Code>(moduleCompiler.codes().begin(), moduleCompiler.codes().end());
    StabilizeModuleCodes(codes);

    // Save module's own codes to .alc cache (module-local indices, no sub-imports)
    if (bytecodeCache_ != nullptr && !moduleCompiler.codes().empty()) {
      std::string cachePath = bytecodeCache_->GetCachePath(moduleName, moduleFile, rootEntryDirectory_);
      const std::vector<Code> codesSnapshot(moduleCompiler.codes().begin(), moduleCompiler.codes().end());
      CacheDepContext depContext;
      depContext.entryDir = rootEntryDirectory_;
      depContext.closureEntries = &moduleCompiler.moduleClosureEntries();
      std::vector<compiler::DepFingerprintEntry> selfAndClosure;
      bytecodeCache_->Save(cachePath, codesSnapshot, moduleName, moduleFile, moduleCompiler.warnings(), depContext,
                           &selfAndClosure);
      // Store this module's closure record: importers of this module
      // assemble their transitive fingerprints from it.
      if (!selfAndClosure.empty()) {
        (*sharedModuleData_).moduleClosureEntries[moduleName] = std::move(selfAndClosure);
      }
      LOG_D << "Saved module '" << moduleName << "' to bytecode cache: " << cachePath;
    }

    // Emit ImportModule -- VM will dynamically load this module at runtime
    emitImport();
    // Register class alias for imported class symbol
    if (symbolName != nullptr) {
      auto infoIter = sharedModuleData_->infos.find(moduleName);
      if (infoIter != sharedModuleData_->infos.end() && infoIter->second.classNames.count(*symbolName) > 0) {
        aliasToClass_[bindName] = *symbolName;
        aliasToClassModule_[bindName] = moduleName;
        importedClassInits_[bindName] = infoIter->second.classInits[*symbolName];
      }
    }

    LOG_D << "Module '" << moduleName << "' imported (non-cache path)";
    return true;
  }

  // Cache path: module codes loaded from .alc cache, not merged into main codes
  // Store module info
  {
    ModuleInfo info;
    const auto &cachedTopCode = cachedCodes[0];
    for (size_t si = 0; si < cachedTopCode.symbols.size(); ++si) {
      info.varNames.emplace_back(cachedTopCode.symbols[si]);
      info.varPrivate.emplace_back(si < cachedTopCode.symbolPrivate.size() ? cachedTopCode.symbolPrivate[si] : false);
    }
    for (size_t ci = 1; ci < cachedCodes.size(); ++ci) {
      if (cachedCodes[ci].type == CodeClass) {
        info.classNames.insert(cachedCodes[ci].name);
      }
    }
    ComputeImportedClassInits(cachedCodes, info.classInits);
    sharedModuleData_->infos[moduleName] = info;
  }
  // Store module codes for PreLoadModules (avoids runtime re-compilation)
  sharedModuleData_->codes[moduleName] = cachedCodes;
  // Stabilize string pointers (BytecodeCache's stablePool_ is local to cache-load scope)
  StabilizeModuleCodes(sharedModuleData_->codes[moduleName]);
  // Emit ImportModule -- VM will dynamically load this module at runtime
  emitImport();
  // Register class alias for imported class symbol
  if (symbolName != nullptr) {
    auto infoIter = sharedModuleData_->infos.find(moduleName);
    if (infoIter != sharedModuleData_->infos.end() && infoIter->second.classNames.count(*symbolName) > 0) {
      aliasToClass_[bindName] = *symbolName;
      aliasToClassModule_[bindName] = moduleName;
      importedClassInits_[bindName] = infoIter->second.classInits[*symbolName];
    }
  }
  LOG_D << "Module '" << moduleName << "' imported from cache";

  return true;
}

void Compiler::CollectModuleTopLevelNames(StmtConstPtr stmt) {
  if (stmt == nullptr) {
    return;
  }
  auto AddNameExpr = [this](ExprConstPtr nameExpr) {
    if (nameExpr != nullptr && nameExpr->type == ExprType_Name && nameExpr->expr.Name.identifier != nullptr) {
      moduleTopLevelNames_.insert(*nameExpr->expr.Name.identifier);
    }
  };
  switch (stmt->type) {
    case StmtType_Module: {
      for (size_t i = 0; i < stmt->stmt.Module.len; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.Module.body[i]);
      }
      break;
    }
    case StmtType_Assign: {
      AddNameExpr(stmt->stmt.Assign.target);
      break;
    }
    case StmtType_MultiAssign: {
      for (size_t i = 0; i < stmt->stmt.MultiAssign.targetsLen; ++i) {
        AddNameExpr(stmt->stmt.MultiAssign.targets[i]);
      }
      break;
    }
    case StmtType_AugAssign: {
      AddNameExpr(stmt->stmt.AugAssign.target);
      break;
    }
    case StmtType_TypeDecl: {
      AddNameExpr(stmt->stmt.TypeDecl.name);
      break;
    }
    case StmtType_Function: {
      AddNameExpr(stmt->stmt.Function.name);
      break;
    }
    case StmtType_Class: {
      AddNameExpr(stmt->stmt.Class.name);
      break;
    }
    case StmtType_Graph: {
      AddNameExpr(stmt->stmt.Graph.name);
      break;
    }
    case StmtType_Import: {
      // 'import a.b.c as x' binds x; 'import a.b.c' binds c; 'import a' binds a.
      if (stmt->stmt.Import.alias != nullptr) {
        AddNameExpr(stmt->stmt.Import.alias);
      } else if (stmt->stmt.Import.symbolName != nullptr) {
        AddNameExpr(stmt->stmt.Import.symbolName);
      } else {
        AddNameExpr(stmt->stmt.Import.moduleName);
      }
      break;
    }
    case StmtType_If: {
      for (size_t i = 0; i < stmt->stmt.If.ifLen; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.If.ifBody[i]);
      }
      for (size_t i = 0; i < stmt->stmt.If.elseLen; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.If.elseBody[i]);
      }
      break;
    }
    case StmtType_While: {
      for (size_t i = 0; i < stmt->stmt.While.len; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.While.body[i]);
      }
      break;
    }
    case StmtType_For: {
      AddNameExpr(stmt->stmt.For.element);
      for (size_t i = 0; i < stmt->stmt.For.len; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.For.body[i]);
      }
      break;
    }
    case StmtType_Try: {
      for (size_t i = 0; i < stmt->stmt.Try.tryLen; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.Try.tryBody[i]);
      }
      for (size_t c = 0; c < stmt->stmt.Try.catchCount; ++c) {
        AddNameExpr(stmt->stmt.Try.catchVars[c]);
        for (size_t i = 0; i < stmt->stmt.Try.catchBodyLens[c]; ++i) {
          CollectModuleTopLevelNames(stmt->stmt.Try.catchBodies[c][i]);
        }
      }
      for (size_t i = 0; i < stmt->stmt.Try.finallyLen; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.Try.finallyBody[i]);
      }
      break;
    }
    case StmtType_Block: {
      for (size_t i = 0; i < stmt->stmt.Block.len; ++i) {
        CollectModuleTopLevelNames(stmt->stmt.Block.body[i]);
      }
      break;
    }
    default:
      break;
  }
}

// Resolve extern global-creation candidates: a candidate whose name
// is bound by no module-level statement anywhere in the file was genuinely
// unknown at its store site -- the assignment silently created a module-level
// global. Warn so a typo'd extern name is not mistaken for a working write.
void Compiler::ReportExternGlobalWarnings() {
  for (const auto &candidate : externGlobalCandidates_) {
    if (moduleTopLevelNames_.count(candidate.name) == 0) {
      AddWarning(
        parser_->filename(), candidate.line, candidate.col, candidate.colLen,
        "extern '" + candidate.name + "' resolves to no outer variable; assignment creates a module-level global");
    }
  }
}

// Emit the store for an extern-declared name: resolve to the
// nearest enclosing function scope and store through an upvalue, otherwise
// store to the module scope -- creating the global symbol (and recording the
// creation candidate for the end-of-module warning) when it does not exist.
void Compiler::EmitExternStore(const std::string &name, int lineno, int colStart, int colLen) {
  size_t foundCodeIndex;
  int depth;
  auto symIndex = FindNearestEnclosingSymbol(name, foundCodeIndex, depth);

  if (symIndex != -1 && depth > 0) {
    // The target slot may be a const binding in the enclosing scope.
    if (IsSymbolConst(foundCodeIndex, symIndex)) {
      frontend::RaiseFrontendFatal(parser_->filename(), lineno, colStart, colLen,
                                   "cannot assign to constant '" + name + "'");
    }
    ssize_t upvalIndex = UpvalueIndexForName(name);
    PropagateFreeVar(name, depth, symIndex, foundCodeIndex, false);
    InstCall store = {
      .inst = Inst_StoreUpvalue, .offset = upvalIndex, .lineno = lineno, .colStart = colStart, .colLen = colLen};
    LOG_D << "extern store (parent scope): " << name << ", depth: " << depth << ", upval index: " << store.offset;
    AddInstruction(store);
    return;
  }
  if (symIndex == -1) {
    NoteExternGlobalCreation(name, lineno, colStart, colLen);
    AddGlobalSymbol(name);
  }
  auto globalIndex = FindGlobalSymbolIndex(name);
  // A module-level const binding rejects extern writes as well.
  if (IsSymbolConst(0, globalIndex)) {
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, colStart, colLen,
                                 "cannot assign to constant '" + name + "'");
  }
  if (funcNameToCodeIndex_.count(name) > 0) {
    moduleFuncRebindNames_.insert(name);
  }
  InstCall store = {
    .inst = Inst_StoreGlobal, .offset = globalIndex, .lineno = lineno, .colStart = colStart, .colLen = colLen};
  LOG_D << "extern store (global): " << name << ", index: " << store.offset;
  AddInstruction(store);
}

void Compiler::RegisterResidentClasses(std::vector<Code> classCodes) {
  static const char *const kResidentModule = "<resident>";
  ModuleInfo info;
  for (const auto &code : classCodes) {
    info.classNames.insert(code.name);
  }
  sharedModuleData_->infos[kResidentModule] = info;
  sharedModuleData_->codes[kResidentModule] = std::move(classCodes);
}

bool Compiler::CompileExtern(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Extern) {
    return false;
  }
  for (size_t i = 0; i < stmt->stmt.Extern.len; ++i) {
    ExprConstPtr nameExpr = stmt->stmt.Extern.names[i];
    if (nameExpr->type != ExprType_Name || nameExpr->expr.Name.identifier == nullptr) {
      frontend::RaiseFrontendFatal(parser_->filename(), stmt->lineStart, stmt->columnStart, 1,
                                   "'extern' requires a variable name.");
    }
    const std::string &name = *nameExpr->expr.Name.identifier;
    // A declaration following a local assignment of the same name does not
    // rebind: writes keep targeting the local and the outer variable stays
    // untouched. Warn so the ignored declaration is visible.
    if (CurrentCode().type == CodeFunction) {
      auto localIndex = FindSymbolIndex(name);
      if (localIndex != -1 && !IsOuterScopeSymbol(name)) {
        int nameColLen = nameExpr->columnEnd - nameExpr->columnStart;
        if (nameColLen < 1) {
          nameColLen = 1;
        }
        AddWarning(parser_->filename(), nameExpr->lineStart, nameExpr->columnStart, nameColLen,
                   "extern '" + name + "' declared after a local assignment; writes keep targeting the local");
      }
    }
    externDeclaredNames_.insert(name);
    LOG_D << "extern: " << name;
  }
  return true;
}

}  // namespace compiler
}  // namespace lang
