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

// Assignment and function statements: CompileAssign/MultiAssign/
// AugAssign/Return/Graph/JitCallFunction/Function/AnonFunc, extracted
// verbatim from compiler.cc.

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
#include <cmath>
#include <cstdlib>
#include <memory>
#include <filesystem>

#define TO_STR(s) #s
#define INSTRUCTION(I) TO_STR(I),

namespace lang {
namespace compiler {

bool Compiler::CompileAssign(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Assign) {
    return false;
  }
  if (std::getenv("AL_UV_DEBUG") != nullptr && stmt->stmt.Assign.target->type == ExprType_Name) {
    std::fprintf(stderr, "[UVDBG] assign-target %s in code=%s\n",
                 stmt->stmt.Assign.target->expr.Name.identifier->c_str(), CurrentCode().name.c_str());
  }
  // Analysis mode records the initializer's inferred type for tooling
  // (annotated declarations are skipped -- the annotation states the type).
  RecordInferredType(stmt->stmt.Assign.target, stmt->stmt.Assign.value, stmt->stmt.Assign.typeName != nullptr);
  // Handle target.
  const auto &target = stmt->stmt.Assign.target;
  const auto lineno = target->lineStart;
  int targetColLen = target->columnEnd - target->columnStart;
  if (targetColLen < 1) {
    targetColLen = 1;
  }

  // Pre-mark a module-scope intrinsic-named target as user-assigned BEFORE
  // compiling the RHS so a forward-referenced RHS lookup (e.g. 'sum = sum + n')
  // picks LoadLocal instead of LoadIntrin (which would push the builtin sum()
  // intrinsic slot and break the binary op). A block-level assignment does not
  // pre-mark: its builtin shadow is block-scoped (a fresh slot, restored at
  // block exit), not a module binding, and the pre-mark would defeat that.
  if (target->type == ExprType_Name && CurrentCode().type == CodeModule && !InsideBlockScope()) {
    const auto &tname = *target->expr.Name.identifier;
    auto tindex = FindSymbolIndex(tname);
    if (tindex >= 0 && tindex < intrinsicSize_) {
      moduleScopeShadowedIntrinsics_.insert(tindex);
    }
  } else if (target->type == ExprType_Name && CurrentCode().type != CodeModule) {
    const auto &tname = *target->expr.Name.identifier;
    auto gidx = FindGlobalSymbolIndex(tname);
    if (gidx != -1 && gidx < intrinsicSize_) {
      functionShadowedIntrinsics_.insert(tname);
    }
  }

  // Pre-bind the assignment target as a local BEFORE compiling the RHS when
  // this statement creates the local (assignment creates a local;
  // locals are function-scoped per 3.4). A self-referencing RHS - e.g.
  // 'mk = function() { ... mk() ... }' - must resolve the target to the new
  // local slot, both for direct recursion and for closures created inside
  // the RHS; without the pre-bind those references fall through to module
  // scope (silent wrong binding when a module symbol of the same name
  // exists, NameError otherwise). Skipped when the name was already read
  // from an outer scope (the read-then-write compile error below must
  // stay) and for const declarations (their create path marks the const
  // flag).
  if (target->type == ExprType_Name && !stmt->stmt.Assign.isConst && CurrentCode().type == CodeFunction &&
      !UseDictAccess() && !externDeclaredNames_.count(*target->expr.Name.identifier)) {
    const auto &preName = *target->expr.Name.identifier;
    if (std::getenv("AL_UV_DEBUG") != nullptr && preName == "total") {
      std::fprintf(stderr, "[UVDBG] prebind-block reached code=%s parentClass=%zu\n", CurrentCode().name.c_str(),
                   CurrentCode().parentClassCodeIndex);
    }
    // A method-scope name that resolves as a class attribute is stored
    // through the implicit this (CompileAssign's class-attr branch and
    // CompileName's implicit-this read) - pre-binding it as a local would
    // hijack both the RHS read and the store away from the instance.
    bool isClassAttrTarget = false;
    if (CurrentCode().parentClassCodeIndex > 0) {
      size_t classIdx = CurrentCode().parentClassCodeIndex;
      if (classIdx < codes_.size() && codes_[classIdx].type == CodeClass &&
          codes_[classIdx].classAttrNames.count(preName) > 0) {
        bool shadowedByParam = false;
        for (const auto &argName : CurrentCode().argNames) {
          if (argName == preName) {
            shadowedByParam = true;
            break;
          }
        }
        isClassAttrTarget = !shadowedByParam;
      }
    }
    if (std::getenv("AL_UV_DEBUG") != nullptr && preName == "total") {
      std::fprintf(stderr, "[UVDBG] prebind-check %s code=%s parentClass=%zu isAttr=%d local=%zd outer=%d wasRead=%d\n",
                   preName.c_str(), CurrentCode().name.c_str(), CurrentCode().parentClassCodeIndex,
                   (int)isClassAttrTarget, FindSymbolIndex(preName), (int)IsOuterScopeSymbol(preName),
                   (int)OuterNameWasRead(preName));
    }
    // Pre-bind only when NOTHING in the enclosing scope chain binds the
    // name (closure/function scopes, class scopes, module scope): a chain
    // hit means the assignment stores through that binding - upvalue
    // (class-attr via this / parent local) or module (with the read-then-
    // write guard) - and must keep its legacy resolution, while a full miss
    // is a truly new local whose slot must exist before the RHS compiles
    // (self-referencing closures resolve through it).
    size_t preChainCodeIndex = 0;
    int preChainDepth = 0;
    ssize_t preChainIdx = FindSymbolInScopeChain(preName, preChainCodeIndex, preChainDepth);
    // A DIRECT RHS read of the target (in this scope, not inside a nested
    // function body) keeps the legacy flow: the read must resolve through
    // the scope chain and mark the read-then-write guard, which a pre-bound
    // local would hijack. A module-scope hit does not block by itself: the
    // local shadows the module binding and the closure's reads
    // capture the local, which is exactly the self-referencing-closure
    // contract; only a direct read mixes the two scopes and needs the old
    // resolution + compile error.
    bool rhsDirectRead = ExprDirectlyReadsName(stmt->stmt.Assign.value, preName);
    if (!isClassAttrTarget && !rhsDirectRead && (preChainIdx == -1 || preChainDepth == 0) &&
        FindSymbolIndex(preName) == -1 && !IsOuterScopeSymbol(preName) && !OuterNameWasRead(preName)) {
      RegisterBlockOwned(AddSymbol(preName));
      CurrentCode().localDeclNames.insert(preName);
      preBoundAssignTargets_[preName] += 1;
    }
  }

  // Anonymous-function holder name: an anonymous function literal assigned
  // to a simple local name takes the holder as its code name (consumed by
  // the function compiler below). The body's read of the holder then
  // denotes the running closure instead of capturing the enclosing binding,
  // and the holder registration feeds the nested capture-cycle check.
  if (target->type == ExprType_Name && stmt->stmt.Assign.value != nullptr &&
      stmt->stmt.Assign.value->type == ExprType_AnonFunc) {
    pendingAnonHolderName_ = *target->expr.Name.identifier;
  }

  // Handle value first (push to stack)
  CallExprHandler(stmt->stmt.Assign.value);
  pendingAnonHolderName_.clear();

  // Track class aliases: if target is a name and value is a class name (NameExpr referencing declared class)
  if (target->type == ExprType_Name && stmt->stmt.Assign.value != nullptr &&
      stmt->stmt.Assign.value->type == ExprType_Name) {
    const auto &targetName = *target->expr.Name.identifier;
    const auto &valueName = *stmt->stmt.Assign.value->expr.Name.identifier;
    // Check if value is a declared class name
    if (declaredClasses_.count(valueName) > 0) {
      aliasToClass_[targetName] = valueName;
      LOG_D << "Track class alias: " << targetName << " -> " << valueName;
    }
  }

  // Handle target based on type
  if (target->type == ExprType_Name) {
    // Regular variable assignment: name = value
    const auto &targetName = *target->expr.Name.identifier;

    // A 'const' declaration must create its own binding: redeclaring an
    // existing name as const would silently keep it mutable.
    if (stmt->stmt.Assign.isConst && FindSymbolIndex(targetName) != -1 && !IsOuterScopeSymbol(targetName)) {
      frontend::RaiseFrontendFatal(parser_->filename(), lineno, target->columnStart, targetColLen,
                                   "const declaration of '" + targetName + "' conflicts with an existing variable");
    }

    // But exclude symbols from outer scopes that were added for closure access
    auto localIndex = FindSymbolIndex(targetName);
    // A block-level assignment to a builtin-function name shadows the builtin
    // with a fresh block-scoped slot instead of overwriting the builtin preset
    // slot: the builtin must recover at block exit (block scoping). A name the
    // module scope already rebound keeps its module binding: the block
    // assignment assigns through (an existing binding is never shadowed).
    if (localIndex >= 0 && localIndex < static_cast<ssize_t>(intrinsicSize_) && CurrentCode().type == CodeModule &&
        InsideBlockScope() && moduleScopeShadowedIntrinsics_.count(localIndex) == 0) {
      const ssize_t shadowIdx = AddSymbolForceNew(targetName);
      RegisterBlockOwned(shadowIdx, localIndex);
      CurrentCode().localDeclNames.insert(targetName);
      localIndex = shadowIdx;
    }
    // A class-attribute name interned by an earlier member READ (LoadAttr/
    // StoreAttr offsets share the pool but own no frame slot) is not a local:
    // the bare write must keep storing through the implicit this,
    // not hijack the interned entry as a StoreLocal target. A real local
    // (parameter, assignment, for-in element, pre-bind) keeps its slot.
    if (localIndex != -1 && CurrentCode().localDeclNames.count(targetName) == 0) {
      size_t attrClassIdx = CurrentCode().parentClassCodeIndex;
      if (attrClassIdx > 0 && attrClassIdx < codes_.size() && codes_[attrClassIdx].type == CodeClass &&
          codes_[attrClassIdx].classAttrNames.count(targetName) > 0) {
        bool shadowedByParam = false;
        for (const auto &argName : CurrentCode().argNames) {
          if (argName == targetName) {
            shadowedByParam = true;
            break;
          }
        }
        if (!shadowedByParam) {
          localIndex = -1;
        }
      }
    }
    if (localIndex != -1 && !IsOuterScopeSymbol(targetName)) {
      // A const binding rejects every later store.
      if (IsSymbolConst(CurrentCodeIndex(), localIndex)) {
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, target->columnStart, targetColLen,
                                     "cannot assign to constant '" + targetName + "'");
      }
      // A variable's annotation constrains EVERY assignment, not just the
      // initializer -- a plain reassign must satisfy the stored annotation.
      {
        auto &cd = CurrentCode();
        if (static_cast<size_t>(localIndex) < cd.varAnnotations.size() &&
            !cd.varAnnotations[localIndex].baseType.empty()) {
          ValidateTypeAnnotation(targetName, static_cast<size_t>(localIndex), stmt->stmt.Assign.value,
                                 cd.varAnnotations[localIndex]);
        }
      }
      // Postfix annotation on an EXISTING variable ('a = "s" : int')
      // re-annotates it: the value must satisfy the new annotation first.
      if (stmt->stmt.Assign.typeName != nullptr) {
        const auto symIdx = static_cast<size_t>(localIndex);
        TypeAnnotation ann;
        bool baseLegal = true;
        std::string guide, badName;
        ConstType vt = ResolveTypeAnnotation(stmt->stmt.Assign.typeName, ann, baseLegal, guide, badName);
        RecordTypeExpr(stmt->stmt.Assign.typeName);
        if (!baseLegal) {
          frontend::RaiseFrontendFatal(parser_->filename(), stmt->stmt.Assign.typeName->lineStart,
                                       stmt->stmt.Assign.typeName->columnStart, 1, AnnotationNameError(badName, guide));
        }
        auto &cd = CurrentCode();
        if (symIdx >= cd.varTypes.size()) {
          cd.varTypes.resize(symIdx + 1, End);
        }
        cd.varTypes[symIdx] = vt;
        if (symIdx >= cd.varAnnotations.size()) {
          cd.varAnnotations.resize(symIdx + 1);
        }
        cd.varAnnotations[symIdx] = ann;
        if (vt != End) {
          ValidateTypeAnnotation(targetName, symIdx, stmt->stmt.Assign.value, ann);
        }
      }
      InstCall call = {.inst = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal,
                       .offset = localIndex,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      LOG_D << "name: " << targetName << ", local store index: " << call.offset << (UseDictAccess() ? " (dict)" : "");
      CurrentCode().localDeclNames.insert(targetName);
      NoteModuleFuncRebind(targetName);
      AddInstruction(call);
      // A statement-level assignment assigns the binding for real: the
      // maybe-unassigned flag from a bare-name declaration lifts here.
      ClearNameMaybeUnassigned(targetName);
      auto preIt = preBoundAssignTargets_.find(targetName);
      if (preIt != preBoundAssignTargets_.end()) {
        preIt->second -= 1;
        if (preIt->second <= 0) {
          preBoundAssignTargets_.erase(preIt);
        }
      }
      return true;
    }

    // Check if this is a closure variable (defined in parent scope)
    size_t foundCodeIndex;
    int depth;
    auto scopeIndex = FindSymbolInScopeChain(targetName, foundCodeIndex, depth);

    if (scopeIndex != -1 && depth > 0) {
      // Check if the found scope is a class -- class attributes are on the object instance,
      // accessible via this.attr, not as upvalues (init frame is temporary and destroyed).
      if (codes_[foundCodeIndex].type == CodeClass) {
        ssize_t thisIndex = FindSymbolIndex("this");
        InstType thisLoadInst;
        ssize_t thisLoadOffset;
        if (thisIndex != -1) {
          thisLoadInst = Inst_LoadLocal;
          thisLoadOffset = thisIndex;
        } else {
          // Nested function: 'this' is not a local symbol, capture it as an upvalue.
          size_t thisCodeIndex;
          int thisDepth;
          auto thisScopeIndex = FindSymbolInScopeChain("this", thisCodeIndex, thisDepth);
          if (thisScopeIndex != -1) {
            thisLoadInst = Inst_LoadUpvalue;
            thisLoadOffset = UpvalueIndexForName("this");
            PropagateFreeVar("this", thisDepth, thisScopeIndex, thisCodeIndex, false);
          } else {
            thisLoadInst = Inst_End;
            thisLoadOffset = -1;
          }
        }
        if (thisLoadInst != Inst_End) {
          // Accessor-body same-name bypass FIRST (before the branch's own
          // receiver load): the property's own setter writes its backing
          // slot directly; value is already on the stack.
          if (CompileAccessorSelfAccess(foundCodeIndex, targetName, true, lineno, target->columnStart, targetColLen)) {
            return true;
          }
          // Value is already on stack from CallExprHandler above.
          // Stack: [..., value]
          // Load 'this' object
          InstCall loadThis = {.inst = thisLoadInst,
                               .offset = thisLoadOffset,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
          AddInstruction(loadThis);
          // Store attribute: this.attr = value
          ssize_t attrIndex = AddSymbol(targetName);
          // Record flat attr index (foundCodeIndex is the class code index).
          // Accessor names stay off the flat map outside their own body.
          if (FlatAttrRegistrationAllowed(foundCodeIndex, targetName)) {
            auto _flatIter = codes_[foundCodeIndex].attrNameToFlatIndex.find(targetName);
            if (_flatIter != codes_[foundCodeIndex].attrNameToFlatIndex.end()) {
              codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                      _flatIter->second);
            } else {
              ssize_t _flatPoolIdx = FindStringPoolIndex(symbolPool(foundCodeIndex), targetName);
              if (_flatPoolIdx != -1) {
                codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                        static_cast<size_t>(_flatPoolIdx));
              }
            }
          }
          MarkClassAttrRef(targetName);
          InstCall storeAttr = {.inst = Inst_StoreAttr,
                                .offset = attrIndex,
                                .lineno = lineno,
                                .colStart = target->columnStart,
                                .colLen = targetColLen};
          AddInstruction(storeAttr);
          LOG_D << "class attr assign via this." << targetName << " (depth " << depth << ")";
          return true;
        }
      }
    }

    // Check if name was declared with 'extern' -- store to nearest enclosing scope
    if (externDeclaredNames_.count(targetName)) {
      EmitExternStore(targetName, lineno, target->columnStart, targetColLen);
      return true;
    }

    // Assignment to an outer-scope name without 'extern' creates a new local
    // (reads auto-resolve through the scope chain, writes never
    // propagate implicitly). Only an 'extern' declaration turns the store into
    // StoreUpvalue/StoreGlobal.

    // New variable assignment (not yet in symbol pool)
    {
      Inst instType = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal;
      const auto newOffset =
        (localIndex == -1 ? static_cast<ssize_t>(symbolPool(CurrentCodeIndex()).size()) : localIndex);
      InstCall call = {.inst = instType,
                       .offset = newOffset,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      if (localIndex == -1) {  // Not used before.
        if (CurrentCode().type == CodeFunction && OuterNameWasRead(targetName)) {
          frontend::RaiseFrontendFatal(parser_->filename(), lineno, target->columnStart, targetColLen,
                                       "assignment to '" + targetName + "' creates a local, but an outer '" +
                                         targetName + "' was read earlier in this scope; declare 'extern " +
                                         targetName + "' to write the outer variable");
        }
        localIndex = AddSymbol(targetName);
        RegisterBlockOwned(localIndex);
        if (stmt->stmt.Assign.isConst) {
          MarkSymbolConst(CurrentCodeIndex(), localIndex);
        }
        // If a prior CompileName read (e.g. in RHS expr like 'i = i + 1') marked
        // this name as an outer scope symbol via PropagateFreeVar, clear that flag
        // so subsequent reads find the newly-created local instead.
        {
          auto &idxMap = outerScopeSymbolIndex_.back();
          if (idxMap.count(targetName) > 0) {
            idxMap.erase(targetName);
          }
        }
      }
      // Store type annotation from 'a : int = value' or 'a : list[str] = value'.
      // A postfix annotation on an EXISTING variable re-annotates it: the value
      // must satisfy the new annotation before the constraint flips.
      if (stmt->stmt.Assign.typeName != nullptr) {
        const auto symIdx = static_cast<size_t>(localIndex);
        TypeAnnotation ann;
        bool baseLegal = true;
        std::string guide, badName;
        ConstType vt = ResolveTypeAnnotation(stmt->stmt.Assign.typeName, ann, baseLegal, guide, badName);
        RecordTypeExpr(stmt->stmt.Assign.typeName);
        if (!baseLegal) {
          frontend::RaiseFrontendFatal(parser_->filename(), stmt->stmt.Assign.typeName->lineStart,
                                       stmt->stmt.Assign.typeName->columnStart, 1, AnnotationNameError(badName, guide));
        }
        auto &cd = CurrentCode();
        if (symIdx >= cd.varTypes.size()) {
          cd.varTypes.resize(symIdx + 1, End);
        }
        cd.varTypes[symIdx] = vt;
        if (symIdx >= cd.varAnnotations.size()) {
          cd.varAnnotations.resize(symIdx + 1);
        }
        cd.varAnnotations[symIdx] = ann;
        // Compile-time type annotation validation
        if (vt != End) {
          ValidateTypeAnnotation(targetName, symIdx, stmt->stmt.Assign.value, ann);
        }
      }
      LOG_D << "name: " << targetName << ", index: " << call.offset;
      CurrentCode().localDeclNames.insert(targetName);
      NoteModuleFuncRebind(targetName);
      AddInstruction(call);
      ClearNameMaybeUnassigned(targetName);
    }
    return true;
  } else if (target->type == ExprType_Subscript) {
    // Subscript assignment: arr[index] = value
    // Stack order for InstStoreSubscript: [value, array, index] with index on top
    const auto &entity = target->expr.Subscript.entity;
    const auto &index = target->expr.Subscript.index;

    // Value is already on stack
    // Push array object
    CallExprHandler(entity);
    // Push index
    CallExprHandler(index);
    // Store subscript
    InstCall storeSubscript = {.inst = Inst_StoreSubscript,
                               .offset = 0,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
    AddInstruction(storeSubscript);
    LOG_D << "Store subscript: arr[index] = value";
    return true;
  } else if (target->type == ExprType_Attribute) {
    // Attribute assignment: obj.attr = value or this.attr = value
    // Stack order for InstStoreAttr: [value, object] with object on top
    const auto &entity = target->expr.Attribute.entity;
    const auto &attr = target->expr.Attribute.attribute;

    if (entity->type == ExprType_Name) {
      const auto &entityName = *entity->expr.Name.identifier;

      // Private access check: block assignment to _-prefix members from outside
      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        std::string privErrorMsg;
        if (IsPrivateAccess(entityName, attrName, privErrorMsg)) {
          frontend::RaiseFrontendFatal(parser_->filename(), lineno, target->columnStart, 1, privErrorMsg);
        }
      }

      // Value is already on stack from CallExprHandler(stmt->stmt.Assign.value) above
      // Stack: [..., value]

      // Three-tier entity resolution (mirrors CompileAttribute for cross-module access)
      bool entityLoaded = false;

      // 1. Try local symbol pool. Only a declared local owns a frame slot;
      // attribute-name strings interned for LoadAttr/StoreAttr offsets share
      // the pool but are not locals.
      ssize_t localIndex = FindRealLocalIndex(entityName);
      if (localIndex != -1) {
        InstCall loadEntity = {.inst = Inst_LoadLocal,
                               .offset = localIndex,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
        AddInstruction(loadEntity);
        entityLoaded = true;
      }

      // 2. Try global symbol pool (for module namespace objects stored as globals).
      // Attribute-first for bare member writes too: a class
      // member of the enclosing class skips this tier -- an intrinsic head
      // slot of the same name (attr 'input' vs builtin input()) must not
      // turn the store receiver into a bogus LoadGlobal.
      if (!entityLoaded && !IsEnclosingClassMember(entityName)) {
        ssize_t globalIndex = FindGlobalSymbolIndex(entityName);
        if (globalIndex != -1) {
          InstCall loadEntity = {.inst = Inst_LoadGlobal,
                                 .offset = globalIndex,
                                 .lineno = lineno,
                                 .colStart = target->columnStart,
                                 .colLen = targetColLen};
          AddInstruction(loadEntity);
          entityLoaded = true;
        }
      }

      // 3. Try scope chain (for namespace objects from enclosing scopes / upvalues / class attrs)
      if (!entityLoaded) {
        size_t foundCodeIndex;
        int depth;
        auto scopeChainIndex = FindSymbolInScopeChain(entityName, foundCodeIndex, depth);
        if (scopeChainIndex != -1 && depth > 0) {
          // Check if the found scope is a class -- class attributes are on the object instance,
          // accessible via this.attr, not as upvalues (init frame is temporary and destroyed).
          if (codes_[foundCodeIndex].type == CodeClass) {
            ssize_t thisIndex = FindSymbolIndex("this");
            if (thisIndex != -1) {
              InstCall loadThis = {.inst = Inst_LoadLocal,
                                   .offset = thisIndex,
                                   .lineno = lineno,
                                   .colStart = target->columnStart,
                                   .colLen = targetColLen};
              AddInstruction(loadThis);
              ssize_t attrIndex = AddSymbol(entityName);
              MarkClassAttrRef(entityName);
              InstCall loadAttr = {.inst = Inst_LoadAttr,
                                   .offset = attrIndex,
                                   .lineno = lineno,
                                   .colStart = target->columnStart,
                                   .colLen = targetColLen};
              AddInstruction(loadAttr);
              entityLoaded = true;
            }
          }
          if (!entityLoaded) {
            ssize_t upvalIndex = UpvalueIndexForName(entityName);
            PropagateFreeVar(entityName, depth, scopeChainIndex, foundCodeIndex, false);
            InstCall loadEntity = {.inst = Inst_LoadUpvalue,
                                   .offset = upvalIndex,
                                   .lineno = lineno,
                                   .colStart = target->columnStart,
                                   .colLen = targetColLen};
            AddInstruction(loadEntity);
            entityLoaded = true;
          }
        }
      }

      if (!entityLoaded) {
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, target->columnStart, 1,
                                     "'" + entityName + "' not defined");
      }

      // Now stack: [..., value, object]

      // Store attribute
      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        ssize_t attrIndex = AddSymbol(attrName);
        if (entity->type == ExprType_Name && *entity->expr.Name.identifier == "this") {
          size_t _classIdx = CurrentCode().parentClassCodeIndex;
          if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass) {
            if (CompileAccessorSelfAccess(_classIdx, attrName, true, lineno, target->columnStart, targetColLen)) {
              return true;
            }
            if (FlatAttrRegistrationAllowed(_classIdx, attrName)) {
              auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(attrName);
              if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
                codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                        _flatIter->second);
              } else {
                ssize_t _flatPoolIdx = FindStringPoolIndex(symbolPool(_classIdx), attrName);
                if (_flatPoolIdx != -1) {
                  codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                          static_cast<size_t>(_flatPoolIdx));
                }
              }
            }
          }
        }
        // Only a this.attr store marks the name as a class-attr reference;
        // marking attr names of arbitrary receivers (parent.child = ...) would
        // demote same-named locals to deferred dynamic loads afterwards.
        if (entity->type == ExprType_Name && *entity->expr.Name.identifier == "this") {
          MarkClassAttrRef(attrName);
        }
        InstCall storeAttr = {.inst = Inst_StoreAttr,
                              .offset = attrIndex,
                              .lineno = lineno,
                              .colStart = target->columnStart,
                              .colLen = targetColLen};
        AddInstruction(storeAttr);
        LOG_D << "Store " << entityName << "." << attrName;
        return true;
      }
    } else {
      // Entity is not a simple Name - could be attribute chain, subscript result, etc.
      // Handle nested attribute like obj.attr1.attr2 = value
      // Value is already on stack
      CallExprHandler(entity);  // Load the object
      // Stack: [..., value, object]
      if (attr->type == ExprType_Name) {
        const auto &attrName = *attr->expr.Name.identifier;
        ssize_t attrIndex = AddSymbol(attrName);
        if (entity->type == ExprType_Name && *entity->expr.Name.identifier == "this") {
          {
            size_t _classIdx = CurrentCode().parentClassCodeIndex;
            if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass &&
                FlatAttrRegistrationAllowed(_classIdx, attrName)) {
              auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(attrName);
              if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
                codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                        _flatIter->second);
              } else {
                ssize_t _flatPoolIdx = FindStringPoolIndex(symbolPool(_classIdx), attrName);
                if (_flatPoolIdx != -1) {
                  codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                          static_cast<size_t>(_flatPoolIdx));
                }
              }
            }
          }
          MarkClassAttrRef(attrName);
        }
        InstCall storeAttr = {.inst = Inst_StoreAttr,
                              .offset = attrIndex,
                              .lineno = lineno,
                              .colStart = target->columnStart,
                              .colLen = targetColLen};
        AddInstruction(storeAttr);
        LOG_D << "Store nested attribute: " << attrName;
        return true;
      }
    }
  }

  frontend::RaiseFrontendFatal(
    parser_->filename(), lineno, target->columnStart, targetColLen,
    "unsupported assignment target " + ToString(target) + ": slice assignment is not supported");
}

bool Compiler::CompileMultiAssign(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_MultiAssign) {
    return false;
  }

  auto &multi = stmt->stmt.MultiAssign;
  const auto lineno = stmt->lineStart;
  int stmtColLen = stmt->columnEnd - stmt->columnStart;
  if (stmtColLen < 1) {
    stmtColLen = 1;
  }

  // Analysis mode: a list-literal RHS with matching arity records each
  // name target's element type.
  if (recordTypes_ && multi.value != nullptr && multi.value->type == ExprType_List &&
      multi.value->expr.List.len == multi.targetsLen) {
    for (size_t i = 0; i < multi.targetsLen; ++i) {
      if (multi.targets[i] != nullptr && multi.targets[i]->type == ExprType_Name) {
        RecordInferredType(multi.targets[i], multi.value->expr.List.values[i], false);
      }
    }
  }

  // 1. Compile RHS (pushes list onto stack). A list literal with one element
  // per target names each target as the holder of an anonymous function
  // literal at the same position, exactly like a single-target assignment.
  if (multi.value->type == ExprType_List && multi.value->expr.List.len == multi.targetsLen) {
    CompileListWithHolders(multi.value, multi.targets);
  } else {
    CallExprHandler(multi.value);
  }

  // 2. Store to temp variable
  std::string tempName = "__tmp_multi_assign";
  ssize_t tempIndex = FindSymbolIndex(tempName);
  if (tempIndex == -1) {
    tempIndex = AddSymbol(tempName);
  }

  Inst instType = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal;
  Inst loadInstType = UseDictAccess() ? Inst_LoadName : Inst_LoadLocal;

  {
    InstCall store = {
      .inst = instType, .offset = tempIndex, .lineno = lineno, .colStart = stmt->columnStart, .colLen = stmtColLen};
    AddInstruction(store);
  }

  // 3. For each target, load temp[i] and store to target
  for (size_t i = 0; i < multi.targetsLen; ++i) {
    // Load temp list
    InstCall load = {
      .inst = loadInstType, .offset = tempIndex, .lineno = lineno, .colStart = stmt->columnStart, .colLen = stmtColLen};
    AddInstruction(load);

    // Push index i as constant
    std::string idxStr = std::to_string(i);
    ssize_t constIdx = FindConstantIndex(idxStr, ConstType_int);
    if (constIdx == -1) {
      constIdx = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size());
      Constant idxConst;
      idxConst.type = ConstType_int;
      idxConst.value.int_ = static_cast<int64_t>(i);
      constantPool(CurrentCodeIndex()).emplace_back(idxConst);
    }
    InstCall loadIdx = {.inst = Inst_LoadConst,
                        .offset = constIdx,
                        .lineno = lineno,
                        .colStart = stmt->columnStart,
                        .colLen = stmtColLen};
    AddInstruction(loadIdx);

    // Load subscript: list[i]
    InstCall loadSub = {
      .inst = Inst_LoadSubscript, .offset = 0, .lineno = lineno, .colStart = stmt->columnStart, .colLen = stmtColLen};
    AddInstruction(loadSub);

    // Store to target
    ExprConstPtr target = multi.targets[i];
    if (target->type == ExprType_Name) {
      const auto &name = *target->expr.Name.identifier;
      ssize_t symIdx = FindSymbolIndex(name);
      // A block-level assignment to a builtin-function name shadows the
      // builtin with a fresh block-scoped slot instead of overwriting the
      // builtin preset slot: the builtin must recover at block exit. A name
      // the module scope already rebound keeps its module binding.
      if (symIdx >= 0 && symIdx < static_cast<ssize_t>(intrinsicSize_) && CurrentCode().type == CodeModule &&
          InsideBlockScope() && moduleScopeShadowedIntrinsics_.count(symIdx) == 0) {
        const ssize_t shadowIdx = AddSymbolForceNew(name);
        RegisterBlockOwned(shadowIdx, symIdx);
        CurrentCode().localDeclNames.insert(name);
        symIdx = shadowIdx;
      }
      bool hasAnn = false;
      if (symIdx == -1 && externDeclaredNames_.count(name) > 0 && CurrentCode().type == CodeFunction) {
        // extern-declared target with no local slot: route the store to the
        // enclosing binding (upvalue or module global), exactly like the
        // plain assign path. Storing into a freshly created local here would
        // silently drop the write and leave the outer variable untouched.
        EmitExternStore(name, lineno, target->columnStart,
                        target->columnEnd > target->columnStart ? target->columnEnd - target->columnStart : 1);
        lastInst_ = CurrentCode().insts.back();
        continue;
      }
      if (symIdx == -1) {
        if (CurrentCode().type == CodeFunction && OuterNameWasRead(name)) {
          frontend::RaiseFrontendFatal(
            parser_->filename(), lineno, target->columnStart, target->columnEnd - target->columnStart,
            "multiple assignment to '" + name + "' creates a local, but an outer '" + name +
              "' was read earlier in this scope; declare 'extern " + name + "' to write the outer variable");
        }
        symIdx = AddSymbol(name);
        CurrentCode().localDeclNames.insert(name);
        NoteModuleFuncRebind(name);
        RegisterBlockOwned(symIdx);
        if (multi.isConst) {
          MarkSymbolConst(CurrentCodeIndex(), symIdx);
        }
        // Handle type annotation for new variables -- same resolution and
        // legality rules as every other annotation site (ResolveTypeAnnotation
        // validates all names in the tree and builds nested paramAnnotations).
        ExprConstPtr typeAnn =
          (multi.typeAnnotations != nullptr && i < multi.targetsLen) ? multi.typeAnnotations[i] : nullptr;
        if (typeAnn != nullptr) {
          ConstType vt = End;
          TypeAnnotation ann;
          bool baseLegal = true;
          std::string guide, badName;
          vt = ResolveTypeAnnotation(typeAnn, ann, baseLegal, guide, badName);
          RecordTypeExpr(typeAnn);
          if (!baseLegal) {
            frontend::RaiseFrontendFatal(parser_->filename(), typeAnn->lineStart, typeAnn->columnStart, 1,
                                         AnnotationNameError(badName, guide));
          }
          auto &cd = CurrentCode();
          if (static_cast<size_t>(symIdx) >= cd.varTypes.size()) {
            cd.varTypes.resize(symIdx + 1, End);
          }
          cd.varTypes[symIdx] = vt;
          if (static_cast<size_t>(symIdx) >= cd.varAnnotations.size()) {
            cd.varAnnotations.resize(symIdx + 1);
          }
          cd.varAnnotations[symIdx] = ann;
          hasAnn = true;
        }
      } else if (!IsOuterScopeSymbol(name)) {
        // A const binding rejects every later store, multi-assign included.
        if (IsSymbolConst(CurrentCodeIndex(), symIdx)) {
          frontend::RaiseFrontendFatal(parser_->filename(), lineno, target->columnStart,
                                       target->columnEnd - target->columnStart,
                                       "cannot assign to constant '" + name + "'");
        }
        // A stored annotation constrains every assignment, element stores
        // included -- same rule as the plain name-store path in CompileAssign.
        auto &cd = CurrentCode();
        if (static_cast<size_t>(symIdx) < cd.varAnnotations.size() && !cd.varAnnotations[symIdx].baseType.empty()) {
          hasAnn = true;
        }
      }
      // Compile-time element check: with a list-literal RHS, element i is the
      // same expression a plain 'name = element' assignment would get, so run
      // the same annotation validation on it (per-element caret points at the
      // offending element). Elements whose type cannot be inferred -- calls,
      // subscripts, un-annotated names -- are skipped, exactly like the plain
      // assign path; there is no runtime re-check there either.
      if (hasAnn && multi.value != nullptr && multi.value->type == ExprType_List && i < multi.value->expr.List.len) {
        ValidateTypeAnnotation(name, static_cast<size_t>(symIdx), multi.value->expr.List.values[i],
                               CurrentCode().varAnnotations[symIdx]);
      }
      InstCall store = {
        .inst = instType, .offset = symIdx, .lineno = lineno, .colStart = stmt->columnStart, .colLen = stmtColLen};
      NoteModuleFuncRebind(name);
      AddInstruction(store);
      // A multi-assign target assigns the binding for real: the
      // maybe-unassigned flag lifts here too.
      ClearNameMaybeUnassigned(name);
      lastInst_ = store;
    } else if (target->type == ExprType_Subscript) {
      // arr[index] = list[i]
      CallExprHandler(target->expr.Subscript.entity);
      CallExprHandler(target->expr.Subscript.index);
      InstCall storeSub = {.inst = Inst_StoreSubscript,
                           .offset = 0,
                           .lineno = lineno,
                           .colStart = stmt->columnStart,
                           .colLen = stmtColLen};
      AddInstruction(storeSub);
      lastInst_ = storeSub;
    } else if (target->type == ExprType_Attribute) {
      // obj.attr = list[i]
      const auto &maEntity = target->expr.Attribute.entity;
      CallExprHandler(maEntity);
      if (target->expr.Attribute.attribute->type == ExprType_Name) {
        const auto &attrName = *target->expr.Attribute.attribute->expr.Name.identifier;
        ssize_t attrIndex = AddSymbol(attrName);
        if (maEntity->type == ExprType_Name && *maEntity->expr.Name.identifier == "this") {
          {
            size_t _classIdx = CurrentCode().parentClassCodeIndex;
            if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass) {
              auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(attrName);
              if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
                codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                        _flatIter->second);
              } else {
                // attrNameToFlatIndex not yet populated (filled after all
                // methods at line 2591-2592). Use symbol pool index instead.
                ssize_t _flatPoolIdx = FindStringPoolIndex(symbolPool(_classIdx), attrName);
                if (_flatPoolIdx != -1) {
                  codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                          static_cast<size_t>(_flatPoolIdx));
                }
              }
            }
          }
          MarkClassAttrRef(attrName);
        }
        InstCall storeAttr = {.inst = Inst_StoreAttr,
                              .offset = attrIndex,
                              .lineno = lineno,
                              .colStart = stmt->columnStart,
                              .colLen = stmtColLen};
        AddInstruction(storeAttr);
        lastInst_ = storeAttr;
      } else {
        LOG_E << "Attribute name must be a Name expression in multi-assign";
        throw frontend::FrontendFatal("attribute name must be a Name expression in multi-assign");
      }
    } else {
      LOG_E << "Invalid target type in multi-assign: " << ToString(target);
      throw frontend::FrontendFatal("invalid target type in multi-assign: " + ToString(target));
    }
  }

  return true;
}

bool Compiler::CompileAugAssign(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_AugAssign) {
    return false;
  }

  const auto &target = stmt->stmt.AugAssign.target;
  const auto op = stmt->stmt.AugAssign.op;
  const auto &value = stmt->stmt.AugAssign.value;
  const auto lineno = stmt->lineStart;
  int targetColLen = target->columnEnd - target->columnStart;
  if (targetColLen < 1) {
    targetColLen = 1;
  }

  // Load current value of target
  CallExprHandler(target);

  // Load RHS value
  CallExprHandler(value);

  // Apply binary operation
  switch (op) {
    case OpId_Add: {
      InstCall call = {
        .inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_Sub: {
      InstCall call = {
        .inst = Inst_BinarySub, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_Mul: {
      InstCall call = {
        .inst = Inst_BinaryMul, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_Div: {
      InstCall call = {
        .inst = Inst_BinaryDiv, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_Mod: {
      InstCall call = {
        .inst = Inst_BinaryMod, .offset = 0, .lineno = lineno, .colStart = target->columnStart, .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_BitwiseAnd: {
      InstCall call = {.inst = Inst_BinaryBitwiseAnd,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_BitwiseOr: {
      InstCall call = {.inst = Inst_BinaryBitwiseOr,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_BitwiseXor: {
      InstCall call = {.inst = Inst_BinaryBitwiseXor,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_ShiftLeft: {
      InstCall call = {.inst = Inst_BinaryShiftLeft,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    case OpId_ShiftRight: {
      InstCall call = {.inst = Inst_BinaryShiftRight,
                       .offset = 0,
                       .lineno = lineno,
                       .colStart = target->columnStart,
                       .colLen = targetColLen};
      AddInstruction(call);
      break;
    }
    default: {
      LOG_E << "Unsupported augmented assignment operator: " << op;
      return false;
    }
  }

  // Store result back to target
  if (target->type == ExprType_Name) {
    const auto &name = *target->expr.Name.identifier;

    // Handle 'extern'-declared names -- store to nearest enclosing scope
    if (externDeclaredNames_.count(name)) {
      EmitExternStore(name, lineno, target->columnStart, targetColLen);
    } else {
      // Assignment to an outer-scope name without 'extern' creates a new
      // local -- augmented assignment behaves like plain assign.
      // A real local (e.g. a for-in element shadowing the attribute, spec
      // 5.2.2) keeps the augmented assignment on the local slot even when
      // an earlier member read registered the name in classAttrRefs_.
      if (!classAttrRefs_.empty() && classAttrRefs_.back().count(name) > 0 &&
          CurrentCode().localDeclNames.count(name) == 0) {
        // Class attribute augmented assignment: this.attr op= val
        // The read path (CallExprHandler) already resolved via CompileName
        // scope chain -> LoadLocal(this) + LoadAttr(name). Write back via StoreAttr.
        ssize_t thisIndex = FindSymbolIndex("this");
        if (thisIndex != -1) {
          size_t _accClassIdx = CurrentCode().parentClassCodeIndex;
          // Accessor-body same-name bypass: write the computed result
          // straight into the backing slot (binary result already on stack).
          if (_accClassIdx > 0 && _accClassIdx < codes_.size() && codes_[_accClassIdx].type == CodeClass &&
              CompileAccessorSelfAccess(_accClassIdx, name, true, lineno, target->columnStart, targetColLen)) {
            return true;
          }
          InstCall loadThis = {.inst = Inst_LoadLocal,
                               .offset = thisIndex,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
          AddInstruction(loadThis);
          ssize_t attrIndex = AddSymbol(name);
          if (_accClassIdx > 0 && _accClassIdx < codes_.size() && codes_[_accClassIdx].type == CodeClass &&
              FlatAttrRegistrationAllowed(_accClassIdx, name)) {
            auto _flatIter = codes_[_accClassIdx].attrNameToFlatIndex.find(name);
            if (_flatIter != codes_[_accClassIdx].attrNameToFlatIndex.end()) {
              codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                      _flatIter->second);
            }
          }
          InstCall storeAttr = {.inst = Inst_StoreAttr,
                                .offset = attrIndex,
                                .lineno = lineno,
                                .colStart = target->columnStart,
                                .colLen = targetColLen};
          AddInstruction(storeAttr);
          LOG_D << "class attr augassign via this." << name;
        } else {
          // Fallback: no 'this' available -- treat as local
          auto index = FindSymbolIndex(name);
          if (index == -1) {
            index = AddSymbol(name);
            CurrentCode().localDeclNames.insert(name);
            NoteModuleFuncRebind(name);
            RegisterBlockOwned(index);
          }
          InstCall storeLocal = {.inst = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal,
                                 .offset = index,
                                 .lineno = lineno,
                                 .colStart = target->columnStart,
                                 .colLen = targetColLen};
          AddInstruction(storeLocal);
        }
      } else {
        // Simple variable: StoreName (dict) or StoreLocal
        auto index = FindSymbolIndex(name);
        // A block-level augmented assignment to a builtin-function name
        // shadows the builtin with a fresh block-scoped slot instead of
        // overwriting the builtin preset slot: the builtin must recover at
        // block exit. The read half above already loaded the builtin; the
        // write half lands in the shadow slot and later reads in the block
        // see the shadowed value. A name the module scope already rebound
        // keeps its module binding.
        if (index >= 0 && index < static_cast<ssize_t>(intrinsicSize_) && CurrentCode().type == CodeModule &&
            InsideBlockScope() && moduleScopeShadowedIntrinsics_.count(index) == 0) {
          const ssize_t shadowIdx = AddSymbolForceNew(name);
          RegisterBlockOwned(shadowIdx, index);
          CurrentCode().localDeclNames.insert(name);
          index = shadowIdx;
        }
        if (index == -1) {
          // Create new local variable
          if (CurrentCode().type == CodeFunction && OuterNameWasRead(name)) {
            frontend::RaiseFrontendFatal(parser_->filename(), lineno, target->columnStart, targetColLen,
                                         "augmented assignment to '" + name + "' creates a local, but an outer '" +
                                           name + "' was read; declare 'extern " + name +
                                           "' to write the outer variable");
          }
          index = AddSymbol(name);
          CurrentCode().localDeclNames.insert(name);
          NoteModuleFuncRebind(name);
          RegisterBlockOwned(index);
          // If a prior CompileName read (for the augassign load path) marked
          // this name as an outer scope symbol via PropagateFreeVar, clear that
          // flag so subsequent reads find the newly-created local instead.
          auto &idxMap = outerScopeSymbolIndex_.back();
          if (idxMap.count(name) > 0) {
            idxMap.erase(name);
          }
          InstCall storeLocal = {.inst = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal,
                                 .offset = index,
                                 .lineno = lineno,
                                 .colStart = target->columnStart,
                                 .colLen = targetColLen};
          LOG_D << "augassign store (new local): " << name << ", index: " << storeLocal.offset
                << (UseDictAccess() ? " (dict)" : "");
          AddInstruction(storeLocal);
        } else {
          // A const binding rejects augmented assignment too.
          if (IsSymbolConst(CurrentCodeIndex(), index)) {
            frontend::RaiseFrontendFatal(parser_->filename(), lineno, target->columnStart, targetColLen,
                                         "cannot assign to constant '" + name + "'");
          }
          InstCall storeLocal = {.inst = UseDictAccess() ? Inst_StoreName : Inst_StoreLocal,
                                 .offset = index,
                                 .lineno = lineno,
                                 .colStart = target->columnStart,
                                 .colLen = targetColLen};
          LOG_D << "augassign store: " << name << ", index: " << storeLocal.offset
                << (UseDictAccess() ? " (dict)" : "");
          NoteModuleFuncRebind(name);
          AddInstruction(storeLocal);
        }
      }
    }
  } else if (target->type == ExprType_Attribute) {
    // Attribute: StoreAttr (need object on stack)
    const auto &obj = target->expr.Attribute.entity;
    const auto &attr = target->expr.Attribute.attribute;
    // Object should be loaded again for StoreAttr
    CallExprHandler(obj);
    if (attr->type == ExprType_Name) {
      const auto &attrName = *attr->expr.Name.identifier;
      ssize_t attrIndex = AddSymbol(attrName);
      if (obj->type == ExprType_Name && *obj->expr.Name.identifier == "this") {
        size_t _classIdx = CurrentCode().parentClassCodeIndex;
        if (_classIdx > 0 && _classIdx < codes_.size() && codes_[_classIdx].type == CodeClass) {
          if (CompileAccessorSelfAccess(_classIdx, attrName, true, lineno, target->columnStart, targetColLen)) {
            return true;
          }
          if (FlatAttrRegistrationAllowed(_classIdx, attrName)) {
            auto _flatIter = codes_[_classIdx].attrNameToFlatIndex.find(attrName);
            if (_flatIter != codes_[_classIdx].attrNameToFlatIndex.end()) {
              codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                      _flatIter->second);
            }
          }
        }
        MarkClassAttrRef(attrName);
      }
      InstCall storeAttr = {.inst = Inst_StoreAttr,
                            .offset = attrIndex,
                            .lineno = lineno,
                            .colStart = target->columnStart,
                            .colLen = targetColLen};
      AddInstruction(storeAttr);
    } else {
      LOG_E << "Attribute name must be a Name expression";
      return false;
    }
  } else if (target->type == ExprType_Subscript) {
    // Subscript target: arr[i] op= v expands to arr[i] = arr[i] op v
    // (compound-assignment and element-store semantics). The binary result
    // is on the stack; re-load the entity and index (same evaluation shape
    // as the Attribute branch above, which re-loads its object) and store.
    // Stack order for InstStoreSubscript: [value, entity, index].
    const auto &entity = target->expr.Subscript.entity;
    const auto &index = target->expr.Subscript.index;
    CallExprHandler(entity);
    CallExprHandler(index);
    InstCall storeSubscript = {.inst = Inst_StoreSubscript,
                               .offset = 0,
                               .lineno = lineno,
                               .colStart = target->columnStart,
                               .colLen = targetColLen};
    AddInstruction(storeSubscript);
    LOG_D << "augassign store subscript";
  } else {
    // Target whitelist (Name/Attribute/Subscript) exhausted: a
    // literal ("1 += 2") or call result ("f() += 1") is not a store
    // destination. The load+binary-op instructions for this statement were
    // already emitted above, so silently returning true would run the
    // target's side effects and drop the computed result. Reject at compile
    // time instead, aligned with plain assignment's invalid-target check.
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, target->columnStart, targetColLen,
                                 "invalid augmented-assignment target");
  }

  return true;
}

bool Compiler::CompileReturn(StmtConstPtr stmt) {
  lastStatementTerminated_ = true;
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Return) {
    return false;
  }
  // Module-level (top-level) code has no frame to return from: the runtime
  // used to treat the non-fused path as a halt with no diagnostics, so the
  // statement was rejected nowhere and silently ended the module. Compile
  // time rejects it instead; a module that needs early exit restructures
  // into a function.
  if (CurrentCode().type == CodeModule) {
    int moduleRetColLen = stmt->columnEnd - stmt->columnStart;
    if (moduleRetColLen < 1) {
      moduleRetColLen = 1;
    }
    frontend::RaiseFrontendFatal(parser_->filename(), stmt->lineStart, stmt->columnStart, moduleRetColLen,
                                 "'return' is not allowed at module top level; wrap the code in a function and "
                                 "call it instead");
  }
  // Evaluate the return expression WHILE the enclosing try handlers are still
  // active so that exceptions thrown by a yielding native call (e.g.
  // 'return socket.dnsResolve(bad_host)' whose resume throws DnsError) are
  // caught by the surrounding try/catch. Popping handlers before the
  // expression would leave the throw unhandled.
  const auto &returnVal = stmt->stmt.Return.value;
  const auto lineno = stmt->lineStart;
  const size_t exprStartIndex = CurrentCode().insts.size();
  if (returnVal != nullptr) {
    CallExprHandler(returnVal);
  }
  // If the expression compiled to exactly one LoadLocal, defer that load to
  // after the finally copies below: a finally body may mutate the local, and
  // the function must return the mutated value (finally runs last).
  // Computed expressions stay fixed on the stack -- re-evaluating them after
  // finally could double their side effects. Only deferred when some
  // enclosing try actually has a finally to run.
  auto &insts = CurrentCode().insts;
  // A walk that starts with an empty handled-set owns this exit path: the
  // set accumulates every layer the walk (and any exit statement compiled
  // inside its finally copies) leaves behind, and is cleared when the
  // outermost walk finishes so lexically later exits process every layer
  // fresh. A walk that starts inside a finally copy inherits the outer
  // walk's set and leaves it in place.
  const bool exitWalkFresh = exitHandledSeqs_.empty();
  bool anyFinallyToRun = false;
  for (const auto &layer : enclosingTries_) {
    if (layer.hasFinally && !TryLayerHandled(layer.seq) && layer.activeHandlers > 0) {
      anyFinallyToRun = true;
      break;
    }
  }
  ssize_t deferredLocalIndex = -1;
  if (returnVal != nullptr && anyFinallyToRun && insts.size() == exprStartIndex + 1 &&
      insts[exprStartIndex].inst == Inst_LoadLocal) {
    deferredLocalIndex = insts[exprStartIndex].offset;
    insts.pop_back();
  }
  // Leave every enclosing try, innermost first: pop the handlers that are
  // still live for that try, then inline its finally body so the finally
  // runs on this exit path too. activeHandlers is restored after the copy:
  // later statements of the try body stay lexically reachable (e.g.
  // 'if (c) { return ... }' followed by more statements) and their own exits
  // need the full count again. Inside the copy the count is zero, so a
  // return there neither re-inlines this try's finally nor pops its handlers
  // again (a return inside finally overrides the pending one).
  // Layers already exited on this path (this return itself sits inside such
  // a finally copy) are skipped: their handlers were popped and their
  // finally ran before this statement's bytecode executes - re-processing
  // them would inline the body twice and emit handler pops for a segment of
  // the VM handler stack that no longer holds them.
  // Walk by index with a fresh access per use: compiling a finally body may
  // itself compile a nested try, which pushes onto enclosingTries_ and can
  // reallocate the vector. An iterator or reference held across that call
  // would dangle (heap-use-after-free at compile time).
  const size_t walkDepth = enclosingTries_.size();
  for (size_t ti = walkDepth; ti-- > 0;) {
    if (TryLayerHandled(enclosingTries_[ti].seq)) {
      continue;
    }
    exitHandledSeqs_.push_back(enclosingTries_[ti].seq);
    const size_t liveHandlers = enclosingTries_[ti].activeHandlers;
    for (size_t i = 0; i < liveHandlers; ++i) {
      AddInstruction(
        {.inst = Inst_TryExit, .offset = 0, .lineno = stmt->lineStart, .colStart = stmt->columnStart, .colLen = 0});
    }
    if (enclosingTries_[ti].hasFinally && liveHandlers > 0) {
      enclosingTries_[ti].activeHandlers = 0;
      const auto &tryStmt = enclosingTries_[ti].tryStmt->stmt.Try;
      // The inlined copy runs in its own block scope, same as the copies
      // CompileTry emits: names the finally body creates die when it ends.
      PushBlockScope();
      const size_t capturedBeforeInlineFinally = SnapshotCapturedSlots();
      for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
        ++finallyBodyDepth_;
        CallStmtHandler(tryStmt.finallyBody[i]);
        --finallyBodyDepth_;
      }
      PopBlockScopeWithClear(capturedBeforeInlineFinally, stmt->lineStart, stmt->columnStart, false);
      enclosingTries_[ti].activeHandlers = liveHandlers;
    }
  }
  if (exitWalkFresh) {
    exitHandledSeqs_.clear();
  }
  if (deferredLocalIndex != -1) {
    AddInstruction({.inst = Inst_LoadLocal,
                    .offset = deferredLocalIndex,
                    .lineno = returnVal->lineStart,
                    .colStart = returnVal->columnStart,
                    .colLen = returnVal->columnEnd - returnVal->columnStart});
  }
  // Make return.
  int stmtColLen = stmt->columnEnd - stmt->columnStart;
  if (stmtColLen < 1) {
    stmtColLen = 1;
  }
  InstCall ret = {.inst = Inst_ReturnVal,
                  .offset = (returnVal != nullptr ? 0 : -1),  // offset is 0, means return value.
                                                              // offset is not 0, means return void.
                  .lineno = lineno,
                  .colStart = stmt->columnStart,
                  .colLen = stmtColLen};
  AddInstruction(ret);
  return true;
}

bool Compiler::CompileGraph(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Graph) {
    return false;
  }
  const auto &graphStmt = stmt->stmt.Graph;
  // Graph name.
  ExprConstPtr name = graphStmt.name;
  CHECK_IF_NULL(name);
  CHECK_IF_NULL(name->expr.Name.identifier);
  const auto graphName = *(name->expr.Name.identifier);
  const auto lineno = name->lineStart;
  // Nested graph definitions crash the graph executor at runtime (the
  // nested-call context is never wired): reject them at compile time with
  // the top-level promotion as the workaround.
  if (CurrentCode().type == CodeGraph) {
    frontend::RaiseFrontendFatal(
      parser_->filename(), lineno, name->columnStart,
      name->columnEnd > name->columnStart ? name->columnEnd - name->columnStart : 1,
      "nested graph definitions are not supported; define '" + graphName +
        "' at the top level and call it from the enclosing graph once graph context propagation lands");
  }
  // Insert graph name into the symbol table.
  auto graphSymIndex = FindGlobalSymbolIndex(graphName);
  if (graphSymIndex == -1) {  // Not used before.
    graphSymIndex = AddGlobalSymbol(graphName);
  }
  LOG_D << "graph name: " << graphName << ", index: " << graphSymIndex;

  int nameColLen = name->columnEnd - name->columnStart;
  if (nameColLen < 1) {
    nameColLen = 1;
  }
  InstCall defineGraph = {.inst = Inst_DefineGraph,
                          .offset = static_cast<ssize_t>(codes().size()),
                          .lineno = lineno,
                          .colStart = name->columnStart,
                          .colLen = nameColLen};
  AddInstruction(defineGraph);
  Code code{.type = CodeGraph, .name = graphName};
  code.sourceFile = filename_;
  // Push the graph.
  codeStack_.emplace(codes_.size());
  codes_.emplace_back(std::move(code));
  Code *graphCode = &codes_.back();
  // Graph parameters.
  LOG_D << "graph args len: " << graphStmt.argsLen;
  for (size_t i = 0; i < graphStmt.argsLen; ++i) {
    const auto &argStmt = graphStmt.args[i];
    LOG_D << "graph args[" << i << "]: " << ToString(argStmt);
    std::string argName;
    if (argStmt->type == StmtType_Expr && argStmt->stmt.Expr.value->type == ExprType_Name) {
      argName = *argStmt->stmt.Expr.value->expr.Name.identifier;
      LOG_D << "param: " << argName;
      graphCode->argNames.emplace_back(argName);
      graphCode->argDefaults.emplace_back(Constant());
    } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
               argStmt->stmt.Assign.value == nullptr && argStmt->stmt.Assign.typeName != nullptr) {
      // Bare annotated parameter (`name : type`): no default value.
      argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
      LOG_D << "param: " << argName;
      graphCode->argNames.emplace_back(argName);
      graphCode->argDefaults.emplace_back(Constant());
      RecordParamAnnotation(graphCode, argStmt->stmt.Assign.typeName, parser_->filename());
    } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
               argStmt->stmt.Assign.value->type == ExprType_Literal) {
      argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
      const auto &literal = argStmt->stmt.Assign.value->expr.Literal;
      const auto &defaultParam = *literal.value;
      LOG_D << "default param: " << argName << ": " << defaultParam;
      graphCode->argNames.emplace_back(argName);
      graphCode->argDefaults.emplace_back(Constant());
      RecordParamAnnotation(graphCode, argStmt->stmt.Assign.typeName, parser_->filename());
    } else {
      frontend::RaiseFrontendFatal(parser_->filename(), lineno, name->columnStart, 1, "invalid graph parameters.");
    }
    // Add graph arguments name at the front of symbol pool.
    auto index = FindSymbolIndex(argName);
    if (index == -1) {  // Not used before.
      LOG_D << "arg name: " << argName << ", offset: " << graphCode->symbols.size();
      index = AddSymbol(argName);
      graphCode->localDeclNames.insert(argName);
    } else {
      frontend::RaiseFrontendFatal(
        parser_->filename(), lineno, name->columnStart, 1,
        "invalid graph parameter[" + std::to_string(i) + "]: " + argName + ", already defined before.");
    }
    graphCode->argIndexes.emplace_back(index);
  }

  // Graph body.
  LOG_D << "graph body len: " << graphStmt.len;
  // Frame boundary for exception-handler bookkeeping (same rule as the
  // function boundary below): a graph compiled inside a try body must not
  // inherit the outer frame's live-handler state, or the graph's return
  // would emit TryExit instructions for the OUTER frame's handlers and
  // inline the outer frame's finally bodies into the graph's bytecode.
  size_t savedGraphTryDepth = tryDepth_;
  tryDepth_ = 0;
  std::vector<EnclosingTry> savedGraphEnclosingTries = std::move(enclosingTries_);
  enclosingTries_.clear();
  lastInst_ = {.inst = Inst_End, .offset = 0, .lineno = 0, .colStart = 0, .colLen = 0};
  // Top-level-statement-based check (see CompileFunction): a return buried in
  // an if/while body is not a graph-wide exit.
  bool graphEndsWithReturn = false;
  for (size_t i = 0; i < graphStmt.len; ++i) {
    const auto &stmt = graphStmt.body[i];
    graphEndsWithReturn = (stmt->type == StmtType_Return);
    CallStmtHandler(stmt);
    LOG_D << "graph body[" << i << "]: " << ToString(stmt);
  }
  tryDepth_ = savedGraphTryDepth;
  enclosingTries_ = std::move(savedGraphEnclosingTries);
  // Make extra return if no explicit return.
  if (!graphEndsWithReturn) {
    InstCall ret = {.inst = Inst_ReturnVal,
                    .offset = -1,  // offset is not 0, means return void.
                    .lineno = lineno,
                    .colStart = name->columnStart,
                    .colLen = nameColLen};
    AddInstruction(ret);
  }
  codeStack_.pop();

  // Store the graph with name.
  InstCall storeGraph = {.inst = Inst_StoreGlobal,
                         .offset = graphSymIndex,
                         .lineno = lineno,
                         .colStart = name->columnStart,
                         .colLen = nameColLen};
  AddInstruction(storeGraph);
  // Record the graph's global symbol so a call from inside another graph
  // body can be rejected at compile time (the nested-call path crashes the
  // graph executor - see the nested-definition rejection above).
  graphSymbolIndexes_.insert(graphSymIndex);
  return true;
}

void Compiler::CompileJitCallFunction(const std::string &funcName, ssize_t funcSymIndex, int lineno) {
  InstCall loadFunc = {.inst = Inst_LoadGlobal, .offset = funcSymIndex, .lineno = lineno};
  LOG_D << "function name: " << funcName << ", index: " << loadFunc.offset;
  AddInstruction(loadFunc);

  // Add JIT arguments here.
  const auto argsLen = 0;
  InstCall call = {.inst = Inst_DoCall,
                   .offset = static_cast<ssize_t>(argsLen),  // Set arguments size as offset.
                   .lineno = lineno};
  AddInstruction(call);
}

bool Compiler::CompileFunction(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Function) {
    return false;
  }
  lastInst_ = {};
  const auto &funcStmt = stmt->stmt.Function;
  // Function name. Anonymous function literals ('function(x) {...}') have a
  // null name and are assigned a synthetic internal name; no symbol is
  // registered and no Store is emitted for them. isAnonymous is the single
  // source of truth (name == nullptr is an invariant of anonymous parsing).
  ExprConstPtr name = funcStmt.name;
  const bool isAnonymous = funcStmt.isAnonymous;
  std::string funcName;
  ssize_t funcSymIndex = -1;
  ssize_t lineno = 0;
  int funcColStart = 0;
  int funcColEnd = 0;
  if (!isAnonymous) {
    CHECK_IF_NULL(name);
    CHECK_IF_NULL(name->expr.Name.identifier);
    funcName = *(name->expr.Name.identifier);
    lineno = name->lineStart;
    funcColStart = name->columnStart;
    funcColEnd = name->columnEnd;
  } else {
    // Synthetic name: codes_.size() is monotonically increasing during
    // compilation, so the name is unique across the module.
    funcName = "__anon_" + std::to_string(codes_.size());
    if (!pendingAnonHolderName_.empty()) {
      // The literal is the value of an assignment to a simple local name:
      // take the holder as the code name. The body's read of the holder then
      // denotes the running closure (the named-function rule) instead of
      // capturing the enclosing binding - that capture would make the
      // closure hold itself through its upvalue, an un-freeable ring.
      funcName = pendingAnonHolderName_;
    }
    lineno = stmt->lineStart;
    funcColStart = stmt->columnStart;
    funcColEnd = stmt->columnEnd;
  }
  // Semantic token record (analysis mode): a named function definition
  // classifies its name as a function.
  if (!isAnonymous) {
    RecordToken(name->lineStart, name->columnStart, name->columnEnd, SemanticTokenKind::Function);
  }

  // Determine if this is a nested function (inside another function/class)
  bool isNestedFunction =
    !singleFunctionMode_ && (CurrentCode().type == CodeFunction || CurrentCode().type == CodeClass);

  if (!singleFunctionMode_) {
    // Insert function name into the symbol table (named functions only).
    if (!isAnonymous) {
      if (isNestedFunction) {
        // Nested function: register in current scope's symbol pool
        funcSymIndex = FindSymbolIndex(funcName);
        if (funcSymIndex == -1) {
          funcSymIndex = AddSymbol(funcName);
          CurrentCode().localDeclNames.insert(funcName);
          // Same binding contract as the assignment form: inside an open
          // block the definition owns a per-scope binding that dies at block
          // exit (re-created per iteration in a loop body), and the
          // registration resolves the forward-local captures waiting for
          // this name.
          RegisterBlockOwned(funcSymIndex);
        }
      } else {
        // Top-level function: register in global symbol table
        funcSymIndex = FindGlobalSymbolIndex(funcName);
        if (funcSymIndex == -1) {  // Not used before.
          funcSymIndex = AddGlobalSymbol(funcName);
        }
      }
      LOG_D << "funcName: " << funcName << ", index: " << funcSymIndex << ", nested: " << isNestedFunction;
      // Register the intrinsic shadow for the defined name: the shadow sets
      // only saw assignments and imports, so a function defined with an
      // intrinsic name stayed dead code (its calls and bare reads kept
      // hitting the builtin descriptor).
      if (isNestedFunction) {
        functionShadowedIntrinsics_.insert(funcName);
      } else {
        auto defGlobalIdx = FindGlobalSymbolIndex(funcName);
        if (defGlobalIdx != -1 && defGlobalIdx < static_cast<ssize_t>(intrinsicSize_)) {
          moduleScopeShadowedIntrinsics_.insert(defGlobalIdx);
        }
      }
    } else {
      LOG_D << "funcName: " << funcName << " (anonymous literal), nested: " << isNestedFunction;
    }

    int nameColLen = funcColEnd - funcColStart;
    if (nameColLen < 1) {
      nameColLen = 1;
    }
    InstCall defineFunc = {.inst = Inst_DefineFunc,
                           .offset = static_cast<ssize_t>(codes().size()),
                           .lineno = lineno,
                           .colStart = funcColStart,
                           .colLen = nameColLen};
    AddInstruction(defineFunc);

    Code code{.type = CodeFunction, .name = funcName};
    code.sourceFile = filename_;
    code.isNestedFunction = isNestedFunction;
    // The parent code index before the stack push: the nested-function
    // definition is recorded there for the recursive-capture check.
    const size_t parentCodeIndex = codeStack_.top();
    // Push the function.
    codeStack_.emplace(codes_.size());
    // The function's Code MUST be emplaced before the scope pushes run: the
    // forward-local pre-scan's class-attribute filter reads CurrentCode()
    // (type/parentClassCodeIndex/argNames) - reading it while the element is
    // reserved-but-unconstructed surfaced as the downstream 17-function
    // compile SIGSEGV and the container-overflow.
    codes_.emplace_back(std::move(code));
    if (isNestedFunction && (!isAnonymous || !pendingAnonHolderName_.empty())) {
      // Named nested functions register under their own name; an anonymous
      // literal with a holder registers under the holder name so the
      // capture-cycle check sees the holder binding (a pair of anonymous
      // holders capturing each other is rejected like the named forms).
      codes_[parentCodeIndex].nestedFuncDefs.emplace_back(funcName, codes_.size() - 1);
    }
    outerScopeSymbolVec_.emplace_back();
    outerScopeSymbolIndex_.emplace_back();
    outerScopeSourceVec_.emplace_back();
    outerNamesReadStack_.emplace_back();
    // Forward-local pre-scan: register the names this body assigns
    // without 'extern' before the body compiles, so nested functions reading
    // such a name capture the future parent local as an upvalue regardless of
    // statement order.
    PushForwardLocalNames(funcStmt.body, funcStmt.len);
    classAttrRefs_.emplace_back();
    // The shadow set is intentionally NOT cleared on entering the child
    // code: it accumulates definition/assignment shadows across the
    // compile, and the shadowedByLocal check pairs it with the current
    // scope's own local index plus the outer-scope filter, so a parent
    // scope's shadow never leaks into a child that lacks the local.
    if (!isNestedFunction && !isAnonymous) {
      funcNameToCodeIndex_[funcName] = codes_.size() - 1;
    }
  }

  Code *funcCode = &codes_.back();
  if (singleFunctionMode_) {
    funcCode->name.append(funcName);
  }
  // Function parameters.
  LOG_D << "func args len: " << funcStmt.argsLen;
  for (size_t i = 0; i < funcStmt.argsLen; ++i) {
    const auto &argStmt = funcStmt.args[i];
    LOG_D << "func args[" << i << "]: " << ToString(argStmt);
    std::string argName;
    if (argStmt->type == StmtType_Expr && argStmt->stmt.Expr.value->type == ExprType_Name) {
      argName = *argStmt->stmt.Expr.value->expr.Name.identifier;
      LOG_D << "param: " << argName;
      funcCode->argNames.emplace_back(argName);
      funcCode->argDefaults.emplace_back(Constant());
      RecordParamAnnotation(funcCode, argStmt->type == StmtType_Assign ? argStmt->stmt.Assign.typeName : nullptr,
                            parser_->filename());
    } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
               argStmt->stmt.Assign.value == nullptr && argStmt->stmt.Assign.typeName != nullptr) {
      // Bare annotated parameter (`name : type`): no default value.
      argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
      funcCode->argNames.emplace_back(argName);
      funcCode->argDefaults.emplace_back(Constant());
      RecordParamAnnotation(funcCode, argStmt->stmt.Assign.typeName, parser_->filename());
    } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
               argStmt->stmt.Assign.value->type == ExprType_Literal) {
      argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
      const auto &literal = argStmt->stmt.Assign.value->expr.Literal;
      const auto &defaultParam = *literal.value;
      LOG_D << "default param: " << argName << ": " << defaultParam;
      Constant defaultValue = {.type = static_cast<ConstType>(literal.kind)};
      // Pre-convert default value at compile time
      switch (literal.kind) {
        case LiteralId_int:
          defaultValue.value.int_ = ParseIntLiteralOrDie(defaultParam, parser_->filename(), argStmt->lineStart,
                                                         argStmt->stmt.Assign.value->columnStart, 1);
          break;
        case LiteralId_float:
          defaultValue.value.float_ = ParseFloatLiteralOrDie(defaultParam, parser_->filename(), argStmt->lineStart,
                                                             argStmt->stmt.Assign.value->columnStart, 1);
          break;
        case LiteralId_bool:
          defaultValue.value.bool_ = (defaultParam == "true");
          break;
        case LiteralId_str:
        case LiteralId_fstr:
          defaultValue.value.str = InternString(defaultParam);
          defaultValue.strLen = defaultParam.size();
          break;
        default:
          defaultValue.value.str = InternString(defaultParam);
          defaultValue.strLen = defaultParam.size();
          break;
      }
      funcCode->argNames.emplace_back(argName);
      funcCode->argDefaults.emplace_back(defaultValue);
      RecordParamAnnotation(funcCode, argStmt->stmt.Assign.typeName, parser_->filename());
    } else if (argStmt->type == StmtType_Assign && argStmt->stmt.Assign.target->type == ExprType_Name &&
               argStmt->stmt.Assign.value != nullptr) {
      // Container-literal defaults (list/set/dict of compile-time constants)
      // and the void literal. The runtime builds a fresh container from the
      // aggregate at every default fill, so each call observes its own value
      // - mutable defaults never alias across calls.
      argName = *argStmt->stmt.Assign.target->expr.Name.identifier;
      Constant defaultValue;
      std::string err;
      if (!BuildConstDefaultTree(argStmt->stmt.Assign.value, defaultValue, err)) {
        frontend::RaiseFrontendFatal(parser_->filename(), argStmt->stmt.Assign.value->lineStart,
                                     argStmt->stmt.Assign.value->columnStart, 1, err);
      }
      LOG_D << "default param (aggregate): " << argName;
      funcCode->argNames.emplace_back(argName);
      funcCode->argDefaults.emplace_back(std::move(defaultValue));
      RecordParamAnnotation(funcCode, argStmt->stmt.Assign.typeName, parser_->filename());
    } else {
      frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcColStart, 1, "invalid function parameters.");
    }
    // Add function arguments name at the front of symbol pool.
    auto index = FindSymbolIndex(argName);
    if (index == -1) {  // Not used before.
      LOG_D << "arg name: " << argName << ", offset: " << funcCode->symbols.size();
      index = AddSymbol(argName);
      funcCode->localDeclNames.insert(argName);
    } else {
      frontend::RaiseFrontendFatal(
        parser_->filename(), lineno, funcColStart, 1,
        "invalid function parameter[" + std::to_string(i) + "]: " + argName + ", already defined before.");
    }
    funcCode->argIndexes.emplace_back(index);
  }

  // Return type annotation.
  if (funcStmt.returnType != nullptr) {
    RecordTypeExpr(funcStmt.returnType);
    if (funcStmt.returnType->type == ExprType_Name && funcStmt.returnType->expr.Name.identifier != nullptr) {
      funcCode->returnType = *funcStmt.returnType->expr.Name.identifier;
      std::string canonical, guide;
      if (!LegalAnnotationName(funcCode->returnType, canonical, guide)) {
        frontend::RaiseFrontendFatal(parser_->filename(), funcStmt.returnType->lineStart,
                                     funcStmt.returnType->columnStart, 1,
                                     AnnotationNameError(funcCode->returnType, guide));
      }
      LOG_D << "return type: " << funcCode->returnType;
    } else if (funcStmt.returnType->type == ExprType_TypeAnnotated &&
               funcStmt.returnType->expr.TypeAnnotated.baseType != nullptr &&
               funcStmt.returnType->expr.TypeAnnotated.baseType->type == ExprType_Name) {
      funcCode->returnType = *funcStmt.returnType->expr.TypeAnnotated.baseType->expr.Name.identifier;
      std::string canonical, guide;
      if (!LegalAnnotationName(funcCode->returnType, canonical, guide)) {
        frontend::RaiseFrontendFatal(parser_->filename(), funcStmt.returnType->lineStart,
                                     funcStmt.returnType->columnStart, 1,
                                     AnnotationNameError(funcCode->returnType, guide));
      }
      LOG_D << "return type (parameterized): " << funcCode->returnType;
    } else {
      frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcColStart, 1, "invalid return type annotation.");
    }
  }

  // Pre-declare all nested function names before compiling body
  // This enables forward references between sibling nested functions
  for (size_t i = 0; i < funcStmt.len; ++i) {
    if (funcStmt.body[i]->type == StmtType_Function) {
      const auto &nestedFunc = funcStmt.body[i]->stmt.Function;
      if (nestedFunc.name != nullptr && nestedFunc.name->expr.Name.identifier != nullptr) {
        const std::string &nestedName = *nestedFunc.name->expr.Name.identifier;
        ssize_t index = FindSymbolIndex(nestedName);
        if (index == -1) {
          index = AddSymbol(nestedName);
          CurrentCode().localDeclNames.insert(nestedName);
          RegisterBlockOwned(index);
          LOG_D << "Pre-declared nested function: " << nestedName << ", index: " << index;
        }
      }
    }
  }

  // Function body -- save and reset extern-declared names for this function scope
  std::unordered_set<std::string> savedExternDeclared = std::move(externDeclaredNames_);
  externDeclaredNames_.clear();
  // Function boundary for exception-handler bookkeeping: tryDepth_ counts
  // handlers pushed by try blocks in the CURRENT frame. A nested/anonymous
  // function compiled inside a try body must not inherit that count, or its
  // 'return' would emit TryExit instructions that pop the OUTER frame's
  // handlers at runtime (silently disabling the surrounding try/catch after
  // the first call, e.g. via map()/filter() or a native callback).
  size_t savedTryDepth = tryDepth_;
  tryDepth_ = 0;
  // Same boundary for the enclosing-try stack: a nested/anonymous function's
  // return/break/continue belong to its own frame and must never inline or
  // pop the outer frame's finally bodies/handlers.
  std::vector<EnclosingTry> savedEnclosingTries = std::move(enclosingTries_);
  enclosingTries_.clear();
  LOG_D << "func body len: " << funcStmt.len;
  lastInst_ = {.inst = Inst_End, .offset = 0, .lineno = 0, .colStart = 0, .colLen = 0};
  // Track whether the TOP-LEVEL statement sequence ends with a return
  // statement. A return instruction buried inside an if/while/for/try body is
  // not a function-wide exit: the fall-through path still runs past the last
  // instruction, so the implicit void return must be appended (
  // fall-through yields void). Peeking at the instruction stream instead of
  // the statement structure skipped the append in exactly those cases and the
  // caller hit "stack is empty" on the fall-through path.
  bool bodyEndsWithReturn = false;
  for (size_t i = 0; i < funcStmt.len; ++i) {
    const auto &stmt = funcStmt.body[i];
    bodyEndsWithReturn = (stmt->type == StmtType_Return);
    CallStmtHandler(stmt);
    LOG_D << "func body[" << i << "]: " << ToString(stmt);
  }
  // Every nested function compiled inside this body has finished, so its
  // free-variable set is final: reject capture cycles among this code's
  // nested function subtree before the outer scopes restore.
  RejectNestedCaptureCycles(CurrentCodeIndex(), lineno, funcColStart);
  // Restore outer scope's extern declarations and try depth
  externDeclaredNames_ = std::move(savedExternDeclared);
  tryDepth_ = savedTryDepth;
  enclosingTries_ = std::move(savedEnclosingTries);
  // Make extra return if no explicit return at the top level.
  if (!bodyEndsWithReturn) {
    int funcRetColLen = funcColEnd - funcColStart;
    if (funcRetColLen < 1) {
      funcRetColLen = 1;
    }
    InstCall ret = {.inst = Inst_ReturnVal,
                    .offset = -1,  // offset is not 0, means return void.
                    .lineno = lineno,
                    .colStart = funcColStart,
                    .colLen = funcRetColLen};
    AddInstruction(ret);
  }

  if (!singleFunctionMode_) {
    // The nested body must not inherit the enclosing scope's deferred
    // slot-clear list (same rule as the class/method saves).
    std::vector<ssize_t> savedLoopClears = std::move(pendingLoopClears_);
    pendingLoopClears_.clear();
    // Snapshot free variables for this function
    codes_[codeStack_.top()].freeVarNames = std::move(CurrentOuterScopeSymbols());
    codes_[codeStack_.top()].freeVarSources = std::move(CurrentOuterScopeSources());
    // Every binding this body was going to create has compiled: whatever
    // forward captures stayed unresolved (the body never binds the name)
    // keep their runtime lookup records and must not fire for a later code.
    ClearPendingForwardCaptures(codeStack_.top());
    outerScopeSymbolVec_.pop_back();
    outerScopeSymbolIndex_.pop_back();
    outerScopeSourceVec_.pop_back();
    outerNamesReadStack_.pop_back();
    forwardLocalNamesStack_.pop_back();
    classAttrRefs_.pop_back();
    codeStack_.pop();
    // Restore the enclosing scope's deferred slot-clear list (same rule as
    // the function-entry save above).
    if (!pendingLoopClears_.empty()) {
      LOG_E << "pending loop slot clears leaked out of a nested code compile: " << pendingLoopClears_.size();
      throw frontend::FrontendFatal("pending loop slot clears leaked out of a nested code compile");
    }
    pendingLoopClears_ = std::move(savedLoopClears);

    // Pattern: "return function Name(){}" -- the parser splits it into
    // Return(null) + Function(Name) siblings; CallStmtHandler authorizes the
    // reorder via returnSplitPair_ (AST adjacency). A blind instruction-
    // stream check here also matched a void return buried inside an if body
    // followed by an unrelated function definition, swapping the stream
    // under that guard's jump target and turning the guard's false branch
    // into the return itself (silent module exit).
    auto &insts = CurrentCode().insts;
    bool isReturnValue = returnSplitPair_ && insts.size() >= 2 && insts[insts.size() - 2].inst == Inst_ReturnVal &&
                         insts[insts.size() - 2].offset != 0;
    if (isReturnValue) {
      // Swap: DefineFunc (inst[-1]) must come BEFORE ReturnVal (inst[-2])
      auto defineInst = insts.back();             // DefineFunc
      auto returnInst = insts[insts.size() - 2];  // ReturnVal -1
      returnInst.offset = 0;                      // Patch: void return -> value return
      insts[insts.size() - 2] = defineInst;       // DefineFunc moves to inst[-2]
      insts.back() = returnInst;                  // ReturnVal(0) moves to inst[-1]
      // No Store needed -- the function value stays on stack for ReturnVal.
      // Remap jumps that target the two swapped slots so enclosing guards
      // keep their meaning: a target on the void return (now the last
      // instruction) means "execute the return"; a target on DefineFunc
      // (CompileIf's "skip the return" patch) must now skip the value
      // return and land past it.
      const size_t rvIndex = insts.size() - 2;
      const size_t dfIndex = insts.size() - 1;
      for (auto &jmp : insts) {
        if (jmp.inst == Inst_Jump || jmp.inst == Inst_JumpTrue || jmp.inst == Inst_JumpFalse) {
          if (static_cast<size_t>(jmp.offset) == dfIndex) {
            jmp.offset = static_cast<ssize_t>(insts.size());
          } else if (static_cast<size_t>(jmp.offset) == rvIndex) {
            jmp.offset = static_cast<ssize_t>(dfIndex);
          }
        }
      }
    } else if (isAnonymous) {
      // Anonymous function literal: the function value is a normal expression
      // result and must stay on the stack (assignment, call, argument passing).
      // No symbol was registered and no Store is emitted.
    } else {
      // Store the function with name.
      // For nested functions: StoreLocal (to parent scope)
      // For top-level functions: StoreGlobal (to module scope)
      int funcStoreColLen = funcColEnd - funcColStart;
      if (funcStoreColLen < 1) {
        funcStoreColLen = 1;
      }
      InstCall storeFunc = {.inst = isNestedFunction ? Inst_StoreLocal : Inst_StoreGlobal,
                            .offset = funcSymIndex,
                            .lineno = lineno,
                            .colStart = funcColStart,
                            .colLen = funcStoreColLen};
      AddInstruction(storeFunc);
    }
  }
  return true;
}

bool Compiler::CompileAnonFunc(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_AnonFunc) {
    return false;
  }
  StmtConstPtr funcStmt = expr->expr.AnonFunc.func;
  CHECK_IF_NULL(funcStmt);
  // Delegate to the function compiler; isAnonymous=true means the resulting
  // function slot is left on the stack with no symbol registration / Store.
  return CompileFunction(funcStmt);
}

bool Compiler::BuildConstDefaultTree(ExprConstPtr expr, Constant &out, std::string &err) {
  CHECK_IF_NULL(expr);
  // `= void`: parsed as a bare name (no LiteralId), so it lands here.
  if (expr->type == ExprType_Name && expr->expr.Name.identifier != nullptr && *expr->expr.Name.identifier == "void") {
    out.type = ConstType_void;
    return true;
  }

  // Scalar literal defaults (int/float/bool/str/fstr). Class methods route
  // every default through this builder, so the flat literal forms the
  // function parameter path accepts must be accepted here too. Unknown
  // literal kinds follow the function path's catch-all and intern the text.
  if (expr->type == ExprType_Literal) {
    const auto &literal = expr->expr.Literal;
    const auto &text = *literal.value;
    out.type = static_cast<ConstType>(literal.kind);
    switch (literal.kind) {
      case LiteralId_int:
        out.value.int_ = ParseIntLiteralOrDie(text, parser_->filename(), expr->lineStart, expr->columnStart, 1);
        break;
      case LiteralId_float:
        out.value.float_ = ParseFloatLiteralOrDie(text, parser_->filename(), expr->lineStart, expr->columnStart, 1);
        break;
      case LiteralId_bool:
        out.value.bool_ = (text == "true");
        break;
      case LiteralId_str:
      case LiteralId_fstr:
      default:
        out.value.str = InternString(text);
        out.strLen = text.size();
        break;
    }
    return true;
  }

  ConstType kind = End;
  if (expr->type == ExprType_List) {
    kind = ConstType_list;
  } else if (expr->type == ExprType_Set) {
    kind = ConstType_set;
  } else if (expr->type == ExprType_Dict) {
    kind = ConstType_dict;
  } else {
    err =
      "invalid function parameters: default value must be a compile-time constant "
      "(literal, nested container literal, or void), got a non-constant expression";
    return false;
  }

  // Scalar leaf: bare literals only (int/float/bool/str/fstr). The flat
  // scalar-default branch above shares the same accepted set.
  auto buildScalar = [&](ExprConstPtr el, Constant &leaf) -> bool {
    if (el == nullptr || el->type != ExprType_Literal) {
      err =
        "invalid function parameters: container default elements must be compile-time "
        "constants (int/float/bool/str), got a non-constant expression";
      return false;
    }
    const auto &literal = el->expr.Literal;
    const auto &text = *literal.value;
    leaf.type = static_cast<ConstType>(literal.kind);
    switch (literal.kind) {
      case LiteralId_int:
        leaf.value.int_ = ParseIntLiteralOrDie(text, parser_->filename(), el->lineStart, el->columnStart, 1);
        break;
      case LiteralId_float:
        leaf.value.float_ = ParseFloatLiteralOrDie(text, parser_->filename(), el->lineStart, el->columnStart, 1);
        break;
      case LiteralId_bool:
        leaf.value.bool_ = (text == "true");
        break;
      case LiteralId_str:
      case LiteralId_fstr:
        leaf.value.str = InternString(text);
        leaf.strLen = text.size();
        break;
      default:
        err = "invalid function parameters: container default elements support int/float/bool/str literals";
        return false;
    }
    return true;
  };

  auto agg = std::make_shared<ConstantAggregate>();
  agg->kind = kind;
  if (kind == ConstType_list) {
    const auto &list = expr->expr.List;
    for (size_t i = 0; i < list.len; ++i) {
      Constant leaf;
      if (buildScalar(list.values[i], leaf)) {
        agg->items.emplace_back(std::move(leaf));
        continue;
      }
      // Retry as a nested container before reporting the element error.
      Constant nested;
      std::string nestedErr;
      if (BuildConstDefaultTree(list.values[i], nested, nestedErr)) {
        agg->items.emplace_back(std::move(nested));
        continue;
      }
      err = nestedErr.empty() ? err : nestedErr;
      return false;
    }
  } else if (kind == ConstType_set) {
    const auto &set = expr->expr.Set;
    for (size_t i = 0; i < set.len; ++i) {
      Constant leaf;
      // Set members must be hashable scalars: nested containers are illegal
      // by the runtime's own key rule, so no nested retry here.
      if (!buildScalar(set.values[i], leaf)) {
        return false;
      }
      agg->items.emplace_back(std::move(leaf));
    }
  } else {
    const auto &dict = expr->expr.Dict;
    for (size_t i = 0; i < dict.len; ++i) {
      // Items are flattened key/value pairs; keys must be hashable scalars,
      // values may nest containers.
      Constant key;
      if (!buildScalar(dict.keys[i], key)) {
        return false;
      }
      agg->items.emplace_back(std::move(key));
      Constant val;
      if (buildScalar(dict.values[i], val)) {
        agg->items.emplace_back(std::move(val));
        continue;
      }
      Constant nested;
      std::string nestedErr;
      if (BuildConstDefaultTree(dict.values[i], nested, nestedErr)) {
        agg->items.emplace_back(std::move(nested));
        continue;
      }
      err = nestedErr.empty() ? err : nestedErr;
      return false;
    }
  }
  out.type = kind;
  out.agg = std::move(agg);
  return true;
}

}  // namespace compiler
}  // namespace lang
