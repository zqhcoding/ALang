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

// CompileClass: inheritance, MRO, method tables, initializer synthesis,
// extracted verbatim from compiler.cc.

#include "compiler/compiler.h"
#include "compiler_internal.h"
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
#include <functional>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <filesystem>

#define TO_STR(s) #s
#define INSTRUCTION(I) TO_STR(I),

namespace lang {
namespace compiler {

// Record whether an inherited attribute will receive its default by the end of
// class compilation, judged from the parent's compiled code. A literal parent
// default lands as a constants patch, a non-literal one as an init segment or
// an inherited-init marker; both happen after method compilation, so the
// record gives in-flight-class construction (methods, nested classes building
// the enclosing class) its only visibility into that coverage. A bare
// attribute -- no default anywhere on the parent chain -- erases any stale
// record and keeps requiring an initializer value.
void Compiler::RecordInheritedAttrDefault(Code &childCode, const std::string &attrName, const Code &parentCode,
                                          size_t parentSymIdx) {
  if (parentSymIdx < parentCode.constants.size() && parentCode.constants[parentSymIdx].type != End) {
    Constant cons = parentCode.constants[parentSymIdx];
    if ((cons.type == ConstType_str || cons.type == ConstType_fstr || cons.type == ConstType_bytes) &&
        cons.value.str != nullptr) {
      // Re-intern into this code's pool: the source constant's pointer
      // references the parent code's string pool, which belongs to another
      // code object (possibly from a different module Compiler).
      cons.value.str = InternString(ConstantString(cons));
    }
    childCode.classInheritedAttrDefaults[attrName] = cons;
    return;
  }
  if (ClassInitStoresToSymbol(parentCode, static_cast<ssize_t>(parentSymIdx))) {
    static const std::string emptyStr = "";
    Constant placeholder;
    placeholder.type = End;
    placeholder.value.str = emptyStr.c_str();  // Valid pointer to stable empty string
    childCode.classInheritedAttrDefaults[attrName] = placeholder;
    return;
  }
  childCode.classInheritedAttrDefaults.erase(attrName);
}

bool Compiler::CompileClass(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Class) {
    return false;
  }
  const auto &classStmt = stmt->stmt.Class;

  // Class name
  ExprConstPtr name = classStmt.name;
  CHECK_IF_NULL(name);
  CHECK_IF_NULL(name->expr.Name.identifier);
  const auto className = *(name->expr.Name.identifier);
  const auto lineno = name->lineStart;
  // Semantic token record (analysis mode): a class definition name is a type.
  RecordToken(name->lineStart, name->columnStart, name->columnEnd, SemanticTokenKind::Type);

  // Determine if this is a nested class (inside another class code)
  bool isNestedClass = (CurrentCode().type == CodeClass);

  // Insert class name into symbol table
  // For nested classes: use parent class's symbol pool (lexical scope)
  // For top-level classes: use global symbol pool (module level)
  ssize_t classSymIndex = -1;
  if (isNestedClass) {
    // Nested class: register in parent class's symbol pool
    classSymIndex = FindSymbolIndex(className);
    if (classSymIndex == -1) {
      classSymIndex = AddSymbol(className);
    }
  } else {
    // Top-level class: register in global symbol table
    classSymIndex = FindGlobalSymbolIndex(className);
    if (classSymIndex == -1) {
      classSymIndex = AddGlobalSymbol(className);
    }
  }
  declaredClasses_.insert(className);  // Track class definition
  // Register the intrinsic shadow for the defined name: a class defined
  // with an intrinsic name (e.g. a container class named like a builtin)
  // must take over reads and calls too, not stay dead code behind the
  // builtin descriptor.
  if (isNestedClass) {
    functionShadowedIntrinsics_.insert(className);
  } else {
    auto classGlobalIdx = FindGlobalSymbolIndex(className);
    if (classGlobalIdx != -1 && classGlobalIdx < static_cast<ssize_t>(intrinsicSize_)) {
      moduleScopeShadowedIntrinsics_.insert(classGlobalIdx);
    }
  }
  LOG_D << "className: " << className << ", index: " << classSymIndex << ", nested: " << isNestedClass;

  // Create class code entry (stores method definitions)
  int nameColLen = name->columnEnd - name->columnStart;
  if (nameColLen < 1) {
    nameColLen = 1;
  }
  InstCall defineClass = {.inst = Inst_DefineClass,
                          .offset = static_cast<ssize_t>(codes().size()),
                          .lineno = lineno,
                          .colStart = name->columnStart,
                          .colLen = nameColLen};
  AddInstruction(defineClass);

  // Immediately store the class slot before processing methods
  // For nested classes: StoreLocal (to parent class scope)
  // For top-level classes: StoreGlobal (to module scope)
  if (isNestedClass) {
    InstCall storeClassEarly = {.inst = Inst_StoreLocal,
                                .offset = classSymIndex,
                                .lineno = lineno,
                                .colStart = name->columnStart,
                                .colLen = nameColLen};
    AddInstruction(storeClassEarly);
  } else {
    InstCall storeClassEarly = {.inst = Inst_StoreGlobal,
                                .offset = classSymIndex,
                                .lineno = lineno,
                                .colStart = name->columnStart,
                                .colLen = nameColLen};
    AddInstruction(storeClassEarly);
  }

  size_t classCodeIndex = codes_.size();  // Save the index before pushing
  Code classCode{.type = CodeClass, .name = className};
  classCode.sourceFile = filename_;

  // Handle inheritance: check base classes
  ExprConstPtr bases = classStmt.bases;

  // Store all base class names for multiple inheritance
  if (bases != nullptr && bases->type == ExprType_List && bases->expr.List.len > 0) {
    const auto &baseList = bases->expr.List;
    for (size_t i = 0; i < baseList.len; ++i) {
      ExprConstPtr baseExpr = baseList.values[i];
      if (baseExpr != nullptr && baseExpr->type == ExprType_Name) {
        classCode.baseClassNames.emplace_back(*baseExpr->expr.Name.identifier);
        LOG_D << "Child class '" << className << "' inherits from '" << *baseExpr->expr.Name.identifier << "'";
      }
    }
  }

  codeStack_.emplace(codes_.size());
  // The class's Code MUST be emplaced before the scope pushes / body compile:
  // the method loop's PushForwardLocalNames filter and CurrentCode() readers
  // require the element constructed (see the CompileFunction ordering note).
  codes_.emplace_back(std::move(classCode));
  outerScopeSymbolVec_.emplace_back();
  outerScopeSymbolIndex_.emplace_back();
  outerScopeSourceVec_.emplace_back();
  outerNamesReadStack_.emplace_back();
  forwardLocalNamesStack_.emplace_back();  // Class scope: assignments are attrs, not locals.
  classAttrRefs_.emplace_back();
  std::vector<ssize_t> savedLoopClears = std::move(pendingLoopClears_);
  pendingLoopClears_.clear();

  // Process class body - methods and attributes
  LOG_D << "class body len: " << classStmt.len;

  // Collect class attributes (assignment statements like x = 0)
  std::vector<std::pair<std::string, ExprConstPtr>> classAttrs;

  // Property (accessor) members: processed with the attribute pass (the
  // backing slot registers as a declared attribute); accessor bodies compile
  // as hidden methods after the regular method bodies.
  std::vector<StmtConstPtr> propertyMembers;
  // Names declared in this class body itself (attrs and properties), for the
  // same-body duplicate rejection (inherited re-declarations are overrides).
  std::unordered_set<std::string> bodyDeclaredAttrs;

  // Collect nested class names for later processing
  std::vector<std::string> nestedClassNames;

  // Handle inheritance: copy base class attributes and nested classes first
  // sameModuleAttrSource: attrName -> (parent class code index in codes_,
  // parent symbol index). Recorded for same-module inherited attributes whose
  // default is nullptr -- i.e. the parent itself inherited them cross-module
  // and their initializer lives as an instruction segment in the parent's
  // class bytecode (see the segment copy in the init-instruction emission).
  std::unordered_map<std::string, std::pair<size_t, size_t>> sameModuleAttrSource;
  if (bases != nullptr && bases->type == ExprType_List) {
    const auto &baseList = bases->expr.List;
    for (size_t i = 0; i < baseList.len; ++i) {
      ExprConstPtr baseExpr = baseList.values[i];
      if (baseExpr != nullptr && baseExpr->type == ExprType_Name) {
        const auto &baseName = *baseExpr->expr.Name.identifier;
        LOG_D << "Inheritance from: " << baseName;

        // Check if base class was already compiled
        auto baseInfoIt = classInfos_.find(baseName);
        if (baseInfoIt != classInfos_.end()) {
          const auto &baseInfo = baseInfoIt->second;

          // Native classes carry no compiler Code entry (classCodeIndex sentinel);
          // their ClassInfo has attrNames without attrDefaults, so the copy loops
          // below would index an empty vector. Inheritance from native classes is
          // unsupported -- reject with a guiding compile error.
          if (baseInfo.classCodeIndex == static_cast<size_t>(-1)) {
            frontend::RaiseFrontendFatal(
              parser_->filename(), lineno, name->columnStart, nameColLen,
              "class '" + className + "' cannot inherit native class '" + baseName + "' (not supported yet)");
          }

          // Copy base class attributes and defaults (symbol order preserved)
          for (size_t j = 0; j < baseInfo.attrNames.size(); ++j) {
            const auto &attrName = baseInfo.attrNames[j];
            const auto &attrDefault = baseInfo.attrDefaults[j];
            AddSymbolTo(classCodeIndex, attrName);
            classAttrs.emplace_back(attrName, attrDefault);
            // The weak modifier rides the attribute through inheritance: a
            // base's weak slot stays weak in the derived layout.
            if (codes_[baseInfo.classCodeIndex].classWeakAttrNames.count(attrName) > 0) {
              codes_[classCodeIndex].classWeakAttrNames.insert(attrName);
            }
            // Accessor halves ride the attribute the same way: a base
            // property stays an accessor in the derived layout (the hidden
            // methods arrive through the method-table merge below; a derived
            // re-declaration overrides).
            if (codes_[baseInfo.classCodeIndex].classGetterNames.count(attrName) > 0) {
              codes_[classCodeIndex].classGetterNames.insert(attrName);
            }
            if (codes_[baseInfo.classCodeIndex].classSetterNames.count(attrName) > 0) {
              codes_[classCodeIndex].classSetterNames.insert(attrName);
            }
            // A nullptr default here means the parent itself inherited the
            // attribute cross-module: its non-literal initializer lives as an
            // instruction segment in the parent's class bytecode (copied there
            // when the parent compiled). Record the source so the segment copy
            // below can carry it into this class too -- otherwise a same-module
            // grandchild of a cross-module base drops void/list defaults.
            if (attrDefault == nullptr) {
              auto parentSymIt = codes_[baseInfo.classCodeIndex].symbolIndex.find(attrName);
              if (parentSymIt != codes_[baseInfo.classCodeIndex].symbolIndex.end()) {
                sameModuleAttrSource[attrName] = {baseInfo.classCodeIndex, static_cast<size_t>(parentSymIt->second)};
                RecordInheritedAttrDefault(codes_[classCodeIndex], attrName, codes_[baseInfo.classCodeIndex],
                                           static_cast<size_t>(parentSymIt->second));
              } else {
                codes_[classCodeIndex].classInheritedAttrDefaults.erase(attrName);
              }
            } else {
              // A later base re-declares the attribute with its own default:
              // construction resolves through the AST default and no longer
              // depends on the inherited initializer record.
              codes_[classCodeIndex].classInheritedAttrDefaults.erase(attrName);
            }
            LOG_D << "Inherited attribute: " << attrName << " (with default: " << (attrDefault ? "yes" : "no") << ")";
          }

          // Copy base class nested class names to derived class symbol pool
          // This allows inherited methods to find nested classes via symbol lookup
          for (const auto &nestedName : baseInfo.nestedClassNames) {
            ssize_t existingIndex = FindStringPoolIndex(symbolPool(classCodeIndex), nestedName);
            if (existingIndex == -1) {
              AddSymbolTo(classCodeIndex, nestedName);
              declaredClasses_.insert(nestedName);        // Track nested class as known
              nestedClassNames.emplace_back(nestedName);  // Add to nested class list for ClassInfo
              LOG_D << "Inherited nested class: " << nestedName << " from " << baseName;
            }
          }

          // Propagate inherited method and attribute names from parent's code entry
          // so they are available during method body compilation (forward ref support).
          size_t parentCodeIdx = baseInfo.classCodeIndex;
          if (parentCodeIdx < codes_.size() && codes_[parentCodeIdx].type == CodeClass) {
            for (const auto &mn : codes_[parentCodeIdx].classMethodNames) {
              codes_[classCodeIndex].classMethodNames.insert(mn);
            }
            for (const auto &an : codes_[parentCodeIdx].classAttrNames) {
              codes_[classCodeIndex].classAttrNames.insert(an);
            }
            for (const auto &gn : codes_[parentCodeIdx].classGetterNames) {
              codes_[classCodeIndex].classGetterNames.insert(gn);
            }
            for (const auto &sn : codes_[parentCodeIdx].classSetterNames) {
              codes_[classCodeIndex].classSetterNames.insert(sn);
            }
          }
        }
      }
    }
  }

  // Handle cross-module base classes (defined in imported modules)
  std::vector<std::pair<std::string, size_t>> crossModuleBases;  // (moduleName, classCodeIndex)
  if (!codes_[classCodeIndex].baseClassNames.empty()) {
    for (const auto &baseName : codes_[classCodeIndex].baseClassNames) {
      if (classInfos_.count(baseName) > 0) {
        continue;
      }  // Already handled in same-module block above
      // The inheritance site names the base by its local binding, which may
      // be an import alias (import lib.Renamed as Base). Translate to the
      // defining class name before searching module class-name sets.
      std::string lookupName = baseName;
      auto aliasIter = aliasToClass_.find(baseName);
      if (aliasIter != aliasToClass_.end()) {
        lookupName = aliasIter->second;
      }
      for (auto &[modName, modCodes] : sharedModuleData_->codes) {
        auto modInfoIter = sharedModuleData_->infos.find(modName);
        if (modInfoIter == sharedModuleData_->infos.end()) {
          continue;
        }
        if (modInfoIter->second.classNames.count(lookupName) == 0) {
          continue;
        }
        for (size_t ci = 0; ci < modCodes.size(); ++ci) {
          if (modCodes[ci].type == CodeClass && modCodes[ci].name == lookupName) {
            crossModuleBases.emplace_back(modName, ci);
            codes_[classCodeIndex].crossModuleBaseClasses.emplace_back(modName, ci);
            LOG_D << "Cross-module inheritance: '" << className << "' inherits from '" << lookupName << "' in module '"
                  << modName << "' (code index " << ci << ")";
            break;
          }
        }
      }
    }
  }

  // Import attribute names from cross-module parents into child's symbol pool
  // crossModuleAttrSource: attrName -> (index into crossModuleBases, parent symbol index).
  // Recorded on first introduction so attribute initializers can be copied from
  // the parent's class code later (see the non-literal default emission below).
  std::unordered_map<std::string, std::pair<size_t, size_t>> crossModuleAttrSource;
  for (size_t cmbIdx = 0; cmbIdx < crossModuleBases.size(); ++cmbIdx) {
    const auto &cmb = crossModuleBases[cmbIdx];
    const auto &modCodes = sharedModuleData_->codes[cmb.first];
    const auto &parentCode = modCodes[cmb.second];
    const auto &parentClassName = parentCode.name;
    // Inherited method names join the child's method-name set: hasattr and
    // method dispatch share this table. The cross-module path only imported
    // attributes, so reflection never saw inherited methods and entry-script
    // subclasses could not dispatch them at all (same-module inheritance
    // merges both sides and works).
    for (const auto &mn : parentCode.classMethodNames) {
      codes_[classCodeIndex].classMethodNames.insert(mn);
    }
    for (size_t si = 0; si < parentCode.symbols.size(); ++si) {
      const auto &sym = parentCode.symbols[si];
      if (parentCode.classMethodNames.count(sym) > 0) {
        continue;
      }  // Skip methods
      // Skip if already in child's symbol pool
      if (FindStringPoolIndex(symbolPool(classCodeIndex), sym) != -1) {
        continue;
      }
      AddSymbolTo(classCodeIndex, sym);
      classAttrs.emplace_back(sym, nullptr);
      codes_[classCodeIndex].classAttrNames.insert(sym);
      // The weak modifier rides the attribute through cross-module
      // inheritance: the parent Code's weak set travels with the symbol.
      if (parentCode.classWeakAttrNames.count(sym) > 0) {
        codes_[classCodeIndex].classWeakAttrNames.insert(sym);
      }
      if (parentCode.classGetterNames.count(sym) > 0) {
        codes_[classCodeIndex].classGetterNames.insert(sym);
      }
      if (parentCode.classSetterNames.count(sym) > 0) {
        codes_[classCodeIndex].classSetterNames.insert(sym);
      }
      crossModuleAttrSource[sym] = {cmbIdx, si};
      RecordInheritedAttrDefault(codes_[classCodeIndex], sym, parentCode, si);
      LOG_D << "Cross-module inherited attribute: " << sym << " from " << cmb.first << "." << parentClassName;
    }
  }

  // First pass: identify nested classes (don't compile yet)
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child != nullptr && child->type == StmtType_Class) {
      const auto &nestedStmt = child->stmt.Class;
      nestedClassNames.emplace_back(*(nestedStmt.name->expr.Name.identifier));
    }
  }

  // Second pass: add attributes to symbols first (so initializer args match attribute order).
  // This runs BEFORE nested classes and methods compile so that the class's attribute
  // table (classAttrs) is complete when member methods -- including nested-class
  // methods constructing the enclosing class -- resolve Class(...) initializers.
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child == nullptr) {
      continue;
    }
    LOG_D << "class body[" << i << "]: " << ToString(child);

    // Skip nested classes (compiled in the third pass below)
    if (child->type == StmtType_Class) {
      continue;
    }

    // Attributes are Assignment statements (x = 0) or ExprStmt (x for no default)
    // Class attributes: collect into symbols and constants, no execution instructions
    // Important: constants[i] must correspond to symbols[i] (use empty placeholder for no default)
    // IMPORTANT: Use classCodeIndex directly to ensure symbols are added to class code, not module code
    if (child->type == StmtType_Assign) {
      const auto &assignStmt = child->stmt.Assign;
      if (assignStmt.target->type == ExprType_Name) {
        const auto &attrName = *assignStmt.target->expr.Name.identifier;
        (void)bodyDeclaredAttrs.insert(attrName);

        // Member annotation contract - the same compile-time validation
        // locals get: the declared type must accept the initializer's
        // inferred type. Without it a tensor-declared member silently bound
        // a plain string (the constant never converts, and the script side
        // never sees an error - the null-tensor placeholder face).
        if (assignStmt.typeName != nullptr) {
          TypeAnnotation ann;
          bool baseLegal = true;
          std::string guide, badName;
          ConstType vt = ResolveTypeAnnotation(assignStmt.typeName, ann, baseLegal, guide, badName);
          RecordTypeExpr(assignStmt.typeName);
          if (!baseLegal) {
            frontend::RaiseFrontendFatal(parser_->filename(), assignStmt.typeName->lineStart,
                                         assignStmt.typeName->columnStart, 1, AnnotationNameError(badName, guide));
          }
          if (vt != End) {
            ValidateTypeAnnotation(attrName, 0, assignStmt.value, ann);
          }
        }

        // Add attribute name to symbols (use classCodeIndex directly)
        AddSymbolTo(classCodeIndex, attrName);

        // Add to classAttrs for tracking
        classAttrs.emplace_back(attrName, assignStmt.value);
        codes_[classCodeIndex].classAttrNames.insert(attrName);

        // Add constant placeholder (empty if no default, actual value if has default)
        if (assignStmt.value != nullptr) {
          // Compile default value to constant later
          LOG_D << "Class attribute: " << attrName << " with default value";
        } else {
          LOG_D << "Class attribute: " << attrName << " (no default, assign stmt)";
        }
      }
    } else if (child->type == StmtType_Property) {
      const auto &propStmt = child->stmt.Property;
      const auto &attrName = *propStmt.name->expr.Name.identifier;
      // A property declares its backing slot through the normal attribute
      // machinery (flat slot, constructor binding); the accessors compile as
      // hidden methods. The property name itself must not be declared twice
      // inside this class body (an inherited attribute may be re-declared as
      // an accessor -- that is an override, handled by fillInfoAttrs).
      // A weak slot with the same name declared earlier in this body is the
      // mutual-exclusion clash (the post-pass below catches the reverse
      // order; here the duplicate rejection would fire first and name the
      // wrong rule). The duplicate rejection covers every other
      // re-declaration.
      if (codes_[classCodeIndex].classWeakAttrNames.count(attrName) > 0) {
        frontend::RaiseFrontendFatal(parser_->filename(), propStmt.name->lineStart, propStmt.name->columnStart, 1,
                                     "the weak modifier and the property accessor for '" + attrName +
                                       "' are mutually exclusive in class '" + className + "'");
      }
      if (!bodyDeclaredAttrs.insert(attrName).second) {
        frontend::RaiseFrontendFatal(
          parser_->filename(), propStmt.name->lineStart, propStmt.name->columnStart, 1,
          "duplicate attribute '" + attrName + "': the name is already declared in class '" + className + "'");
      }
      AddSymbolTo(classCodeIndex, attrName);
      classAttrs.emplace_back(attrName, propStmt.initializer);
      codes_[classCodeIndex].classAttrNames.insert(attrName);
      if (propStmt.getLen > 0) {
        codes_[classCodeIndex].classGetterNames.insert(attrName);
      }
      if (propStmt.setLen > 0) {
        codes_[classCodeIndex].classSetterNames.insert(attrName);
      }
      (void)propertyMembers.emplace_back(child);
      LOG_D << "Class property: " << attrName << (propStmt.getLen > 0 ? " get" : "")
            << (propStmt.setLen > 0 ? " set" : "")
            << (propStmt.initializer != nullptr ? " with default value" : " (no default)");
    } else if (child->type == StmtType_Expr) {
      // Attribute without default value: just a name (e.g., "email"), or a
      // `weak name` declaration (the parser wraps the name in a Weak unary
      // marker; the weak slot takes no initializer and defaults to void).
      const auto &exprStmt = child->stmt.Expr;
      bool isWeak = false;
      if (exprStmt.value != nullptr && exprStmt.value->type == ExprType_Unary &&
          exprStmt.value->expr.Unary.op == OpId_Weak && exprStmt.value->expr.Unary.operand != nullptr &&
          exprStmt.value->expr.Unary.operand->type == ExprType_Name) {
        isWeak = true;
      }
      if (exprStmt.value != nullptr && (exprStmt.value->type == ExprType_Name ||
                                        (isWeak && exprStmt.value->expr.Unary.operand->type == ExprType_Name))) {
        const auto &attrName =
          isWeak ? *exprStmt.value->expr.Unary.operand->expr.Name.identifier : *exprStmt.value->expr.Name.identifier;
        (void)bodyDeclaredAttrs.insert(attrName);

        // Add attribute name to symbols (use classCodeIndex directly)
        AddSymbolTo(classCodeIndex, attrName);

        // No default value
        classAttrs.emplace_back(attrName, nullptr);
        codes_[classCodeIndex].classAttrNames.insert(attrName);
        if (isWeak) {
          codes_[classCodeIndex].classWeakAttrNames.insert(attrName);
        }
        LOG_D << "Class attribute: " << attrName << " (no default, expr stmt)";
      }
    }

    // (Methods are handled in separate passes below)
  }

  // Accessor post-validation: the weak modifier and property accessors are
  // mutually exclusive (a weak slot has no user-code interception point, and
  // an accessor slot must not silently drop the weak contract), and the
  // reserved accessor implementation names must not double as declared
  // attributes.
  {
    const auto &ownGetters = codes_[classCodeIndex].classGetterNames;
    const auto &ownSetters = codes_[classCodeIndex].classSetterNames;
    for (const auto &wn : codes_[classCodeIndex].classWeakAttrNames) {
      if (ownGetters.count(wn) > 0 || ownSetters.count(wn) > 0) {
        frontend::RaiseFrontendFatal(parser_->filename(), 0, 0, 1,
                                     "the weak modifier and the property accessor for '" + wn +
                                       "' are mutually exclusive in class '" + className + "'");
      }
    }
    for (const auto &an : codes_[classCodeIndex].classAttrNames) {
      bool isReservedGet = an.rfind("__get_", 0) == 0 && ownGetters.count(an.substr(6)) > 0;
      bool isReservedSet = an.rfind("__set_", 0) == 0 && ownSetters.count(an.substr(6)) > 0;
      if (isReservedGet || isReservedSet) {
        frontend::RaiseFrontendFatal(parser_->filename(), 0, 0, 1,
                                     "attribute '" + an + "' conflicts with the accessor implementation of property '" +
                                       an.substr(6) + "' in class '" + className + "'");
      }
    }
  }

  // Register a preliminary ClassInfo before nested classes and method bodies
  // compile. CompileCall's initializer paths read classInfos_ for the attribute
  // table; without this entry the in-flight class resolves to an empty ClassInfo
  // and self-construction (the construction-priority rules) fails with misleading
  // "too many arguments ... (max: 0)" / "symbol ... not found" errors. Attribute
  // defaults reference AST literals, and the sequential-initializer path falls
  // back to compiling them when class constants are not built yet. The full
  // registration at the end of this function overwrites this entry with the
  // same data.
  ClassInfo preliminaryInfo;
  // Fill the attribute table in declaration order. An attribute re-declared in
  // the same class body (typically an override of an inherited one) keeps its
  // first binding position but takes the latest declared initializer, so
  // duplicate entries never shift positional binding or keyword-argument
  // mapping (attrNames also backs Code::argNames for the runtime kw-arg path).
  std::unordered_map<std::string, size_t> infoAttrIndex;
  auto fillInfoAttrs = [&classAttrs, &infoAttrIndex](ClassInfo &dst) {
    dst.attrNames.clear();
    dst.attrDefaults.clear();
    dst.attrPrivate.clear();
    infoAttrIndex.clear();
    for (const auto &attr : classAttrs) {
      auto iter = infoAttrIndex.find(attr.first);
      if (iter != infoAttrIndex.end()) {
        dst.attrDefaults[iter->second] = attr.second;
        dst.attrPrivate[iter->second] = !attr.first.empty() && attr.first[0] == '_';
        continue;
      }
      infoAttrIndex[attr.first] = dst.attrNames.size();
      dst.attrNames.emplace_back(attr.first);
      dst.attrDefaults.emplace_back(attr.second);
      dst.attrPrivate.emplace_back(!attr.first.empty() && attr.first[0] == '_');
    }
  };
  fillInfoAttrs(preliminaryInfo);
  preliminaryInfo.baseClassNames = codes_[classCodeIndex].baseClassNames;
  preliminaryInfo.nestedClassNames = nestedClassNames;
  preliminaryInfo.classCodeIndex = classCodeIndex;
  classInfos_[className] = preliminaryInfo;

  // Pre-register nested class names to parent class symbol pool
  // This allows methods to find nested classes in scope chain
  for (const auto &nestedName : nestedClassNames) {
    ssize_t nestedSymIndex = FindStringPoolIndex(symbolPool(classCodeIndex), nestedName);
    if (nestedSymIndex == -1) {
      AddSymbolTo(classCodeIndex, nestedName);
      declaredClasses_.insert(nestedName);  // Track nested class definition
      LOG_D << "Pre-register nested class: " << nestedName << " in parent class symbols";
    }
  }

  // Third pass: compile nested classes BEFORE methods
  // This ensures nested class slots are stored before method closure is captured
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child != nullptr && child->type == StmtType_Class) {
      // Compile nested class within parent class code (lexical scope)
      // This generates Inst_DefineClass + Inst_StoreLocal
      CompileClass(child);
    }
  }

  // Pre-create method CodeFunction entries for forward reference support.
  // This ensures all method code entries exist in codes_ before any method
  // body is compiled, so forward references (A1 -> A2 where A2 is defined later) work.
  std::unordered_map<std::string, size_t> methodCodeMap;
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child != nullptr && child->type == StmtType_Function) {
      const auto &methodStmt = child->stmt.Function;
      ExprConstPtr methodName = methodStmt.name;
      if (methodName != nullptr && methodName->type == ExprType_Name) {
        const auto mName = *methodName->expr.Name.identifier;

        int methodColLen = methodName->columnEnd - methodName->columnStart;
        if (methodColLen < 1) {
          methodColLen = 1;
        }

        // Objects are constructed through attribute initializers and the
        // initializer call; no method runs during construction.
        // A method sharing its class's name reads like a constructor, so
        // reject the definition outright.
        if (mName == className) {
          frontend::RaiseFrontendFatal(parser_->filename(), methodName->lineStart, methodName->columnStart,
                                       methodColLen,
                                       "method '" + mName +
                                         "' cannot share its class's name: objects are constructed through "
                                         "attribute initializers, no method is invoked at construction");
        }
        // Guiding diagnostic: Python/JS corpus defines constructors
        // as '__init__'/'constructor'; ALang has no constructor protocol, so
        // such a method would compile but silently never run.
        if (mName == "__init__" || mName == "constructor") {
          frontend::RaiseFrontendFatal(parser_->filename(), methodName->lineStart, methodName->columnStart,
                                       methodColLen,
                                       "ALang has no constructors; use attribute initializers and '" + className +
                                         "(name=value)' initializer calls");
        }
        // The accessor implementation prefixes are reserved for the hidden
        // methods a property declaration synthesizes; a user method with the
        // same shape would collide with (or shadow) the generated dispatch.
        if (mName.rfind("__get_", 0) == 0 || mName.rfind("__set_", 0) == 0) {
          frontend::RaiseFrontendFatal(parser_->filename(), methodName->lineStart, methodName->columnStart,
                                       methodColLen,
                                       "method name '" + mName +
                                         "' is reserved for property accessor implementations; declare a "
                                         "'property' member instead");
        }
        // Declared method vs property accessor with the same name: the
        // priority chain (declared method > accessor > callable attribute)
        // must stay unambiguous, so the coexistence is a compile error.
        if (codes_[classCodeIndex].classGetterNames.count(mName) > 0 ||
            codes_[classCodeIndex].classSetterNames.count(mName) > 0) {
          frontend::RaiseFrontendFatal(
            parser_->filename(), methodName->lineStart, methodName->columnStart, methodColLen,
            "class member '" + mName + "' is both a declared method and a property accessor" + "; rename one of them");
        }

        InstCall defineMethod = {.inst = Inst_DefineFunc,
                                 .offset = static_cast<ssize_t>(codes_.size()),
                                 .lineno = methodName->lineStart,
                                 .colStart = methodName->columnStart,
                                 .colLen = methodColLen};
        AddInstruction(defineMethod);

        bool isAttrName = codes_[classCodeIndex].classAttrNames.count(mName) > 0;
        if (isAttrName) {
          // Name collides with an attribute -- skip symbol pool addition
          // Method stays accessible through methodTable only, attr keeps its value
        } else {
          ssize_t methodSymIndex = AddSymbolTo(classCodeIndex, mName);
          if (methodSymIndex >= 0) {
            InstCall storeMethod = {.inst = Inst_StoreLocal,
                                    .offset = methodSymIndex,
                                    .lineno = methodName->lineStart,
                                    .colStart = methodName->columnStart,
                                    .colLen = methodColLen};
            AddInstruction(storeMethod);
          }
        }

        Code methodCode{.type = CodeFunction, .name = className + "::" + mName};
        methodCode.parentClassCodeIndex = classCodeIndex;
        methodCode.sourceFile = filename_;
        size_t methodCodeIdx = codes_.size();
        codes_.emplace_back(std::move(methodCode));
        methodCodeMap[mName] = methodCodeIdx;
        codes_[classCodeIndex].classMethodNames.insert(mName);
      }
    }
  }

  // Pre-create hidden accessor method code entries for property members.
  // Same forward-reference rationale as the method pre-registration above:
  // the Code entries must exist before any accessor body compiles. Each
  // accessor is a real method (`__get_x` / `__set_x`) registered in the
  // method table under its mangled name; the `_` prefix lands it in
  // privateMethods, so the dispatch stays class-internal while the VM
  // resolves the closure.
  // Free-variable-less accessors occupy NO class symbol and NO instance
  // slot, and the class init emits no DefineFunc for them: the VM calls
  // them through the per-class-code cached closure (the same shape as
  // cachedPlainMethodClosure). Accessors whose bodies capture free
  // variables keep the DefineFunc + instance-slot form (their closures
  // bind the class-init frame's scope, one per init run).
  struct AccessorCodes {
    size_t getCodeIdx = 0;
    size_t setCodeIdx = 0;
    StmtConstPtr stmt = nullptr;
  };
  std::unordered_map<std::string, AccessorCodes> accessorCodeMap;
  for (const auto &propStmtPtr : propertyMembers) {
    const auto &propStmt = propStmtPtr->stmt.Property;
    const auto &attrName = *propStmt.name->expr.Name.identifier;
    AccessorCodes entry;
    entry.stmt = propStmtPtr;
    auto createAccessorCode = [&](const std::string &mangled) {
      Code methodCode{.type = CodeFunction, .name = className + "::" + mangled};
      methodCode.parentClassCodeIndex = classCodeIndex;
      methodCode.sourceFile = filename_;
      size_t methodCodeIdx = codes_.size();
      codes_.emplace_back(std::move(methodCode));
      methodCodeMap[mangled] = methodCodeIdx;
      codes_[classCodeIndex].classMethodNames.insert(mangled);
      return methodCodeIdx;
    };
    if (propStmt.getLen > 0) {
      entry.getCodeIdx = createAccessorCode("__get_" + attrName);
    }
    if (propStmt.setLen > 0) {
      entry.setCodeIdx = createAccessorCode("__set_" + attrName);
    }
    accessorCodeMap[attrName] = entry;
  }

  // Cross-module inherited methods are NOT cloned into this module anymore.
  // Cloned bodies kept parent-module-local LoadGlobal / CallDirect / DefineFunc
  // operands that resolve against the wrong module at runtime (e.g. a
  // module-qualified call hitting an unrelated child-module binding). Instead,
  // the VM resolves inherited methods through the base-class chain at call
  // time (VM::ResolveInheritedMethod) and runs the parent's real code with the
  // parent's defining module context. Only the method NAMES are imported here
  // so method bodies of this class still see them (implicit this resolution,
  // forward references) and the construction-site symbol walk can skip them.
  for (const auto &cmb : crossModuleBases) {
    const auto &modCodes = sharedModuleData_->codes[cmb.first];
    const auto &parentCode = modCodes[cmb.second];
    for (const auto &methodName : parentCode.classMethodNames) {
      // Skip if child already has this method (override) or if already imported
      if (methodCodeMap.count(methodName) > 0) {
        continue;
      }
      if (codes_[classCodeIndex].classMethodNames.count(methodName) > 0) {
        continue;
      }
      bool isAttrName = codes_[classCodeIndex].classAttrNames.count(methodName) > 0;
      if (isAttrName) {
        continue;
      }  // Name collides with attribute -- skip
      codes_[classCodeIndex].classMethodNames.insert(methodName);
      LOG_D << "Cross-module inherited method (runtime-resolved): " << methodName << " from " << cmb.first
            << "::" << parentCode.name;
    }
  }

  // Compile method bodies using pre-created CodeFunction entries.
  // Method bodies are compiled after all entries exist in codes_, allowing
  // forward references to resolve correctly during CompileCall.
  for (size_t i = 0; i < classStmt.len; ++i) {
    StmtConstPtr child = classStmt.body[i];
    if (child != nullptr && child->type == StmtType_Function) {
      const auto &methodStmt = child->stmt.Function;
      ExprConstPtr methodName = methodStmt.name;
      if (methodName != nullptr && methodName->type == ExprType_Name) {
        const auto mName = *methodName->expr.Name.identifier;

        auto mapIt = methodCodeMap.find(mName);
        if (mapIt == methodCodeMap.end()) {
          continue;
        }
        size_t methodCodeIdx = mapIt->second;

        // Semantic token record (analysis mode): a method definition name is
        // a function (methods bypass CompileFunction, which records top-level
        // and nested definitions).
        RecordToken(methodName->lineStart, methodName->columnStart, methodName->columnEnd, SemanticTokenKind::Function);

        int methodColLen = methodName->columnEnd - methodName->columnStart;
        if (methodColLen < 1) {
          methodColLen = 1;
        }

        codeStack_.emplace(methodCodeIdx);
        outerScopeSymbolVec_.emplace_back();
        outerScopeSymbolIndex_.emplace_back();
        outerScopeSourceVec_.emplace_back();
        outerNamesReadStack_.emplace_back();
        classAttrRefs_.emplace_back();
        std::vector<ssize_t> savedLoopClears = std::move(pendingLoopClears_);
        pendingLoopClears_.clear();

        // Per-function state boundaries (same as CompileFunction): a method
        // body must not inherit the enclosing frame's in-flight try depth or
        // enclosing-try stack (its return would emit TryExit pops for the
        // OUTER frame's handlers), and its extern declarations must not leak
        // into the enclosing scope's remaining statements (an 'extern x'
        // inside a method silently redirected the defining function's later
        // reads of x to the module namespace).
        std::unordered_set<std::string> savedMethodExternDeclared = std::move(externDeclaredNames_);
        externDeclaredNames_.clear();
        size_t savedMethodTryDepth = tryDepth_;
        tryDepth_ = 0;
        std::vector<EnclosingTry> savedMethodEnclosingTries = std::move(enclosingTries_);
        enclosingTries_.clear();

        Code *mCode = &codes_[methodCodeIdx];

        // Add 'this' as first parameter
        mCode->argNames.emplace_back("this");
        mCode->argDefaults.emplace_back(Constant());
        ssize_t thisIndex = AddSymbol("this");
        mCode->argIndexes.emplace_back(thisIndex);
        mCode->localDeclNames.insert("this");

        // Process method parameters
        LOG_D << "method args len: " << methodStmt.argsLen;
        for (size_t j = 0; j < methodStmt.argsLen; ++j) {
          const auto &argStmt = methodStmt.args[j];
          std::string argName;
          Constant defaultVal;
          if (argStmt->type == StmtType_Expr && argStmt->stmt.Expr.value->type == ExprType_Name) {
            argName = *argStmt->stmt.Expr.value->expr.Name.identifier;
          } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
                     argStmt->stmt.Assign.value == nullptr && argStmt->stmt.Assign.typeName != nullptr) {
            // Bare annotated parameter (`name : type`): no default value.
            argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
          } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name) {
            argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
            std::string defaultError;
            if (!BuildConstDefaultTree(argStmt->stmt.Assign.value, defaultVal, defaultError)) {
              frontend::RaiseFrontendFatal(parser_->filename(), argStmt->stmt.Assign.value->lineStart,
                                           argStmt->stmt.Assign.value->columnStart, 1, defaultError);
            }
          }
          if (!argName.empty()) {
            mCode->argNames.emplace_back(argName);
            mCode->argDefaults.emplace_back(defaultVal);
            ssize_t argIndex = AddSymbol(argName);
            mCode->argIndexes.emplace_back(argIndex);
            mCode->localDeclNames.insert(argName);
            RecordParamAnnotation(mCode, argStmt->type == StmtType_Assign ? argStmt->stmt.Assign.typeName : nullptr,
                                  parser_->filename());
          }
        }

        // Process method body
        lastInst_ = {.inst = Inst_End, .offset = 0, .lineno = 0, .colStart = 0, .colLen = 0};
        // Forward-local pre-scan (see CompileFunction): registered
        // after the params so the class-attribute filter can honor param
        // shadowing.
        PushForwardLocalNames(methodStmt.body, methodStmt.len);
        // Top-level-statement-based check (see CompileFunction): a return
        // buried in an if/while body is not a method-wide exit, so the
        // implicit void return must be appended for the fall-through path.
        bool methodEndsWithReturn = false;
        for (size_t j = 0; j < methodStmt.len; ++j) {
          const auto &methodBodyStmt = methodStmt.body[j];
          methodEndsWithReturn = (methodBodyStmt->type == StmtType_Return);
          CallStmtHandler(methodBodyStmt);
        }
        // Every nested function compiled inside this method body has
        // finished, so its free-variable set is final: reject capture cycles
        // among the method's nested function subtree before the method's
        // scope records are popped (the same check a function body runs).
        RejectNestedCaptureCycles(methodCodeIdx, methodName->lineStart, methodName->columnStart);

        // Methods never act as constructors (rejected at registration above);
        // append the implicit void return for the fall-through path.
        if (!methodEndsWithReturn) {
          InstCall ret = {.inst = Inst_ReturnVal,
                          .offset = -1,
                          .lineno = methodName->lineStart,
                          .colStart = methodName->columnStart,
                          .colLen = methodColLen};
          AddInstruction(ret);
        }

        // Snapshot free variables for this method
        codes_[methodCodeIdx].freeVarNames = std::move(CurrentOuterScopeSymbols());
        codes_[methodCodeIdx].freeVarSources = std::move(CurrentOuterScopeSources());
        // Every binding this method body was going to create has compiled:
        // unresolved forward captures keep their runtime lookup records and
        // must not fire for a later code.
        ClearPendingForwardCaptures(methodCodeIdx);
        outerScopeSymbolVec_.pop_back();
        outerScopeSymbolIndex_.pop_back();
        outerScopeSourceVec_.pop_back();
        outerNamesReadStack_.pop_back();
        forwardLocalNamesStack_.pop_back();
        classAttrRefs_.pop_back();
        codeStack_.pop();
        // Restore the enclosing scope's deferred slot-clear list: the nested
        // compile must not leave entries behind, its deferred clears belong
        // to its own frame's slot indexing.
        if (!pendingLoopClears_.empty()) {
          LOG_E << "pending loop slot clears leaked out of a nested code compile: " << pendingLoopClears_.size();
          throw frontend::FrontendFatal("pending loop slot clears leaked out of a nested code compile");
        }
        pendingLoopClears_ = std::move(savedLoopClears);

        // Restore the enclosing frame's per-function state (mirrors the
        // method-entry save above).
        externDeclaredNames_ = std::move(savedMethodExternDeclared);
        tryDepth_ = savedMethodTryDepth;
        enclosingTries_ = std::move(savedMethodEnclosingTries);
      }
    }
  }

  // Compile accessor bodies (hidden `__get_x` / `__set_x` methods). Same
  // frame shape as regular methods; during the body the accessor's own
  // property name bypasses the accessor dispatch and reads/writes the
  // backing slot directly (the recursion guard).
  std::function<bool(const StmtConstPtr *, size_t)> listContainsReturn = [&](const StmtConstPtr *stmts,
                                                                             size_t len) -> bool {
    for (size_t j = 0; j < len; ++j) {
      StmtConstPtr s = stmts[j];
      if (s == nullptr) {
        continue;
      }
      if (s->type == StmtType_Return) {
        return true;
      }
      const StmtConstPtr *bodies[] = {nullptr, nullptr, nullptr};
      size_t lens[] = {0, 0, 0};
      if (s->type == StmtType_Block) {
        bodies[0] = s->stmt.Block.body;
        lens[0] = s->stmt.Block.len;
      } else if (s->type == StmtType_If) {
        bodies[0] = s->stmt.If.ifBody;
        lens[0] = s->stmt.If.ifLen;
        bodies[1] = s->stmt.If.elseBody;
        lens[1] = s->stmt.If.elseLen;
      } else if (s->type == StmtType_While) {
        bodies[0] = s->stmt.While.body;
        lens[0] = s->stmt.While.len;
      } else if (s->type == StmtType_For) {
        bodies[0] = s->stmt.For.body;
        lens[0] = s->stmt.For.len;
      } else if (s->type == StmtType_Try) {
        bodies[0] = s->stmt.Try.tryBody;
        lens[0] = s->stmt.Try.tryLen;
        bodies[1] = s->stmt.Try.finallyBody;
        lens[1] = s->stmt.Try.finallyLen;
        for (size_t c = 0; c < s->stmt.Try.catchCount && s->stmt.Try.catchBodies != nullptr; ++c) {
          if (listContainsReturn(s->stmt.Try.catchBodies[c], s->stmt.Try.catchBodyLens[c])) {
            return true;
          }
        }
      }
      for (size_t k = 0; k < 3; ++k) {
        if (listContainsReturn(bodies[k], lens[k])) {
          return true;
        }
      }
    }
    return false;
  };
  for (const auto &propStmtPtr : propertyMembers) {
    const auto &propStmt = propStmtPtr->stmt.Property;
    const auto &attrName = *propStmt.name->expr.Name.identifier;
    auto accessorIt = accessorCodeMap.find(attrName);
    if (accessorIt == accessorCodeMap.end()) {
      continue;
    }
    const AccessorCodes &codes = accessorIt->second;
    auto compileAccessorBody = [&](size_t methodCodeIdx, size_t bodyLen, StmtConstPtr *body, bool isGetter,
                                   ExprConstPtr valueParam) {
      codeStack_.emplace(methodCodeIdx);
      outerScopeSymbolVec_.emplace_back();
      outerScopeSymbolIndex_.emplace_back();
      outerScopeSourceVec_.emplace_back();
      outerNamesReadStack_.emplace_back();
      classAttrRefs_.emplace_back();
      std::vector<ssize_t> savedLoopClears = std::move(pendingLoopClears_);
      pendingLoopClears_.clear();

      std::unordered_set<std::string> savedAccExternDeclared = std::move(externDeclaredNames_);
      externDeclaredNames_.clear();
      size_t savedAccTryDepth = tryDepth_;
      tryDepth_ = 0;
      std::vector<EnclosingTry> savedAccEnclosingTries = std::move(enclosingTries_);
      enclosingTries_.clear();

      Code *mCode = &codes_[methodCodeIdx];
      // 'this' is the first parameter (receiver), mirroring regular methods.
      mCode->argNames.emplace_back("this");
      mCode->argDefaults.emplace_back(Constant());
      ssize_t thisIndex = AddSymbol("this");
      mCode->argIndexes.emplace_back(thisIndex);
      mCode->localDeclNames.insert("this");
      if (!isGetter && valueParam != nullptr) {
        const auto &valueName = *valueParam->expr.Name.identifier;
        mCode->argNames.emplace_back(valueName);
        mCode->argDefaults.emplace_back(Constant());
        ssize_t valueIndex = AddSymbol(valueName);
        mCode->argIndexes.emplace_back(valueIndex);
        mCode->localDeclNames.insert(valueName);
      }

      if (isGetter && !listContainsReturn(body, bodyLen)) {
        frontend::RaiseFrontendFatal(parser_->filename(), propStmt.name->lineStart, propStmt.name->columnStart, 1,
                                     "getter for property '" + attrName + "' must return a value");
      }

      // The recursion guard: inside this body the accessor's own property
      // name takes the direct flat-slot form.
      currentAccessorBypassName_ = attrName;
      lastInst_ = {.inst = Inst_End, .offset = 0, .lineno = 0, .colStart = 0, .colLen = 0};
      PushForwardLocalNames(body, bodyLen);
      bool endsWithReturn = false;
      for (size_t j = 0; j < bodyLen; ++j) {
        endsWithReturn = (body[j]->type == StmtType_Return);
        CallStmtHandler(body[j]);
      }
      currentAccessorBypassName_.clear();

      if (!endsWithReturn) {
        InstCall ret = {.inst = Inst_ReturnVal,
                        .offset = -1,
                        .lineno = propStmt.name->lineStart,
                        .colStart = propStmt.name->columnStart,
                        .colLen = 1};
        AddInstruction(ret);
      }

      codes_[methodCodeIdx].freeVarNames = std::move(CurrentOuterScopeSymbols());
      codes_[methodCodeIdx].freeVarSources = std::move(CurrentOuterScopeSources());
      // Unresolved forward captures of this accessor body keep their runtime
      // lookup records and must not fire for a later code.
      ClearPendingForwardCaptures(methodCodeIdx);
      outerScopeSymbolVec_.pop_back();
      outerScopeSymbolIndex_.pop_back();
      outerScopeSourceVec_.pop_back();
      outerNamesReadStack_.pop_back();
      classAttrRefs_.pop_back();
      // Restore the enclosing scope's deferred slot-clear list (same rule as
      // the method-entry save above).
      if (!pendingLoopClears_.empty()) {
        LOG_E << "pending loop slot clears leaked out of a nested code compile: " << pendingLoopClears_.size();
        throw frontend::FrontendFatal("pending loop slot clears leaked out of a nested code compile");
      }
      pendingLoopClears_ = std::move(savedLoopClears);

      externDeclaredNames_ = std::move(savedAccExternDeclared);
      tryDepth_ = savedAccTryDepth;
      enclosingTries_ = std::move(savedAccEnclosingTries);
      codeStack_.pop();
    };
    if (codes.getCodeIdx != 0) {
      compileAccessorBody(codes.getCodeIdx, propStmt.getLen, propStmt.getBody, true, nullptr);
    }
    if (codes.setCodeIdx != 0) {
      compileAccessorBody(codes.setCodeIdx, propStmt.setLen, propStmt.setBody, false, propStmt.setterParam);
    }
  }

  // Free-variable accessors keep the instance-slot form: DefineFunc builds
  // the closure (binding the class-init frame's scope) and StoreLocal parks
  // it on the instance's flat slot. Free-variable-less accessors get no
  // instruction here - the VM dispatch builds their shared closure from the
  // Code on first use.
  for (const auto &propStmtPtr : propertyMembers) {
    const auto &propStmt = propStmtPtr->stmt.Property;
    const auto &attrName = *propStmt.name->expr.Name.identifier;
    auto accessorIt = accessorCodeMap.find(attrName);
    if (accessorIt == accessorCodeMap.end()) {
      continue;
    }
    const AccessorCodes &codes = accessorIt->second;
    auto storeIfCapturing = [&](size_t methodCodeIdx, const std::string &mangled) {
      if (methodCodeIdx == 0 || codes_[methodCodeIdx].freeVarNames.empty()) {
        return;
      }
      int nameColLen = static_cast<int>(mangled.size());
      InstCall defineAccessor = {.inst = Inst_DefineFunc,
                                 .offset = static_cast<ssize_t>(methodCodeIdx),
                                 .lineno = propStmt.name->lineStart,
                                 .colStart = propStmt.name->columnStart,
                                 .colLen = nameColLen};
      AddInstruction(defineAccessor);
      ssize_t accSymIndex = AddSymbolTo(classCodeIndex, mangled);
      if (accSymIndex < 0) {
        frontend::RaiseFrontendFatal(
          parser_->filename(), propStmt.name->lineStart, propStmt.name->columnStart, 1,
          "cannot allocate the accessor slot for property '" + attrName + "' in class '" + className + "'");
      }
      InstCall storeAccessor = {.inst = Inst_StoreLocal,
                                .offset = accSymIndex,
                                .lineno = propStmt.name->lineStart,
                                .colStart = propStmt.name->columnStart,
                                .colLen = nameColLen};
      AddInstruction(storeAccessor);
    };
    storeIfCapturing(codes.getCodeIdx, "__get_" + attrName);
    storeIfCapturing(codes.setCodeIdx, "__set_" + attrName);
  }

  codeStack_.pop();

  // Step 1: propagate inherited method names into the derived class's symbol pool.
  // This ensures inherited methods get function slot entries in obj->attrs so the
  // VM's fast path (which correctly uses ext.funcExt_.module_) handles them.
  std::vector<std::pair<std::string, ssize_t>> inheritedMethods;
  if (!codes_[classCodeIndex].baseClassNames.empty()) {
    for (const auto &baseName : codes_[classCodeIndex].baseClassNames) {
      for (size_t j = codes_.size(); j > 0; --j) {
        if (codes_[j - 1].type == CodeClass && codes_[j - 1].name == baseName) {
          for (const auto &mn : codes_[j - 1].classMethodNames) {
            // Skip if this method name is already in the class's symbol pool.
            // This handles:
            //   1. Derived class defines its own version (override).
            //   2. Already inherited from an earlier parent in MRO.
            //   3. Method name collides with a class attribute.
            if (codes_[classCodeIndex].symbolIndex.find(mn) != codes_[classCodeIndex].symbolIndex.end()) {
              continue;
            }
            ssize_t symIdx = AddSymbolTo(classCodeIndex, mn);
            if (symIdx >= 0) {
              inheritedMethods.emplace_back(mn, symIdx);
            }
          }
          break;
        }
      }
    }
  }

  // Class bytecode contains initialization instructions for attributes
  // NewObject will execute these instructions to initialize attributes

  // Add constants for each symbol (in order, matching symbols)
  // Nested classes and methods have empty placeholders, attributes have their default values
  // Note: Use index-based access to avoid reference invalidation during nested class compilation
  const auto &classSymbols = codes_[classCodeIndex].symbols;

  // Build a map of attribute name -> default value for quick lookup
  std::unordered_map<std::string, ExprConstPtr> attrDefaults;
  for (const auto &attr : classAttrs) {
    attrDefaults[attr.first] = attr.second;
  }

  // Add constants in symbols order (MUST maintain index alignment: constants[i] corresponds to symbols[i])
  // Nested classes and methods have empty placeholders, attributes have their default values
  // Use per-Code stringPool for stable string storage
  static const std::string emptyStr = "";

  for (const auto &sym : classSymbols) {
    // Check if this symbol is a nested class
    bool isNestedClass = declaredClasses_.count(sym) > 0 &&
                         std::find(nestedClassNames.begin(), nestedClassNames.end(), sym) != nestedClassNames.end();
    if (isNestedClass) {
      // Nested class: add placeholder constant to maintain index alignment
      Constant placeholder;
      placeholder.type = End;
      placeholder.value.str = emptyStr.c_str();  // Valid pointer to stable empty string
      codes_[classCodeIndex].constants.emplace_back(placeholder);
      continue;
    }

    // Check if this symbol is an attribute (has a default value)
    auto iter = attrDefaults.find(sym);
    if (iter != attrDefaults.end() && iter->second != nullptr) {
      // Attribute with default value
      if (iter->second->type == ExprType_Literal) {
        // Literal: add to constants (pre-converted)
        Constant cons;
        cons.type = static_cast<ConstType>(iter->second->expr.Literal.kind);
        const auto &value = *iter->second->expr.Literal.value;
        switch (iter->second->expr.Literal.kind) {
          case LiteralId_int:
            cons.value.int_ =
              ParseIntLiteralOrDie(value, parser_->filename(), iter->second->lineStart, iter->second->columnStart, 1);
            break;
          case LiteralId_float:
            cons.value.float_ =
              ParseFloatLiteralOrDie(value, parser_->filename(), iter->second->lineStart, iter->second->columnStart, 1);
            break;
          case LiteralId_bool:
            cons.value.bool_ = (value == "true");
            break;
          case LiteralId_str:
          case LiteralId_fstr:
            cons.value.str = InternString(value);
            cons.strLen = value.size();
            break;
          default:
            // Bytes literals (and any other pointer-carrying payload): the
            // length must be recorded - embedded NULs (b"a\x00b") cannot be
            // recovered by the strlen fallback the converters use when
            // strLen is zero.
            cons.value.str = InternString(value);
            cons.strLen = value.size();
            break;
        }
        codes_[classCodeIndex].constants.emplace_back(cons);
      } else {
        // Non-literal: compile as instruction (will be executed by NewObject)
        Constant placeholder;
        placeholder.type = End;
        placeholder.value.str = emptyStr.c_str();
        codes_[classCodeIndex].constants.emplace_back(placeholder);
      }
    } else {
      // Attribute without default or non-literal: placeholder with valid type
      Constant placeholder;
      placeholder.type = End;
      placeholder.value.str = emptyStr.c_str();
      codes_[classCodeIndex].constants.emplace_back(placeholder);
    }
  }

  // Patch constants for cross-module inherited attributes with their parent's values
  for (const auto &cmb : crossModuleBases) {
    const auto &modCodes = sharedModuleData_->codes[cmb.first];
    const auto &parentCode = modCodes[cmb.second];
    for (size_t si = 0; si < parentCode.symbols.size(); ++si) {
      const auto &sym = parentCode.symbols[si];
      if (parentCode.classMethodNames.count(sym) > 0) {
        continue;
      }
      // Find this symbol in child's symbol pool
      auto symIdxIt = codes_[classCodeIndex].symbolIndex.find(sym);
      if (symIdxIt == codes_[classCodeIndex].symbolIndex.end()) {
        continue;
      }
      size_t childSymIdx = static_cast<size_t>(symIdxIt->second);
      // Update constant if parent has one (not End type)
      if (si < parentCode.constants.size() && parentCode.constants[si].type != End &&
          childSymIdx < codes_[classCodeIndex].constants.size() &&
          codes_[classCodeIndex].constants[childSymIdx].type == End) {
        codes_[classCodeIndex].constants[childSymIdx] = parentCode.constants[si];
        auto &cons = codes_[classCodeIndex].constants[childSymIdx];
        if (cons.type == ConstType_str || cons.type == ConstType_fstr || cons.type == ConstType_bytes) {
          // Re-intern into this code's pool: the copied pointer references
          // the parent module's pool, whose codes die with that Compiler.
          if (cons.value.str != nullptr) {
            cons.value.str = InternString(ConstantString(cons));
          }
        }
      }
    }
  }

  // Patch constants from same-module base classes (these may themselves have cross-module parents,
  // so our cross-module patching above wouldn't reach them).
  for (const auto &baseName : codes_[classCodeIndex].baseClassNames) {
    auto baseInfoIt = classInfos_.find(baseName);
    if (baseInfoIt == classInfos_.end()) {
      continue;
    }
    size_t baseCodeIdx = baseInfoIt->second.classCodeIndex;
    if (baseCodeIdx >= codes_.size() || codes_[baseCodeIdx].type != CodeClass) {
      continue;
    }
    auto &baseCode = codes_[baseCodeIdx];
    for (size_t j = 0; j < baseInfoIt->second.attrNames.size(); ++j) {
      const auto &attrName = baseInfoIt->second.attrNames[j];
      auto baseSymIt = baseCode.symbolIndex.find(attrName);
      if (baseSymIt == baseCode.symbolIndex.end()) {
        continue;
      }
      size_t baseSymIdx = static_cast<size_t>(baseSymIt->second);
      if (baseSymIdx >= baseCode.constants.size() || baseCode.constants[baseSymIdx].type == End) {
        continue;
      }
      auto childSymIt = codes_[classCodeIndex].symbolIndex.find(attrName);
      if (childSymIt == codes_[classCodeIndex].symbolIndex.end()) {
        continue;
      }
      size_t childSymIdx = static_cast<size_t>(childSymIt->second);
      if (childSymIdx >= codes_[classCodeIndex].constants.size()) {
        continue;
      }
      if (codes_[classCodeIndex].constants[childSymIdx].type != End) {
        continue;
      }
      codes_[classCodeIndex].constants[childSymIdx] = baseCode.constants[baseSymIdx];
      auto &cons = codes_[classCodeIndex].constants[childSymIdx];
      if (cons.type == ConstType_str || cons.type == ConstType_fstr || cons.type == ConstType_bytes) {
        // Re-intern into this code's pool: the copied pointer references
        // the parent class code's pool, which belongs to another code
        // object (possibly from a different module Compiler).
        if (cons.value.str != nullptr) {
          cons.value.str = InternString(ConstantString(cons));
        }
      }
    }
  }

  // Generate initialization instructions for non-literal attribute defaults
  // These instructions will be executed by NewObject after creating the object
  // IMPORTANT: Use symbol index, not attribute index (nested classes also occupy symbols)
  // NOTE: We're already in class code context (codeStack_.top() == classCodeIndex), no need to push again
  bool alreadyInClassContext = (codeStack_.top() == classCodeIndex);

  // Only the last declaration of an attribute emits initialization
  // instructions. A re-declared attribute (typically an override of an
  // inherited one) must not run the earlier declaration's initializer: the
  // parent's default would be constructed on every instantiation only to be
  // discarded, and a literal override of a non-literal parent initializer
  // would be clobbered by the stale parent segment.
  std::unordered_map<std::string, size_t> lastAttrDecl;
  for (size_t ai = 0; ai < classAttrs.size(); ++ai) {
    lastAttrDecl[classAttrs[ai].first] = ai;
  }

  for (size_t ai = 0; ai < classAttrs.size(); ++ai) {
    const auto &attr = classAttrs[ai];
    if (lastAttrDecl[attr.first] != ai) {
      continue;  // Superseded by a later declaration of the same attribute
    }
    if (attr.second != nullptr && attr.second->type != ExprType_Literal) {
      // Compile the expression and store to attribute
      if (!alreadyInClassContext) {
        codeStack_.emplace(classCodeIndex);  // Switch to class code
      }

      // Find the symbol index for this attribute (account for nested classes in symbols)
      ssize_t symIndex = FindSymbolIndex(attr.first);
      if (symIndex == -1) {
        int attrSpanLen = attr.second->columnEnd - attr.second->columnStart;
        if (attrSpanLen < 1) {
          attrSpanLen = 1;
        }
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, attr.second->columnStart, attrSpanLen,
                                     "attribute '" + attr.first + "' symbol not found in class");
      }

      // Compile the default value expression in the class context
      // (nested classes are visible in class scope)
      CallExprHandler(attr.second);

      // StoreLocal to the symbol index (vars[symIndex] in VM)
      int classAttrColLen = attr.second->columnEnd - attr.second->columnStart;
      if (classAttrColLen < 1) {
        classAttrColLen = 1;
      }
      InstCall storeAttr = {.inst = Inst_StoreLocal,
                            .offset = symIndex,
                            .lineno = 0,
                            .colStart = attr.second->columnStart,
                            .colLen = classAttrColLen};
      AddInstruction(storeAttr);

      if (!alreadyInClassContext) {
        codeStack_.pop();  // Restore original code
      }
    } else if (attr.second == nullptr && attrDefaults[attr.first] == nullptr &&
               (crossModuleAttrSource.count(attr.first) > 0 || sameModuleAttrSource.count(attr.first) > 0)) {
      // Inherited attribute whose parent initializer is non-literal (void /
      // list / dict / set literals, runtime expressions). The constants patch
      // above only carries literal parent constants; non-literal initializers
      // live in the parent's class bytecode as the instruction span ending at
      // StoreLocal to the attribute's symbol. Same-module parents carry that
      // span into this class's bytecode verbatim (offsets stay unit-local,
      // remapped by name). Cross-module parents must NOT copy the span: its
      // module-symbol offsets and module-local code indexes belong to the
      // parent's unit and would re-resolve against the wrong tables here.
      // Instead emit the inherited-init marker; at instantiation the VM
      // evaluates the declaring ancestor's original segment under the
      // ancestor's module context.
      if (!alreadyInClassContext) {
        codeStack_.emplace(classCodeIndex);  // Switch to class code
      }
      const Code *parentCode = nullptr;
      size_t parentSymIdx = 0;
      auto crossIter = crossModuleAttrSource.find(attr.first);
      auto sameIter = sameModuleAttrSource.find(attr.first);
      if (crossIter != crossModuleAttrSource.end()) {
        const auto &cmb = crossModuleBases[crossIter->second.first];
        parentCode = &sharedModuleData_->codes[cmb.first][cmb.second];
        parentSymIdx = crossIter->second.second;
      } else {
        // Index freshly: codes_ may have grown while earlier attributes
        // compiled, invalidating any reference captured before the loop.
        parentCode = &codes_[sameIter->second.first];
        parentSymIdx = sameIter->second.second;
      }

      // Scan the parent's class bytecode in StoreLocal-delimited groups; each
      // attribute initializer forms one group ending with its StoreLocal.
      ssize_t segStart = -1;
      ssize_t segEnd = -1;
      size_t groupStart = 0;
      for (size_t ii = 0; ii < parentCode->insts.size(); ++ii) {
        const auto &parentInst = parentCode->insts[ii];
        if (parentInst.inst == Inst_StoreLocal || parentInst.inst == Inst_StoreLocalFast) {
          if (static_cast<size_t>(parentInst.offset) == parentSymIdx) {
            segStart = static_cast<ssize_t>(groupStart);
            segEnd = static_cast<ssize_t>(ii);
          }
          groupStart = ii + 1;
        }
      }
      if (segStart == -1) {
        if (!alreadyInClassContext) {
          codeStack_.pop();  // Restore original code
        }
        continue;  // Parent has no init instructions for it (e.g. bare attribute)
      }

      // Snapshot the segment (and the parent symbol names for the remap):
      // same-module parents alias entries of this compiler's codes_ vector,
      // which can still grow while other attributes compile.
      std::vector<InstCall> segment(parentCode->insts.begin() + segStart, parentCode->insts.begin() + segEnd + 1);
      std::vector<std::string> parentSymbols = parentCode->symbols;

      if (crossIter != crossModuleAttrSource.end()) {
        // Cross-module parent: emit the inherited-init marker instead of the
        // segment. The marker's operand is this attribute's symbol index; at
        // instantiation the VM resolves the attribute name through it, walks
        // the base chain, and runs the declaring ancestor's segment in the
        // ancestor's frame and defining-module context.
        auto childAttrIt = codes_[classCodeIndex].symbolIndex.find(attr.first);
        if (childAttrIt == codes_[classCodeIndex].symbolIndex.end()) {
          frontend::RaiseFrontendFatal(parser_->filename(), lineno, name->columnStart, nameColLen,
                                       "attribute '" + attr.first + "' is not registered in class '" + className + "'");
        }
        ssize_t childAttrSym = childAttrIt->second;
        for (const auto &inst : segment) {
          switch (inst.inst) {
            case Inst_DefineFunc:
            case Inst_DefineGraph:
            case Inst_DefineClass:
            case Inst_EnterBlock:
            case Inst_NewObject:
            case Inst_CallDirect:
            case Inst_CallDirectLocalConstSub:
              // The parent segment's module-local code indexes are valid only
              // in the parent unit; keep the long-standing loud rejection for
              // this subset instead of silently executing unverified
              // cross-unit dispatch.
              frontend::RaiseFrontendFatal(parser_->filename(), lineno, name->columnStart, nameColLen,
                                           "attribute '" + attr.first +
                                             "' initializer references module-local code, which is not "
                                             "supported for cross-module inheritance yet");
            default:
              break;
          }
        }
        InstCall marker = {.inst = Inst_InheritAttrInit,
                           .offset = childAttrSym,
                           .lineno = lineno,
                           .colStart = name->columnStart,
                           .colLen = nameColLen};
        AddInstruction(marker);
        InstCall storeInit = {.inst = Inst_StoreLocal,
                              .offset = childAttrSym,
                              .lineno = 0,
                              .colStart = name->columnStart,
                              .colLen = nameColLen};
        AddInstruction(storeInit);
      } else {
        for (const auto &inst : segment) {
          InstCall copiedInst = inst;
          switch (copiedInst.inst) {
            case Inst_LoadConst: {
              if (copiedInst.offset >= 0) {
                if (static_cast<size_t>(copiedInst.offset) >= parentCode->constants.size()) {
                  frontend::RaiseFrontendFatal(
                    parser_->filename(), lineno, name->columnStart, nameColLen,
                    "attribute '" + attr.first + "' initializer references an out-of-range constant");
                }
                const auto &srcConst = parentCode->constants[static_cast<size_t>(copiedInst.offset)];
                size_t newIdx = codes_[classCodeIndex].constants.size();
                codes_[classCodeIndex].constants.emplace_back(srcConst);
                auto &copied = codes_[classCodeIndex].constants.back();
                if ((copied.type == ConstType_str || copied.type == ConstType_fstr || copied.type == ConstType_bytes) &&
                    copied.value.str != nullptr) {
                  // Re-intern into this code's pool: the source constant's
                  // pointer references the parent code's string pool.
                  copied.value.str = InternString(ConstantString(copied));
                }
                copiedInst.offset = static_cast<ssize_t>(newIdx);
              }
              break;
            }
            case Inst_StoreLocal:
            case Inst_StoreLocalFast:
            case Inst_LoadLocal:
            case Inst_InheritAttrInit: {
              // Class-init locals and the inherited-init marker name an
              // attribute by class symbol: remap by name into this class.
              // The marker case carries a same-module parent's own
              // cross-module inheritance down the chain; at instantiation the
              // marker still walks from THIS class, so the declaring
              // ancestor's segment is found and evaluated in its unit.
              if (copiedInst.offset >= 0 && static_cast<size_t>(copiedInst.offset) < parentSymbols.size()) {
                const auto &symName = parentSymbols[static_cast<size_t>(copiedInst.offset)];
                auto childSymIt = codes_[classCodeIndex].symbolIndex.find(symName);
                if (childSymIt == codes_[classCodeIndex].symbolIndex.end()) {
                  frontend::RaiseFrontendFatal(parser_->filename(), lineno, name->columnStart, nameColLen,
                                               "attribute '" + attr.first + "' initializer references '" + symName +
                                                 "' which is not inherited by class '" + className + "'");
                }
                copiedInst.offset = childSymIt->second;
              }
              break;
            }
            case Inst_DefineFunc:
            case Inst_DefineGraph:
            case Inst_DefineClass:
            case Inst_EnterBlock:
            case Inst_NewObject:
            case Inst_CallDirect:
            case Inst_CallDirectLocalConstSub:
              // These reference module-local code indexes that cannot be
              // expressed in this module's bytecode without cloning the whole
              // referenced code closure.
              frontend::RaiseFrontendFatal(parser_->filename(), lineno, name->columnStart, nameColLen,
                                           "attribute '" + attr.first +
                                             "' initializer references module-local code, which is not "
                                             "supported for cross-module inheritance yet");
            default:
              break;  // Stack-only or globally indexed: copy verbatim
          }
          AddInstruction(copiedInst);
        }
      }

      if (!alreadyInClassContext) {
        codeStack_.pop();  // Restore original code
      }
    }
  }

  // Save classAttrs info for initializer compilation
  ClassInfo info;
  fillInfoAttrs(info);
  // Expose the ordered attribute names on the class Code so runtime keyword-arg
  // class instantiation (VM::InstDoCallKw, e.g. 'mod.Box(value=99)' for a
  // class defined in an imported module) can map kw names to attribute slots.
  // Order matches ClassInfo::attrNames, the same order the compile-time named
  // initializer path pushes arguments in.
  codes_[classCodeIndex].argNames = info.attrNames;
  info.baseClassNames = codes_[classCodeIndex].baseClassNames;
  info.nestedClassNames = nestedClassNames;  // Store nested class names
  info.classCodeIndex = classCodeIndex;      // Store code index
  classInfos_[className] = info;

  // Build method table: scan codes_ for methods belonging to this class
  // Method name format: "ClassName::methodName"
  // First, add methods from parent classes (MRO: DFS left-to-right)
  // This ensures child methods override parent methods (added later, will overwrite)
  // IMPORTANT: For MRO, first parent wins - don't overwrite if method already exists
  for (const auto &baseName : codes_[classCodeIndex].baseClassNames) {
    // Find parent class code index (search backwards for correct scope)
    for (size_t j = codes_.size(); j > 0; --j) {
      if (codes_[j - 1].type == CodeClass && codes_[j - 1].name == baseName) {
        // Copy parent's method table, but don't overwrite existing entries (MRO: first parent wins)
        for (const auto &methodEntry : codes_[j - 1].methodTable) {
          if (codes_[classCodeIndex].methodTable.find(methodEntry.first) == codes_[classCodeIndex].methodTable.end()) {
            codes_[classCodeIndex].methodTable[methodEntry.first] = methodEntry.second;
          }
        }
        // Propagate inherited method and attribute names from parent
        for (const auto &mn : codes_[j - 1].classMethodNames) {
          codes_[classCodeIndex].classMethodNames.insert(mn);
        }
        for (const auto &an : codes_[j - 1].classAttrNames) {
          codes_[classCodeIndex].classAttrNames.insert(an);
        }
        // Accessor halves propagate with the attribute set: the dispatch
        // mirror is built per class from these names plus the (merged)
        // method table, so an inherited property stays dispatchable here.
        for (const auto &gn : codes_[j - 1].classGetterNames) {
          codes_[classCodeIndex].classGetterNames.insert(gn);
        }
        for (const auto &sn : codes_[j - 1].classSetterNames) {
          codes_[classCodeIndex].classSetterNames.insert(sn);
        }
        break;
      }
    }
  }
  // Then add/override with this class's own methods
  for (size_t i = classCodeIndex + 1; i < codes_.size(); ++i) {
    const auto &code = codes_[i];
    if (code.type == CodeFunction && code.parentClassCodeIndex == classCodeIndex) {
      // Extract method name from "ClassName::methodName"
      std::string fullName = code.name;
      size_t colonPos = fullName.find("::");
      if (colonPos != std::string::npos && colonPos + 2 < fullName.size()) {
        std::string methodName = fullName.substr(colonPos + 2);
        codes_[classCodeIndex].methodTable[methodName] = i;
        // Mark _-prefix methods as private
        if (!methodName.empty() && methodName[0] == '_') {
          codes_[classCodeIndex].privateMethods.insert(methodName);
        }
      }
    }
  }

  // Step 2: emit InstDefineFunc + InstStoreLocal for inherited methods.
  // This stores their function slots (with correct module_) in the derived
  // class's object attrs, enabling the VM's fast path for cross-module calls.
  if (!inheritedMethods.empty()) {
    codeStack_.emplace(classCodeIndex);
    for (const auto &[mn, symIdx] : inheritedMethods) {
      auto mtIter = codes_[classCodeIndex].methodTable.find(mn);
      if (mtIter != codes_[classCodeIndex].methodTable.end()) {
        InstCall defineMethod = {.inst = Inst_DefineFunc,
                                 .offset = static_cast<ssize_t>(mtIter->second),
                                 .lineno = 0,
                                 .colStart = 0,
                                 .colLen = 1};
        AddInstruction(defineMethod);
        InstCall storeMethod = {.inst = Inst_StoreLocal, .offset = symIdx, .lineno = 0, .colStart = 0, .colLen = 1};
        AddInstruction(storeMethod);
      }
    }
    codeStack_.pop();
  }

  // Snapshot free variables for this class
  codes_[classCodeIndex].freeVarNames = std::move(CurrentOuterScopeSymbols());
  codes_[classCodeIndex].freeVarSources = std::move(CurrentOuterScopeSources());
  outerScopeSymbolVec_.pop_back();
  outerScopeSymbolIndex_.pop_back();
  outerScopeSourceVec_.pop_back();
  outerNamesReadStack_.pop_back();
  forwardLocalNamesStack_.pop_back();
  classAttrRefs_.pop_back();

  // Restore the enclosing scope's deferred slot-clear list (same rule as the
  // class-entry save above).
  if (!pendingLoopClears_.empty()) {
    LOG_E << "pending loop slot clears leaked out of a nested code compile: " << pendingLoopClears_.size();
    throw frontend::FrontendFatal("pending loop slot clears leaked out of a nested code compile");
  }
  pendingLoopClears_ = std::move(savedLoopClears);

  // Populate class attrNameToFlatIndex from symbol pool
  for (size_t _i = 0; _i < codes_[classCodeIndex].symbols.size(); ++_i) {
    codes_[classCodeIndex].attrNameToFlatIndex[codes_[classCodeIndex].symbols[_i]] = _i;
  }

  LOG_D << "Class " << className << " compiled: " << classAttrs.size() << " attributes";

  return true;
}

bool Compiler::CompileProperty(StmtConstPtr stmt) {
  // Property members are classified inside CompileClass; a Property statement
  // reaching the statement dispatch is outside any class body.
  CHECK_IF_NULL(stmt);
  const auto &propStmt = stmt->stmt.Property;
  std::string name = propStmt.name != nullptr && propStmt.name->expr.Name.identifier != nullptr
                       ? *propStmt.name->expr.Name.identifier
                       : "?";
  frontend::RaiseFrontendFatal(parser_->filename(), stmt->lineStart, stmt->columnStart, 1,
                               "property '" + name + "' is only valid inside a class body");
  return false;
}

}  // namespace compiler
}  // namespace lang
