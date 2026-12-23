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

// CompileCall: direct calls, methods, intrinsics, class construction,
// module functions and coroutine calls, extracted verbatim from
// compiler.cc.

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

void Compiler::GuardKwCallFieldWidth(size_t posCount, size_t kwCount, int lineno, int colStart, int colLen) {
  constexpr size_t kFieldLimit = static_cast<size_t>(1) << 20;
  if (posCount >= kFieldLimit || kwCount >= kFieldLimit) {
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, colStart, colLen,
                                 "call argument count exceeds the keyword-call encoding limit of " +
                                   std::to_string(kFieldLimit - 1) + " per field");
  }
}

void Compiler::GuardMethodNameIndex(ssize_t methodNameIndex, int lineno, int colStart) {
  constexpr ssize_t kIndexLimit = static_cast<ssize_t>(1) << 24;
  if (methodNameIndex >= kIndexLimit) {
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, colStart, 1,
                                 "method-name constant index exceeds the call-method encoding limit of " +
                                   std::to_string(kIndexLimit - 1) + "; split the module or reduce distinct names");
  }
}

bool Compiler::CompileCall(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Call) {
    return false;
  }

  // Not CallExprHandler(expr->expr.Call.function) to LoadLocal, but LoadGlobal
  // for function name.
  const auto &funcNameExpr = expr->expr.Call.function;

  // Semantic token record (analysis mode): the callee of a call is a
  // function/method/constructor reference no matter which resolution path
  // runs below. Only the leaf name is recorded; the namespace/class qualifier
  // of an attribute callee stays unclassified.
  if (funcNameExpr->type == ExprType_Name) {
    RecordToken(funcNameExpr->lineStart, funcNameExpr->columnStart, funcNameExpr->columnEnd,
                SemanticTokenKind::Function);
  } else if (funcNameExpr->type == ExprType_Attribute &&
             funcNameExpr->expr.Attribute.attribute->type == ExprType_Name) {
    const auto &attrNode = funcNameExpr->expr.Attribute.attribute;
    RecordToken(attrNode->lineStart, attrNode->columnStart, attrNode->columnEnd, SemanticTokenKind::Function);
  }

  // Handle attribute function calls: ops.add(x,y), ns.func(args), this.method(args), obj.method(args)
  if (funcNameExpr->type == ExprType_Attribute) {
    const auto &entity = funcNameExpr->expr.Attribute.entity;
    const auto &attr = funcNameExpr->expr.Attribute.attribute;

    // Separate positional args and keyword arg pairs from the args list
    std::vector<ExprConstPtr> attrPosArgs;
    std::vector<std::pair<std::string, ExprConstPtr>> attrKwPairs;
    bool attrHasKw = false;
    if (expr->expr.Call.list != nullptr) {
      const auto &attrArgsList = expr->expr.Call.list->expr.List;
      for (size_t i = 0; i < attrArgsList.len; ++i) {
        if (IsKeywordArgPair(attrArgsList.values[i])) {
          attrKwPairs.emplace_back(GetKeywordArgName(attrArgsList.values[i]),
                                   GetKeywordArgValue(attrArgsList.values[i]));
        } else {
          attrPosArgs.emplace_back(attrArgsList.values[i]);
        }
      }
      attrHasKw = !attrKwPairs.empty();
    }

    if (entity->type == ExprType_Name && attr->type == ExprType_Name) {
      const auto &entityName = *entity->expr.Name.identifier;
      const auto &funcName = *attr->expr.Name.identifier;
      const auto lineno = funcNameExpr->lineStart;

      // Private access check: block calls to _-prefix methods from outside
      std::string privErrorMsg;
      if (IsPrivateAccess(entityName, funcName, privErrorMsg)) {
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1, privErrorMsg);
      }

      // Support ops.xxx for tensor operations.
      if (entityName == lexer::ToStr(KwId_ops) && FindSymbolIndex(entityName) == -1) {
        // Ops don't support keyword arguments
        if (attrHasKw) {
          frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                       "ops functions do not support keyword arguments");
        }
        LOG_D << "Call ops." << funcName;
        const auto index = ops::MatchOp(funcName.c_str());
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadOps = {.inst = Inst_LoadOps,
                            .offset = index,
                            .lineno = lineno,
                            .colStart = funcNameExpr->columnStart,
                            .colLen = callColLen};
        AddInstruction(loadOps);

        // Push arguments (iterate through list elements, not the list itself)
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_CallOps,
                         .offset = static_cast<ssize_t>(argsList.len),
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        return true;
      }

      // 'builtin.<intrinsic>(...)' escape hatch: bare member resolution is
      // attribute-first, so an attribute shadowing an intrinsic
      // needs an explicit way to reach the builtin. Emit the same sequence as
      // the bare intrinsic call path. Recognized only when 'builtin' is not a
      // user binding (local, module symbol, class or alias).
      if (entityName == "builtin" && FindRealLocalIndex("builtin") == -1 && FindGlobalSymbolIndex("builtin") == -1 &&
          declaredClasses_.count("builtin") == 0 && aliasToClass_.count("builtin") == 0) {
        const auto builtinIndex = FindGlobalSymbolIndex(funcName);
        if (builtinIndex != -1 && builtinIndex < intrinsicSize_) {
          if (funcName == "recover" && finallyBodyDepth_ == 0) {
            // recover() outside a finally block is rejected
            // exactly like the bare call form.
            frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                         "recover() is only allowed inside a finally block");
          }
          if (attrHasKw) {
            frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                         "intrinsic function '" + funcName + "' does not support keyword arguments");
          }
          int callColLen = expr->columnEnd - expr->columnStart;
          if (callColLen < 1) {
            callColLen = 1;
          }
          InstCall loadIntrinsic = {.inst = Inst_LoadIntrin,
                                    .offset = builtinIndex,
                                    .lineno = lineno,
                                    .colStart = funcNameExpr->columnStart,
                                    .colLen = callColLen};
          AddInstruction(loadIntrinsic);
          const auto &builtinArgsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < builtinArgsList.len; ++i) {
            CallExprHandler(builtinArgsList.values[i]);
          }
          InstCall callIntrinsic = {.inst = Inst_CallIntrin,
                                    .offset = static_cast<ssize_t>(builtinArgsList.len),
                                    .lineno = expr->lineStart,
                                    .colStart = expr->columnStart,
                                    .colLen = callColLen};
          AddInstruction(callIntrinsic);
          LOG_D << "Call builtin escape hatch: " << funcName << " with " << builtinArgsList.len << " args";
          return true;
        }
      }

      // Cross-module class instantiation: module.ClassName(args)
      {
        // Resolve entity name to actual module name (handle aliases like 'import mod as ns')
        std::string modName = entityName;
        auto aliasIter = moduleAliasToName_.find(entityName);
        if (aliasIter != moduleAliasToName_.end()) {
          modName = aliasIter->second;
        }
        auto modInfoIter = sharedModuleData_->infos.find(modName);
        if (modInfoIter != sharedModuleData_->infos.end() && modInfoIter->second.classNames.count(funcName) > 0) {
          // Load module namespace object. Only a declared local of this
          // scope may load as a local; attribute-name strings interned for
          // LoadAttr offsets share the pool but own no frame slot.
          ssize_t modLocal = FindRealLocalIndex(entityName);
          ssize_t modGlobal = (modLocal == -1) ? FindGlobalSymbolIndex(entityName) : -1;
          if (modLocal == -1 && modGlobal == -1) {
            frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                         "module '" + entityName + "' not found");
          }
          int callColLen = expr->columnEnd - expr->columnStart;
          if (callColLen < 1) {
            callColLen = 1;
          }
          InstCall loadMod = {
            .inst = (modGlobal != -1) ? Inst_LoadGlobal : (UseDictAccess() ? Inst_LoadName : Inst_LoadLocal),
            .offset = (modGlobal != -1) ? modGlobal : modLocal,
            .lineno = lineno,
            .colStart = funcNameExpr->columnStart,
            .colLen = callColLen};
          AddInstruction(loadMod);
          // Load class attribute from module
          ssize_t attrIndex = AddSymbol(funcName);
          InstCall loadAttr = {.inst = Inst_LoadAttr,
                               .offset = attrIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadAttr);

          // Compile-time validation against the imported class's initializer
          // table: argument count cap and bare-attribute
          // coverage for both the keyword and sequential forms.
          auto classInitIter = modInfoIter->second.classInits.find(funcName);
          if (classInitIter != modInfoIter->second.classInits.end()) {
            const auto &init = classInitIter->second;
            if (attrHasKw) {
              if (attrPosArgs.size() > init.attrNames.size()) {
                frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                             "too many arguments (" + std::to_string(attrPosArgs.size()) +
                                               ") for class '" + funcName +
                                               "' (max: " + std::to_string(init.attrNames.size()) + ")");
              }
              std::unordered_set<std::string> covered;
              for (size_t i = 0; i < attrPosArgs.size() && i < init.attrNames.size(); ++i) {
                covered.insert(init.attrNames[i]);
              }
              for (const auto &kw : attrKwPairs) {
                bool known = false;
                for (const auto &an : init.attrNames) {
                  if (an == kw.first) {
                    known = true;
                    break;
                  }
                }
                if (!known) {
                  frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                               "class '" + funcName + "' has no attribute named '" + kw.first + "'");
                }
                covered.insert(kw.first);
              }
              for (size_t i = 0; i < init.attrNames.size(); ++i) {
                if (!init.hasDefault[i] && !init.isWeak[i] && covered.count(init.attrNames[i]) == 0) {
                  frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                               "initializer must provide value for attribute '" + init.attrNames[i] +
                                                 "' (class '" + funcName + "' has no default value)");
                }
              }
            } else {
              const auto &nsArgsList = expr->expr.Call.list->expr.List;
              if (nsArgsList.len > init.attrNames.size()) {
                frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                             "too many arguments (" + std::to_string(nsArgsList.len) + ") for class '" +
                                               funcName + "' (max: " + std::to_string(init.attrNames.size()) + ")");
              }
              for (size_t i = nsArgsList.len; i < init.attrNames.size(); ++i) {
                if (!init.hasDefault[i] && !init.isWeak[i]) {
                  frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                               "initializer must provide value for attribute '" + init.attrNames[i] +
                                                 "' (class '" + funcName + "' has no default value)");
                }
              }
            }
          }

          if (attrHasKw) {
            // Cross-module class instantiation with keyword args
            EmitKeywordArgs(attrPosArgs, attrKwPairs, lineno, funcNameExpr->columnStart, callColLen);
            GuardKwCallFieldWidth(attrPosArgs.size(), attrKwPairs.size(), expr->lineStart, expr->columnStart, 1);
            ssize_t packedOffset =
              (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
            InstCall newObjKw = {.inst = Inst_DoCallKw,
                                 .offset = packedOffset,
                                 .lineno = expr->lineStart,
                                 .colStart = expr->columnStart,
                                 .colLen = callColLen};
            AddInstruction(newObjKw);
            LOG_D << "Cross-module class instantiation (kw): " << entityName << "." << funcName << " with "
                  << attrPosArgs.size() << " pos args, " << attrKwPairs.size() << " kw args";
          } else {
            // Push positional arguments
            const auto &argsList = expr->expr.Call.list->expr.List;
            for (size_t i = 0; i < argsList.len; ++i) {
              CallExprHandler(argsList.values[i]);
            }
            // Emit NewObject
            InstCall newObj = {.inst = Inst_NewObject,
                               .offset = static_cast<ssize_t>(argsList.len),
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
            AddInstruction(newObj);
            LOG_D << "Cross-module class instantiation: " << entityName << "." << funcName << " with " << argsList.len
                  << " args";
          }
          return true;
        }
      }

      // Module namespace function call: mod.func(args). When the callee is a
      // recorded top-level function of a source module (see
      // ModuleInfo::funcNames), load the namespace object and the function
      // attribute and call it directly -- no method-name dispatch, no
      // receiver. Non-functions (values, re-exported natives) and namespaces
      // without compile-time info (bytecode-cached modules, outer-scope
      // bindings) fall through to the generic method path as before.
      {
        std::string modName = entityName;
        auto aliasIter = moduleAliasToName_.find(entityName);
        if (aliasIter != moduleAliasToName_.end()) {
          modName = aliasIter->second;
        }
        auto modInfoIter = sharedModuleData_->infos.find(modName);
        if (modInfoIter != sharedModuleData_->infos.end() && !modInfoIter->second.isNative &&
            modInfoIter->second.funcNames.count(funcName) > 0) {
          ssize_t modLocal = FindRealLocalIndex(entityName);
          ssize_t modGlobal = (modLocal == -1) ? FindGlobalSymbolIndex(entityName) : -1;
          if (modLocal != -1 || modGlobal != -1) {
            int callColLen = expr->columnEnd - expr->columnStart;
            if (callColLen < 1) {
              callColLen = 1;
            }
            InstCall loadMod = {
              .inst = (modGlobal != -1) ? Inst_LoadGlobal : (UseDictAccess() ? Inst_LoadName : Inst_LoadLocal),
              .offset = (modGlobal != -1) ? modGlobal : modLocal,
              .lineno = lineno,
              .colStart = funcNameExpr->columnStart,
              .colLen = callColLen};
            AddInstruction(loadMod);

            // Load the function slot from the namespace object
            ssize_t fnAttrIndex = AddSymbol(funcName);
            InstCall loadFn = {.inst = Inst_LoadAttr,
                               .offset = fnAttrIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
            AddInstruction(loadFn);

            if (!attrHasKw) {
              const auto &argsList = expr->expr.Call.list->expr.List;
              for (size_t i = 0; i < argsList.len; ++i) {
                CallExprHandler(argsList.values[i]);
              }
              InstCall call = {.inst = Inst_DoCall,
                               .offset = static_cast<ssize_t>(argsList.len),
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
              AddInstruction(call);
              LOG_D << "Call module namespace function: " << entityName << "." << funcName << " with " << argsList.len
                    << " args";
            } else {
              EmitKeywordArgs(attrPosArgs, attrKwPairs, lineno, funcNameExpr->columnStart, callColLen);
              GuardKwCallFieldWidth(attrPosArgs.size(), attrKwPairs.size(), expr->lineStart, expr->columnStart, 1);
              ssize_t packedOffset =
                (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
              InstCall call = {.inst = Inst_DoCallKw,
                               .offset = packedOffset,
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
              AddInstruction(call);
              LOG_D << "Call module namespace function (kw): " << entityName << "." << funcName << " with "
                    << attrPosArgs.size() << " pos args, " << attrKwPairs.size() << " kw args";
            }
            return true;
          }
        }
      }

      // Parent class method call: ParentClass.method(args)
      // Same-module classes are tracked in declaredClasses_; single-symbol
      // imports (import mod.Base as Base) are tracked in aliasToClass_ and map
      // to the DEFINING class name, which is what the runtime class lookup
      // (FindClassCodeIndex) knows. Both paths emit CallMethodExplicit with
      // the implicit this receiver -- binding this to the class object would
      // break this.attr access inside the parent body. Imported aliases also
      // carry their defining module so the runtime scopes the class lookup to
      // that module's code range: two modules can define classes with one
      // name, and bare-name resolution would hand the call to whichever
      // module loaded last.
      std::string parentTargetClassName;
      std::string parentDefiningModule;
      const bool parentIsImported = declaredClasses_.count(entityName) == 0;
      if (!parentIsImported) {
        parentTargetClassName = entityName;
      } else {
        auto importedClassIter = aliasToClass_.find(entityName);
        if (importedClassIter != aliasToClass_.end()) {
          parentTargetClassName = importedClassIter->second;
          auto importedModuleIter = aliasToClassModule_.find(entityName);
          if (importedModuleIter != aliasToClassModule_.end()) {
            parentDefiningModule = importedModuleIter->second;
          }
        }
      }
      if (!parentTargetClassName.empty() &&
          EmitParentClassMethodCall(parentTargetClassName, parentIsImported, entityName, funcName, expr, funcNameExpr,
                                    attrPosArgs, attrKwPairs, attrHasKw, parentDefiningModule)) {
        return true;
      }

      // Method call on this: this.method(args)
      if (entityName == "this") {
        // Load 'this' object
        ssize_t thisIndex = FindSymbolIndex("this");
        if (thisIndex == -1) {
          frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                       "'this' not defined in current context");
        }
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadThis = {.inst = Inst_LoadLocal,
                             .offset = thisIndex,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
        AddInstruction(loadThis);

        // Get method name index for CallMethodImm encoding
        ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
        Constant methodConst;
        methodConst.type = ConstType_str;
        methodConst.value.str = funcName.c_str();
        constantPool(CurrentCodeIndex()).emplace_back(methodConst);

        // Push arguments
        if (!attrHasKw) {
          const auto &argsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }
          // Call method (method name from const pool, no LoadConst needed)
          GuardMethodNameIndex(methodNameIndex, expr->lineStart, expr->columnStart);
          InstCall callMethod = {.inst = Inst_CallMethodImm,
                                 .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                                 .lineno = expr->lineStart,
                                 .colStart = expr->columnStart,
                                 .colLen = callColLen};
          AddInstruction(callMethod);
          LOG_D << "Call method this." << funcName;
        } else {
          // Has keyword args - try de-kwargs via class methodTable
          size_t classIdx = CurrentCode().parentClassCodeIndex;
          auto methodIter = codes_[classIdx].methodTable.find(funcName);
          if (methodIter != codes_[classIdx].methodTable.end()) {
            size_t totalArgs = DeKwargsAndEmitArgs(methodIter->second, 1, attrPosArgs, attrKwPairs, funcName, lineno,
                                                   funcNameExpr->columnStart, callColLen);
            GuardMethodNameIndex(methodNameIndex, expr->lineStart, expr->columnStart);
            InstCall callMethod = {.inst = Inst_CallMethodImm,
                                   .offset = (static_cast<ssize_t>(totalArgs) << 24) | methodNameIndex,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method this." << funcName << " (de-kwargs) with " << totalArgs << " args";
          } else {
            // Method code index not known - use CallMethodKw (needs method name on stack)
            InstCall loadMethodName = {.inst = Inst_LoadConst,
                                       .offset = methodNameIndex,
                                       .lineno = lineno,
                                       .colStart = funcNameExpr->columnStart,
                                       .colLen = callColLen};
            AddInstruction(loadMethodName);
            EmitKeywordArgs(attrPosArgs, attrKwPairs, lineno, funcNameExpr->columnStart, callColLen);
            GuardKwCallFieldWidth(attrPosArgs.size(), attrKwPairs.size(), expr->lineStart, expr->columnStart, 1);
            ssize_t packedOffset =
              (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
            InstCall callMethod = {.inst = Inst_CallMethodKw,
                                   .offset = packedOffset,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method this." << funcName << " (kw) with " << attrPosArgs.size() << " pos args, "
                  << attrKwPairs.size() << " kw args";
          }
        }
        return true;
      }

      // General object method call: obj.method(args). Only a declared local
      // of this scope (parameter, assignment, for-in/catch bind, import,
      // this) may load as a local: attribute-name strings interned for
      // LoadAttr/StoreAttr offsets during this.attr compilation share the
      // pool but own no frame slot. Those fall through to the scope chain
      // search below, which resolves bare class-attribute names via
      // this.attr.
      //
      // An entity that resolves nowhere is not a compile error either: the
      // module binding may be defined further down the file (module
      // statements run in order), so the name is loaded by identifier and
      // resolved at runtime -- the same path a bare read of the name takes.
      // An identifier that never binds raises NameError there.
      auto emitDeferredEntityLoad = [&]() {
        // Block-scoped name whose binding ended at block exit: the deferred
        // load would resolve the frame slot of the ended binding at runtime
        // (the same guiding error a bare read of the name raises). Intrinsic
        // names recover -- block-scoped shadowing ends with the block.
        {
          const auto expiredGlobalIdx = FindGlobalSymbolIndex(entityName);
          const bool expiredIsIntrinsic =
            expiredGlobalIdx != -1 && expiredGlobalIdx < static_cast<ssize_t>(intrinsicSize_);
          if (NameExpired(CurrentCodeIndex(), entityName) && !expiredIsIntrinsic) {
            frontend::RaiseFrontendFatal(parser_->filename(), funcNameExpr->lineStart, funcNameExpr->columnStart, 1,
                                         "'" + entityName +
                                           "' is not visible here: it was created inside a block and died at "
                                           "block exit (block scoping)");
          }
        }
        int entityColLen = funcNameExpr->columnEnd - funcNameExpr->columnStart;
        if (entityColLen < 1) {
          entityColLen = 1;
        }
        InstCall load = {.inst = Inst_LoadName,
                         .offset = AddSymbol(entityName),
                         .lineno = lineno,
                         .colStart = funcNameExpr->columnStart,
                         .colLen = entityColLen};
        AddInstruction(load);
        LOG_D << "Deferred entity load by name: " << entityName;
      };
      bool entityIsRealLocal = false;
      ssize_t objIndex = FindRealLocalIndex(entityName);
      if (objIndex != -1) {
        entityIsRealLocal = true;
        // Reading the receiver reads the binding: a bare-declared name no
        // path has assigned yet cannot be called through.
        if (NameMaybeUnassignedIn(CurrentCodeIndex(), entityName)) {
          RejectMaybeUnassignedRead(entityName, funcNameExpr->lineStart, funcNameExpr->columnStart, 1);
        }
      }
      // Scope-chain hit first (the same order CompileName's read path
      // applies): a name an enclosing scope currently maps captures by
      // frame slot. The forward-local path below is only for names no
      // enclosing scope maps yet -- the enclosing body assigns them later
      // in its body, so the capture precedes the module tier and the
      // parent local shadows a same-name module binding. Taking the
      // forward path for a mapped name would bind by NAME at closure
      // creation, and a re-bound block-scoped name has several same-name
      // pool entries: the runtime search picks an earlier block's dead
      // slot and the closure reads void.
      size_t receiverChainCodeIndex = 0;
      int receiverChainDepth = 0;
      const ssize_t receiverChainIdx =
        objIndex == -1 ? FindSymbolInScopeChain(entityName, receiverChainCodeIndex, receiverChainDepth) : -1;
      // The chain mapped the name in an enclosing non-class scope: that
      // binding is a local of that scope and shadows a same-name module
      // binding (the same order CompileName's read path applies).
      const bool receiverChainMappedLocal =
        receiverChainIdx != -1 && receiverChainDepth > 0 && codes_[receiverChainCodeIndex].type != CodeClass;
      const bool receiverChainCapturesSlot =
        receiverChainMappedLocal && codes_[receiverChainCodeIndex].localDeclNames.count(entityName) > 0;
      bool fwdCapturedEntity = false;
      if (objIndex == -1 && !receiverChainCapturesSlot && !IsEnclosingClassMember(entityName) &&
          CurrentCode().type == CodeFunction) {
        int fwdDepth = FindForwardLocalDepth(entityName);
        if (fwdDepth > 0) {
          int callColLen = expr->columnEnd - expr->columnStart;
          if (callColLen < 1) {
            callColLen = 1;
          }
          ssize_t upvalIndex = UpvalueIndexForName(entityName);
          PropagateFreeVar(entityName, fwdDepth, -1, 0, false);
          MarkOuterNameRead(entityName);
          InstCall loadObj = {.inst = Inst_LoadUpvalue,
                              .offset = upvalIndex,
                              .lineno = lineno,
                              .colStart = funcNameExpr->columnStart,
                              .colLen = callColLen};
          AddInstruction(loadObj);
          LOG_D << "Load forward-local entity from outer scope: " << entityName << " depth " << fwdDepth;
          fwdCapturedEntity = true;
        }
      }
      // Attribute-first receiver resolution: a bare class
      // member skips the global tier -- an intrinsic head slot of the same
      // name (attr 'input' vs builtin input()) would otherwise win it, emit
      // a bogus LoadGlobal and NameError at runtime. The scope-chain class
      // branch below loads the member via this.attr.
      // A same-name module binding must not shadow an enclosing local
      // either: when the chain mapped the receiver in an enclosing function
      // scope, skip the global tier entirely -- the chain branch below
      // captures that local by frame slot (or defers it), and a LoadGlobal
      // here would silently read the module binding instead (a closure
      // capturing a function local that a later statement re-binds read
      // void this way whenever a same-name module binding existed).
      if (!fwdCapturedEntity && objIndex == -1 && !receiverChainMappedLocal && !IsEnclosingClassMember(entityName)) {
        objIndex = FindGlobalSymbolIndex(entityName);
        if (objIndex != -1 && NameExpired(0, entityName)) {
          if (objIndex >= static_cast<ssize_t>(intrinsicSize_)) {
            frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                         "'" + entityName +
                                           "' is not visible here: it was created inside a block and died at "
                                           "block exit (block scoping)");
          }
          objIndex = -1;
        }
      }
      if (fwdCapturedEntity) {
        // Entity already pushed via the forward-local upvalue.
      } else if (objIndex == -1) {
        // Check scope chain for symbols from outer scopes (e.g., module imports in parent function)
        const auto scopeChainIndex = receiverChainIdx;
        size_t foundCodeIndex = receiverChainCodeIndex;
        int depth = receiverChainDepth;
        if (scopeChainIndex != -1 && depth > 0) {
          // Check if the found scope is a class -- class attributes are on the object instance,
          // accessible via this.attr, not as upvalues (init frame is temporary and destroyed).
          if (codes_[foundCodeIndex].type == CodeClass) {
            ssize_t thisIndex = FindSymbolIndex("this");
            if (thisIndex != -1) {
              int callColLen = expr->columnEnd - expr->columnStart;
              if (callColLen < 1) {
                callColLen = 1;
              }
              InstCall loadThis = {.inst = Inst_LoadLocal,
                                   .offset = thisIndex,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
              AddInstruction(loadThis);
              ssize_t attrIndex = AddSymbol(entityName);
              MarkClassAttrRef(entityName);
              InstCall loadEntity = {.inst = Inst_LoadAttr,
                                     .offset = attrIndex,
                                     .lineno = lineno,
                                     .colStart = funcNameExpr->columnStart,
                                     .colLen = callColLen};
              AddInstruction(loadEntity);
              LOG_D << "Load class attr for method call: this." << entityName;
            } else {
              frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                           "'this' not found in class method");
            }
          } else {
            // Found in parent scope. Only a real local of that scope
            // (parameter, assignment, for-in, catch, import, nested
            // declaration) can be captured as an upvalue: method pools also
            // hold attribute-name strings added as LoadAttr/StoreAttr
            // offsets during this.attr compilation, and capturing one of
            // those reads a frame slot nothing ever wrote. Bare attribute
            // names resolve through the captured 'this' instead, matching
            // the bare-name read and write of the same name in the method
            // body (implicit this).
            bool foundIsRealLocal = codes_[foundCodeIndex].localDeclNames.count(entityName) > 0;
            size_t foundClassIdx = codes_[foundCodeIndex].parentClassCodeIndex;
            bool nameIsClassAttr = foundClassIdx > 0 && foundClassIdx < codes_.size() &&
                                   codes_[foundClassIdx].type == CodeClass &&
                                   codes_[foundClassIdx].classAttrNames.count(entityName) > 0;
            size_t thisCodeIndex = 0;
            int thisDepth = 0;
            auto thisScopeIndex = FindSymbolInScopeChain("this", thisCodeIndex, thisDepth);
            int callColLen = expr->columnEnd - expr->columnStart;
            if (callColLen < 1) {
              callColLen = 1;
            }
            if (!foundIsRealLocal && nameIsClassAttr && thisScopeIndex != -1 && thisDepth > 0) {
              ssize_t thisUpvalIndex = UpvalueIndexForName("this");
              PropagateFreeVar("this", thisDepth, thisScopeIndex, thisCodeIndex, false);

              InstCall loadThis = {.inst = Inst_LoadUpvalue,
                                   .offset = thisUpvalIndex,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
              AddInstruction(loadThis);

              ssize_t attrIndex = AddSymbol(entityName);
              if (FlatAttrRegistrationAllowed(foundClassIdx, entityName)) {
                auto _flatIter = codes_[foundClassIdx].attrNameToFlatIndex.find(entityName);
                if (_flatIter != codes_[foundClassIdx].attrNameToFlatIndex.end()) {
                  codes_[CurrentCodeIndex()].symIdxToFlatAttrIndex.Insert(static_cast<uint32_t>(attrIndex),
                                                                          _flatIter->second);
                }
              }
              InstCall loadEntity = {.inst = Inst_LoadAttr,
                                     .offset = attrIndex,
                                     .lineno = lineno,
                                     .colStart = funcNameExpr->columnStart,
                                     .colLen = callColLen};
              AddInstruction(loadEntity);
              LOG_D << "Load class attr for method call via captured this." << entityName;
            } else if (foundIsRealLocal) {
              if (NameMaybeUnassignedIn(foundCodeIndex, entityName)) {
                RejectMaybeUnassignedRead(entityName, funcNameExpr->lineStart, funcNameExpr->columnStart, 1);
              }
              ssize_t upvalIndex = UpvalueIndexForName(entityName);
              PropagateFreeVar(entityName, depth, scopeChainIndex, foundCodeIndex, false);
              InstCall loadObj = {.inst = Inst_LoadUpvalue,
                                  .offset = upvalIndex,
                                  .lineno = lineno,
                                  .colStart = funcNameExpr->columnStart,
                                  .colLen = callColLen};
              AddInstruction(loadObj);
              LOG_D << "Load object from outer scope: " << entityName << " depth " << depth;
            } else {
              emitDeferredEntityLoad();
            }
          }
        } else {
          emitDeferredEntityLoad();
        }
      } else if (entityIsRealLocal) {
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadObj = {.inst = (UseDictAccess() && entityName != "this") ? Inst_LoadName : Inst_LoadLocal,
                            .offset = objIndex,
                            .lineno = lineno,
                            .colStart = funcNameExpr->columnStart,
                            .colLen = callColLen};
        AddInstruction(loadObj);
      } else if (CurrentCode().type == CodeFunction && objIndex >= 0 && IsLiveBlockBinding(0, objIndex)) {
        // Module-level block binding (a per-iteration loop element, a
        // block-owned name): capture it like an enclosing local (the same
        // rule CompileName's read path applies). The binding is scoped to
        // the block or to the iteration - a global load would read the
        // namespace, which never sees block-owned values.
        if (NameMaybeUnassignedIn(0, entityName)) {
          RejectMaybeUnassignedRead(entityName, funcNameExpr->lineStart, funcNameExpr->columnStart, 1);
        }
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        ssize_t upvalIndex = UpvalueIndexForName(entityName);
        PropagateFreeVar(entityName, 0, objIndex, 0, true);
        MarkOuterNameRead(entityName);
        InstCall loadObj = {.inst = Inst_LoadUpvalue,
                            .offset = upvalIndex,
                            .lineno = lineno,
                            .colStart = funcNameExpr->columnStart,
                            .colLen = callColLen};
        AddInstruction(loadObj);
      } else {
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadObj = {.inst = Inst_LoadGlobal,
                            .offset = objIndex,
                            .lineno = lineno,
                            .colStart = funcNameExpr->columnStart,
                            .colLen = callColLen};
        AddInstruction(loadObj);
      }

      // Get method name index for CallMethodImm encoding
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
      Constant methodConst;
      methodConst.type = ConstType_str;
      methodConst.value.str = funcName.c_str();
      constantPool(CurrentCodeIndex()).emplace_back(methodConst);

      // Push arguments
      if (!attrHasKw) {
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        GuardMethodNameIndex(methodNameIndex, expr->lineStart, expr->columnStart);
        InstCall callMethod = {.inst = Inst_CallMethodImm,
                               .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
        AddInstruction(callMethod);
        LOG_D << "Call method " << entityName << "." << funcName;
      } else {
        // Has keyword args - use CallMethodKw (dynamic target, object type unknown)
        InstCall loadMethodName = {.inst = Inst_LoadConst,
                                   .offset = methodNameIndex,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
        AddInstruction(loadMethodName);
        EmitKeywordArgs(attrPosArgs, attrKwPairs, lineno, funcNameExpr->columnStart, callColLen);
        GuardKwCallFieldWidth(attrPosArgs.size(), attrKwPairs.size(), expr->lineStart, expr->columnStart, 1);
        ssize_t packedOffset =
          (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
        InstCall callMethod = {.inst = Inst_CallMethodKw,
                               .offset = packedOffset,
                               .lineno = expr->lineStart,
                               .colStart = expr->columnStart,
                               .colLen = callColLen};
        AddInstruction(callMethod);
        LOG_D << "Call method " << entityName << "." << funcName << " (kw) with " << attrPosArgs.size() << " pos args, "
              << attrKwPairs.size() << " kw args";
      }
      return true;
    }

    // Module-qualified parent class method call: mod.Class.method(args)
    // Same CallMethodExplicit shape as the plain-name forms above; the entity
    // is a module namespace attribute instead of a bare class name. Without
    // this branch the class object itself becomes the receiver and this.attr
    // inside the body fails.
    if (entity->type == ExprType_Attribute && attr->type == ExprType_Name &&
        entity->expr.Attribute.entity->type == ExprType_Name &&
        entity->expr.Attribute.attribute->type == ExprType_Name) {
      const auto &nsName = *entity->expr.Attribute.entity->expr.Name.identifier;
      const auto &nsClassName = *entity->expr.Attribute.attribute->expr.Name.identifier;
      std::string modName = nsName;
      auto modAliasIter = moduleAliasToName_.find(nsName);
      if (modAliasIter != moduleAliasToName_.end()) {
        modName = modAliasIter->second;
      }
      auto nsModInfoIter = sharedModuleData_->infos.find(modName);
      if (nsModInfoIter != sharedModuleData_->infos.end() && nsModInfoIter->second.classNames.count(nsClassName) > 0) {
        // modName is the canonical module name (moduleAliasToName_ resolves
        // the namespace alias), the same key the runtime's module registry
        // keys its code ranges on - the lookup stays scoped to the defining
        // module regardless of which same-named module loaded later.
        if (EmitParentClassMethodCall(nsClassName, true, nsName + "." + nsClassName, *attr->expr.Name.identifier, expr,
                                      funcNameExpr, attrPosArgs, attrKwPairs, attrHasKw, modName)) {
          return true;
        }
      }
    }

    // Not a namespace call - handle as method call (obj.method(args))
    // For method calls, we need: [object, methodName, args...] on stack, then CallMethod

    // Load the object
    CallExprHandler(entity);

    // Get method name index for CallMethodImm encoding
    const auto &attrName = *attr->expr.Name.identifier;
    ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
    Constant methodConst;
    methodConst.type = ConstType_str;
    methodConst.value.str = attrName.c_str();
    constantPool(CurrentCodeIndex()).emplace_back(methodConst);
    int callColLen = expr->columnEnd - expr->columnStart;
    if (callColLen < 1) {
      callColLen = 1;
    }

    // Push arguments
    if (!attrHasKw) {
      const auto &argsList = expr->expr.Call.list->expr.List;
      for (size_t i = 0; i < argsList.len; ++i) {
        CallExprHandler(argsList.values[i]);
      }
      // CallMethodImm instruction (stack: [object, args...], method name from const pool)
      GuardMethodNameIndex(methodNameIndex, expr->lineStart, expr->columnStart);
      InstCall callMethod = {.inst = Inst_CallMethodImm,
                             .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = callColLen};
      AddInstruction(callMethod);
      LOG_D << "Call method: " << attrName << " with " << argsList.len << " args";
    } else {
      // Has keyword args - use CallMethodKw (dynamic target)
      InstCall loadMethodName = {.inst = Inst_LoadConst,
                                 .offset = methodNameIndex,
                                 .lineno = funcNameExpr->lineStart,
                                 .colStart = funcNameExpr->columnStart,
                                 .colLen = callColLen};
      AddInstruction(loadMethodName);
      EmitKeywordArgs(attrPosArgs, attrKwPairs, funcNameExpr->lineStart, funcNameExpr->columnStart, callColLen);
      GuardKwCallFieldWidth(attrPosArgs.size(), attrKwPairs.size(), expr->lineStart, expr->columnStart, 1);
      ssize_t packedOffset =
        (static_cast<ssize_t>(attrPosArgs.size()) << 20) | static_cast<ssize_t>(attrKwPairs.size());
      InstCall callMethod = {.inst = Inst_CallMethodKw,
                             .offset = packedOffset,
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = callColLen};
      AddInstruction(callMethod);
      LOG_D << "Call method: " << attrName << " (kw) with " << attrPosArgs.size() << " pos args, " << attrKwPairs.size()
            << " kw args";
    }
    return true;
  }

  if (funcNameExpr->type == ExprType_Name) {
    const auto &funcName = *funcNameExpr->expr.Name.identifier;
    const auto lineno = funcNameExpr->lineStart;

    // A call to another graph from inside a graph body crashes the graph
    // executor at runtime (nested graph context is not propagated): reject
    // it at compile time with the extraction workaround.
    // A same-named local in the graph body shadows the graph and stays a
    // plain call.
    if (CurrentCode().type == CodeGraph && FindSymbolIndex(funcName) == -1) {
      auto gidx = FindGlobalSymbolIndex(funcName);
      if (gidx != -1 && graphSymbolIndexes_.count(gidx) > 0) {
        frontend::RaiseFrontendFatal(
          parser_->filename(), lineno, funcNameExpr->columnStart,
          funcNameExpr->columnEnd > funcNameExpr->columnStart ? funcNameExpr->columnEnd - funcNameExpr->columnStart : 1,
          "calling graph '" + funcName +
            "' from inside another graph is not supported yet (nested graph context is not propagated); "
            "inline the body or restructure with ops nodes");
      }
    }

    // Separate positional args and keyword arg pairs from the args list
    std::vector<ExprConstPtr> positionalArgs;
    std::vector<std::pair<std::string, ExprConstPtr>> keywordPairs;
    bool hasKeywordArgs = false;
    if (expr->expr.Call.list != nullptr) {
      const auto &argsList = expr->expr.Call.list->expr.List;
      for (size_t i = 0; i < argsList.len; ++i) {
        if (IsKeywordArgPair(argsList.values[i])) {
          keywordPairs.emplace_back(GetKeywordArgName(argsList.values[i]), GetKeywordArgValue(argsList.values[i]));
        } else {
          positionalArgs.emplace_back(argsList.values[i]);
        }
      }
      hasKeywordArgs = !keywordPairs.empty();
    }

    const auto index = FindGlobalSymbolIndex(funcName);
    // Skip the intrinsic fast-path when a local binding (function-scope
    // import like 'import mod.Add as sum') or a module-scope shadowed
    // intrinsic overrides the builtin. Fall through to the normal
    // LoadLocal/LoadGlobal + DoCall path below.
    const auto shadowLocalIdx = FindSymbolIndex(funcName);
    const bool shadowedByLocal = (CurrentCode().type != CodeModule && functionShadowedIntrinsics_.count(funcName) > 0 &&
                                  shadowLocalIdx != -1 && !IsOuterScopeSymbol(funcName));
    const bool shadowedInModule =
      (index != -1 && index < intrinsicSize_ && moduleScopeShadowedIntrinsics_.count(index) > 0);
    if (index != -1 && index < intrinsicSize_ && !shadowedByLocal && !shadowedInModule) {  // Call intrinsic.
      if (funcName == "recover" && finallyBodyDepth_ == 0) {
        // recover() consumes (or misses) an in-flight panic -
        // outside a finally block the call is a silent programming error,
        // rejected here instead of returning a misleading void at runtime.
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                     "recover() is only allowed inside a finally block");
      }
      // Only a whitelist of intrinsics accept keyword arguments; the rest reject them.
      bool intrinsicAllowsKw = (funcName == "sorted");
      if (hasKeywordArgs && !intrinsicAllowsKw) {
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                     "intrinsic function '" + funcName + "' does not support keyword arguments");
      }
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstCall loadIntrinsic = {.inst = Inst_LoadIntrin,
                                .offset = index,
                                .lineno = lineno,
                                .colStart = funcNameExpr->columnStart,
                                .colLen = callColLen};
      LOG_D << "intrinsic name: " << funcName << ", index: " << loadIntrinsic.offset << ", size: " << intrinsicSize_;
      AddInstruction(loadIntrinsic);

      // Push arguments. Intrinsics that accept kwargs use the standard kwarg
      // stack layout: posArgs, then kwNameStr+kwValue pairs.
      const auto &argsList = expr->expr.Call.list->expr.List;
      if (hasKeywordArgs) {
        EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
      } else {
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
      }
      int colStart, colLen;
      if (funcName == "assert") {
        // Point ^ inside parentheses: assert(^~~~~~~)
        const auto &group = expr->expr.Call.list;
        colStart = group->columnStart + 1;
        colLen = group->columnEnd - group->columnStart - 2;
        if (colLen < 1) {
          colLen = 1;
        }
      } else {
        colStart = expr->columnStart;
        colLen = expr->columnEnd - expr->columnStart;
        if (colLen < 1) {
          colLen = 1;
        }
      }
      if (hasKeywordArgs) {
        GuardKwCallFieldWidth(positionalArgs.size(), keywordPairs.size(), expr->lineStart, colStart, colLen);
      }
      InstCall call = {.inst = Inst_CallIntrin,
                       .offset = hasKeywordArgs
                                   ? (kIntrinsicKwCallMark | (static_cast<ssize_t>(positionalArgs.size()) << 20) |
                                      static_cast<ssize_t>(keywordPairs.size()))
                                   : static_cast<ssize_t>(argsList.len),
                       .lineno = expr->lineStart,
                       .colStart = colStart,
                       .colLen = colLen};
      AddInstruction(call);
      return true;
    }

    const auto localIndex = FindSymbolIndex(funcName);
    const auto globalIndex = FindGlobalSymbolIndex(funcName);
    // Calling a bare-declared name is reading it: the declaration may not
    // have been assigned yet.
    if (localIndex != -1 && NameMaybeUnassignedIn(CurrentCodeIndex(), funcName)) {
      RejectMaybeUnassignedRead(funcName, funcNameExpr->lineStart, funcNameExpr->columnStart, 1);
    }
    // Block-scoped callee whose binding ended at block exit. A mapped
    // pool entry whose block binding ended is not visible here (intrinsic
    // names recover); the deferred fallback below carries the same gate for
    // unmapped names.
    if (localIndex == -1 && globalIndex != -1 && NameExpired(0, funcName) &&
        globalIndex >= static_cast<ssize_t>(intrinsicSize_)) {
      frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, 1,
                                   "'" + funcName +
                                     "' is not visible here: it was created inside a block and died at "
                                     "block exit (block scoping)");
    }

    // Also check scope chain for nested classes
    size_t foundCodeIndex;
    int depth;
    auto scopeChainIndex = FindSymbolInScopeChain(funcName, foundCodeIndex, depth);
    if (std::getenv("AL_UV_DEBUG") != nullptr && funcName == "mk") {
      std::fprintf(stderr, "[UVDBG] call-resolve mk local=%zd global=%zd chain=%zd depth=%d stack=%zu code=%s\n",
                   localIndex, globalIndex, scopeChainIndex, depth, codeStack_.size(), CurrentCode().name.c_str());
    }

    // Check if this is a class or class alias (before checking local/global function)
    // Classes use NewObject, aliases of classes also use NewObject
    std::string actualClassName;
    bool isClassOrAlias = false;

    if (declaredClasses_.count(funcName) > 0) {
      // Direct class name
      actualClassName = funcName;
      isClassOrAlias = true;
    } else if (aliasToClass_.count(funcName) > 0) {
      // Class alias
      actualClassName = aliasToClass_[funcName];
      isClassOrAlias = true;
    }

    if (isClassOrAlias) {
      // Whole-call span for compile-error carets (^~~~) reported below: the
      // initializer call itself is the offending construct.
      int callSpanStart = expr->columnStart;
      int callSpanLen = expr->columnEnd - expr->columnStart;
      if (callSpanLen < 1) {
        callSpanLen = 1;
      }

      // Get class attribute info (use actual class name, not alias name).
      // A declared class of this compilation unit without a ClassInfo entry is
      // still being compiled (e.g. a later sibling nested class referenced from
      // an earlier one) -- reject with a guiding error instead of falling back
      // to an empty attribute table, which produced misleading "(max: 0)"
      // arity errors. Imported-class aliases never take this path: their actual
      // class name is not in declaredClasses_.
      auto classInfoIter = classInfos_.find(actualClassName);
      if (classInfoIter == classInfos_.end() && declaredClasses_.count(actualClassName) > 0) {
        frontend::RaiseFrontendFatal(
          parser_->filename(), lineno, callSpanStart, callSpanLen,
          "class '" + actualClassName + "' is still being compiled and cannot be instantiated yet");
      }
      const ClassInfo info = (classInfoIter != classInfos_.end()) ? classInfoIter->second : ClassInfo();

      // Case 1: Class name alone (no args) - treat as alias, just load class slot
      // Case 2: Class() empty initializer - create object with defaults
      // Case 3: Class(attr=val) named initializer - create object with named args
      // Case 4: Class(val1, val2) sequential initializer - create object with positional args

      // Find class symbol in local, global, or scope chain
      ssize_t classSymbolIndex = -1;
      bool loadFromScopeChain = false;
      ssize_t scopeChainUpvalIndex = -1;

      if (globalIndex != -1) {
        classSymbolIndex = globalIndex;
      } else if (localIndex != -1 && !IsOuterScopeSymbol(funcName)) {
        // Use local only if NOT from outer scope (avoid using LoadLocal for closure symbols)
        classSymbolIndex = localIndex;
      } else if (scopeChainIndex != -1 && depth > 0) {
        // Found in parent scope (nested class in parent class/function)
        // Class attributes (including nested classes) are on the object instance,
        // accessible via this.attr, not as upvalues (init frame is temporary).
        if (codes_[foundCodeIndex].type == CodeClass) {
          // Load nested class via this.attr (class is stored as object attribute)
          ssize_t thisIndex = FindSymbolIndex("this");
          if (thisIndex != -1) {
            loadFromScopeChain = false;  // Use this.attr instead of LoadUpvalue
            classSymbolIndex = -2;       // Special marker: load via this.attr
          } else {
            // Fallback to upvalue if 'this' not available
            loadFromScopeChain = true;
            classSymbolIndex = scopeChainIndex;
            scopeChainUpvalIndex = UpvalueIndexForName(funcName);
            PropagateFreeVar(funcName, depth, scopeChainIndex, foundCodeIndex, false);
          }
        } else {
          loadFromScopeChain = true;
          classSymbolIndex = scopeChainIndex;
          scopeChainUpvalIndex = UpvalueIndexForName(funcName);
          PropagateFreeVar(funcName, depth, scopeChainIndex, foundCodeIndex, false);
        }
      }

      if (classSymbolIndex == -1) {
        int nameSpanLen = funcNameExpr->columnEnd - funcNameExpr->columnStart;
        if (nameSpanLen < 1) {
          nameSpanLen = 1;
        }
        frontend::RaiseFrontendFatal(parser_->filename(), lineno, funcNameExpr->columnStart, nameSpanLen,
                                     "class '" + funcName + "' symbol not found");
      }

      // Check if this has parentheses (expr->expr.Call.list != nullptr means Call expression)
      if (expr->expr.Call.list == nullptr) {
        // Case 1: Class name alone - just load class slot (alias)
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        if (classSymbolIndex == -2) {
          // Load nested class via this.attr -- mark as outer scope symbol
          // so subsequent references also use this.attr (not LoadLocal)
          MarkClassAttrRef(funcName);
          ssize_t thisIndex = FindSymbolIndex("this");
          InstCall loadThis = {.inst = Inst_LoadLocal,
                               .offset = thisIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadThis);
          ssize_t attrIndex = AddSymbol(funcName);
          InstCall loadAttr = {.inst = Inst_LoadAttr,
                               .offset = attrIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadAttr);
          LOG_D << "Load nested class alias: " << funcName << " via this." << funcName;
        } else {
          InstType loadInst =
            loadFromScopeChain ? Inst_LoadUpvalue : (globalIndex != -1 ? Inst_LoadGlobal : Inst_LoadLocal);
          ssize_t loadOffset = loadFromScopeChain ? scopeChainUpvalIndex : classSymbolIndex;
          InstCall loadClass = {.inst = loadInst,
                                .offset = loadOffset,
                                .lineno = lineno,
                                .colStart = funcNameExpr->columnStart,
                                .colLen = callColLen};
          AddInstruction(loadClass);
          LOG_D << "Load class alias: " << funcName << (loadFromScopeChain ? " (from upvalue)" : "");
        }
        return true;
      }

      // Has parentheses - this is an initializer
      // Load class slot first
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      if (classSymbolIndex == -2) {
        // Load nested class via this.attr -- mark as outer scope symbol
        UpvalueIndexForName(funcName);  // Add to outerScopeSymbolVec_ for IsOuterScopeSymbol check
        ssize_t thisIndex = FindSymbolIndex("this");
        InstCall loadThis = {.inst = Inst_LoadLocal,
                             .offset = thisIndex,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
        AddInstruction(loadThis);
        ssize_t attrIndex = AddSymbol(funcName);
        InstCall loadAttr = {.inst = Inst_LoadAttr,
                             .offset = attrIndex,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
        AddInstruction(loadAttr);
        LOG_D << "Load nested class: " << funcName << " via this." << funcName;
      } else {
        InstType loadInst =
          loadFromScopeChain ? Inst_LoadUpvalue : (globalIndex != -1 ? Inst_LoadGlobal : Inst_LoadLocal);
        ssize_t loadOffset = loadFromScopeChain ? scopeChainUpvalIndex : classSymbolIndex;
        InstCall loadClass = {.inst = loadInst,
                              .offset = loadOffset,
                              .lineno = lineno,
                              .colStart = funcNameExpr->columnStart,
                              .colLen = callColLen};
        AddInstruction(loadClass);
      }

      const auto &argsList = expr->expr.Call.list->expr.List;

      // Determine initializer style: named (attr=val) or sequential (val1, val2)
      // The legacy 'name(list)' sugar (attr bound to the argument list) counts
      // ONLY when the callee name is an actual attribute of the class --
      // otherwise a bare call in first position (Inner(Get())) is a plain
      // positional value and must compile as one.
      auto legacySugarTarget = [&info, this, &funcName](const ExprConstPtr &elem) {
        if (elem == nullptr || elem->type != ExprType_Call || elem->expr.Call.function == nullptr ||
            elem->expr.Call.function->type != ExprType_Name) {
          return false;
        }
        const std::string &callee = *elem->expr.Call.function->expr.Name.identifier;
        if (std::find(info.attrNames.begin(), info.attrNames.end(), callee) != info.attrNames.end()) {
          return true;
        }
        auto initIter = importedClassInits_.find(funcName);
        if (initIter != importedClassInits_.end()) {
          const auto &init = initIter->second;
          return std::find(init.attrNames.begin(), init.attrNames.end(), callee) != init.attrNames.end();
        }
        return false;
      };
      bool isNamedInitializer = false;
      if (argsList.len > 0) {
        ExprConstPtr firstElem = argsList.values[0];
        if (IsKeywordArgPair(firstElem)) {
          isNamedInitializer = true;
        } else if (legacySugarTarget(firstElem)) {
          isNamedInitializer = true;
        }
      }

      // Imported class with keyword arguments: no compiler-side ClassInfo
      // exists (the attribute table lives in the defining module), so the
      // initializer cannot be expanded at compile time. Defer binding to the
      // runtime keyword-arg path -- the VM matches arguments against the
      // class's argNames (named init through symbol-imported
      // classes and aliases). This also covers mixed positional +
      // named argument lists, which the sequential alias path cannot express.
      // Form detection: a 'name=value' pair anywhere makes this the kw form
      // (mixed positional + named lists are supported for imported classes);
      // the legacy 'name(list)' sugar counts only in FIRST
      // position -- a class-construction call in a later argument position
      // (B(7, 8, S(), "owner")) is a plain positional value, not a binding.
      bool argsHaveKwPairs = false;
      for (size_t i = 0; i < argsList.len; ++i) {
        ExprConstPtr argExpr = argsList.values[i];
        if (IsKeywordArgPair(argExpr)) {
          argsHaveKwPairs = true;
          break;
        }
        if (i == 0 && legacySugarTarget(argExpr)) {
          argsHaveKwPairs = true;
          break;
        }
      }
      if (classInfoIter == classInfos_.end() && argsHaveKwPairs) {
        std::vector<ExprConstPtr> runPosArgs;
        std::vector<std::pair<std::string, ExprConstPtr>> runKwPairs;
        for (size_t i = 0; i < argsList.len; ++i) {
          ExprConstPtr pairExpr = argsList.values[i];
          if (IsKeywordArgPair(pairExpr)) {
            runKwPairs.emplace_back(GetKeywordArgName(pairExpr), GetKeywordArgValue(pairExpr));
          } else if (i == 0 && legacySugarTarget(pairExpr)) {
            // Legacy 'name(list)' sugar, first position only and only when the
            // callee names a real attribute (the form selector above matched
            // it). Calls in later argument positions are plain positional
            // values -- e.g. inline class constructions.
            runKwPairs.emplace_back(*pairExpr->expr.Call.function->expr.Name.identifier, pairExpr->expr.Call.list);
          } else {
            runPosArgs.emplace_back(pairExpr);
          }
        }
        int kwCallColLen = expr->columnEnd - expr->columnStart;
        if (kwCallColLen < 1) {
          kwCallColLen = 1;
        }
        // Compile-time validation against the imported class's initializer
        // table: positional args cover the first N attributes (runtime kw
        // fills positionally), keyword args cover by name; bare attributes
        // left uncovered are rejected here.
        {
          auto initIter = importedClassInits_.find(funcName);
          if (initIter != importedClassInits_.end()) {
            const auto &init = initIter->second;
            std::string importedClassName = actualClassName;
            if (runPosArgs.size() > init.attrNames.size()) {
              frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                           "too many arguments (" + std::to_string(runPosArgs.size()) +
                                             ") for class '" + importedClassName +
                                             "' (max: " + std::to_string(init.attrNames.size()) + ")");
            }
            std::unordered_set<std::string> covered;
            for (size_t i = 0; i < runPosArgs.size() && i < init.attrNames.size(); ++i) {
              covered.insert(init.attrNames[i]);
            }
            for (const auto &kw : runKwPairs) {
              bool known = false;
              for (const auto &an : init.attrNames) {
                if (an == kw.first) {
                  known = true;
                  break;
                }
              }
              if (!known) {
                frontend::RaiseFrontendFatal(
                  parser_->filename(), lineno, expr->columnStart, callColLen,
                  "class '" + importedClassName + "' has no attribute named '" + kw.first + "'");
              }
              covered.insert(kw.first);
            }
            for (size_t i = 0; i < init.attrNames.size(); ++i) {
              if (!init.hasDefault[i] && !init.isWeak[i] && covered.count(init.attrNames[i]) == 0) {
                frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                             "initializer must provide value for attribute '" + init.attrNames[i] +
                                               "' (class '" + importedClassName + "' has no default value)");
              }
            }
          }
        }
        EmitKeywordArgs(runPosArgs, runKwPairs, lineno, funcNameExpr->columnStart, kwCallColLen);
        GuardKwCallFieldWidth(runPosArgs.size(), runKwPairs.size(), expr->lineStart, expr->columnStart, 1);
        ssize_t packedOffset =
          (static_cast<ssize_t>(runPosArgs.size()) << 20) | static_cast<ssize_t>(runKwPairs.size());
        InstCall newObjKw = {.inst = Inst_DoCallKw,
                             .offset = packedOffset,
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = kwCallColLen};
        AddInstruction(newObjKw);
        LOG_D << "Imported class initializer (runtime kw): " << funcName << " (class " << actualClassName << ") with "
              << runPosArgs.size() << " pos args, " << runKwPairs.size() << " kw args";
        return true;
      }

      if (isNamedInitializer) {
        // Case 3: Named initializer - Class(attr=val, attr2=val2)
        // Collect user-specified values
        std::unordered_map<std::string, ExprConstPtr> userValues;
        for (size_t i = 0; i < argsList.len; ++i) {
          ExprConstPtr pairExpr = argsList.values[i];
          if (IsKeywordArgPair(pairExpr)) {
            const auto &attrName = GetKeywordArgName(pairExpr);
            userValues[attrName] = GetKeywordArgValue(pairExpr);
          } else if (legacySugarTarget(pairExpr)) {
            // Legacy 'name(list)' sugar: bind the named attribute to the
            // argument list. Bare calls whose callee is not an attribute are
            // plain positional values and have no slot in named mode -- keep
            // the pre-existing drop rather than inventing a binding.
            const auto &attrName = *pairExpr->expr.Call.function->expr.Name.identifier;
            userValues[attrName] = pairExpr->expr.Call.list;
          }
        }

        // Push by attribute order, fill unspecified with defaults
        for (size_t i = 0; i < info.attrNames.size(); ++i) {
          const std::string &attrName = info.attrNames[i];
          auto userValIter = userValues.find(attrName);
          if (userValIter != userValues.end()) {
            // User provided value - compile it
            CallExprHandler(userValIter->second);
          } else if (info.attrDefaults[i] != nullptr) {
            // Has default value. An accessor property's default bypasses the
            // setter: push the placeholder, the runtime constants fallback
            // writes the backing slot directly (constructor ARGUMENTS go
            // through the setter; declared defaults do not).
            const auto &defaultClassCode = codes_[info.classCodeIndex];
            const bool isAccessorAttr = defaultClassCode.classGetterNames.count(attrName) > 0 ||
                                        defaultClassCode.classSetterNames.count(attrName) > 0;
            if (isAccessorAttr) {
              int callColLen = expr->columnEnd - expr->columnStart;
              if (callColLen < 1) {
                callColLen = 1;
              }
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
              AddInstruction(loadVoid);
            } else if (info.attrDefaults[i]->type == ExprType_Literal) {
              // Literal default: push constant directly
              CallExprHandler(info.attrDefaults[i]);
            } else {
              // Non-literal default: push placeholder (will be filled by class bytecode execution)
              // The class bytecode has initialization instructions that will execute during NewObject
              int callColLen = expr->columnEnd - expr->columnStart;
              if (callColLen < 1) {
                callColLen = 1;
              }
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
              AddInstruction(loadVoid);
            }
          } else {
            // No default expression. The attribute may still have a value:
            // (1) a constant default patched in from a cross-module parent
            // (inherited attrs carry nullptr defaults in this class's
            // ClassInfo, but the parent's literal initializer lands in the
            // child's constants table), or (2) the class's init bytecode,
            // which fills it at NewObject time (non-literal inherited
            // default copied from a cross-module parent).
            const auto &namedClassCode = codes_[info.classCodeIndex];
            auto namedSymIt = namedClassCode.symbolIndex.find(attrName);
            bool hasValue = false;
            const bool namedIsAccessor = namedClassCode.classGetterNames.count(attrName) > 0 ||
                                         namedClassCode.classSetterNames.count(attrName) > 0;
            if (namedIsAccessor) {
              // Accessor property: the default bypasses the setter (see the
              // literal-default branch above).
              int callColLen = expr->columnEnd - expr->columnStart;
              if (callColLen < 1) {
                callColLen = 1;
              }
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
              AddInstruction(loadVoid);
              hasValue = true;
            } else if (namedSymIt != namedClassCode.symbolIndex.end()) {
              size_t namedSymIdx = static_cast<size_t>(namedSymIt->second);
              if (namedSymIdx < namedClassCode.constants.size() && namedClassCode.constants[namedSymIdx].type != End) {
                // Constant default (own or patched from the parent): copy it
                // into this pool and load it, mirroring the sequential path.
                const auto &namedConst = namedClassCode.constants[namedSymIdx];
                size_t currentConstIndex = constantPool(CurrentCodeIndex()).size();
                constantPool(CurrentCodeIndex()).emplace_back(namedConst);
                auto &copied = constantPool(CurrentCodeIndex()).back();
                if ((copied.type == ConstType_str || copied.type == ConstType_fstr) && copied.value.str != nullptr) {
                  copied.value.str = InternString(ConstantString(copied));
                }
                int callColLen = expr->columnEnd - expr->columnStart;
                if (callColLen < 1) {
                  callColLen = 1;
                }
                InstCall loadConst = {.inst = Inst_LoadConst,
                                      .offset = static_cast<ssize_t>(currentConstIndex),
                                      .lineno = lineno,
                                      .colStart = funcNameExpr->columnStart,
                                      .colLen = callColLen};
                AddInstruction(loadConst);
                hasValue = true;
              } else if (ClassInitStoresToSymbol(namedClassCode, namedSymIt->second)) {
                int callColLen = expr->columnEnd - expr->columnStart;
                if (callColLen < 1) {
                  callColLen = 1;
                }
                InstCall loadVoid = {.inst = Inst_LoadConst,
                                     .offset = -1,
                                     .lineno = lineno,
                                     .colStart = funcNameExpr->columnStart,
                                     .colLen = callColLen};
                AddInstruction(loadVoid);
                hasValue = true;
              } else if (namedClassCode.classWeakAttrNames.count(attrName) > 0) {
                // A `weak` slot takes no initializer: it starts void (the
                // store side wraps, the read side unwraps).
                int callColLen = expr->columnEnd - expr->columnStart;
                if (callColLen < 1) {
                  callColLen = 1;
                }
                InstCall loadVoid = {.inst = Inst_LoadConst,
                                     .offset = -1,
                                     .lineno = lineno,
                                     .colStart = funcNameExpr->columnStart,
                                     .colLen = callColLen};
                AddInstruction(loadVoid);
                hasValue = true;
              } else {
                auto inheritedIt = namedClassCode.classInheritedAttrDefaults.find(attrName);
                if (inheritedIt != namedClassCode.classInheritedAttrDefaults.end()) {
                  // Inherited default not yet materialized: a literal parent
                  // default is patched into constants[] and a non-literal one
                  // becomes an init segment or inherited-init marker, both
                  // after method compilation. Use the recorded parent value.
                  int callColLen = expr->columnEnd - expr->columnStart;
                  if (callColLen < 1) {
                    callColLen = 1;
                  }
                  const auto &inheritedDefault = inheritedIt->second;
                  if (inheritedDefault.type != End) {
                    size_t currentConstIndex = constantPool(CurrentCodeIndex()).size();
                    constantPool(CurrentCodeIndex()).emplace_back(inheritedDefault);
                    auto &copied = constantPool(CurrentCodeIndex()).back();
                    if ((copied.type == ConstType_str || copied.type == ConstType_fstr ||
                         copied.type == ConstType_bytes) &&
                        copied.value.str != nullptr) {
                      copied.value.str = InternString(ConstantString(copied));
                    }
                    InstCall loadConst = {.inst = Inst_LoadConst,
                                          .offset = static_cast<ssize_t>(currentConstIndex),
                                          .lineno = lineno,
                                          .colStart = funcNameExpr->columnStart,
                                          .colLen = callColLen};
                    AddInstruction(loadConst);
                  } else {
                    // The class's init bytecode fills the slot at NewObject
                    // time: push a placeholder.
                    InstCall loadVoid = {.inst = Inst_LoadConst,
                                         .offset = -1,
                                         .lineno = lineno,
                                         .colStart = funcNameExpr->columnStart,
                                         .colLen = callColLen};
                    AddInstruction(loadVoid);
                  }
                  hasValue = true;
                }
              }
            }
            if (!hasValue) {
              frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                           "initializer must provide value for attribute '" + attrName + "' (class '" +
                                             actualClassName + "' has no default value)");
            }
          }
        }

        InstCall newObj = {.inst = Inst_NewObject,
                           .offset = static_cast<ssize_t>(info.attrNames.size()),
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
        AddInstruction(newObj);
        LOG_D << "Named initializer: " << funcName << " (class " << actualClassName << ") with "
              << info.attrNames.size() << " attributes";
        return true;
      } else {
        // Case 2 or 4: Sequential initializer - Class() or Class(val1, val2)
        // Imported class alias -- no local class info, push args as-is
        if (aliasToClass_.count(funcName) > 0) {
          // Compile-time validation against the imported class's initializer
          // table: bare attributes (no initializer
          // anywhere) must be provided, and the argument count is capped at
          // the attribute count.
          auto initIter = importedClassInits_.find(funcName);
          if (initIter != importedClassInits_.end()) {
            const auto &init = initIter->second;
            std::string importedClassName = aliasToClass_[funcName];
            if (argsList.len > init.attrNames.size()) {
              frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                           "too many arguments (" + std::to_string(argsList.len) + ") for class '" +
                                             importedClassName + "' (max: " + std::to_string(init.attrNames.size()) +
                                             ")");
            }
            for (size_t i = argsList.len; i < init.attrNames.size(); ++i) {
              if (!init.hasDefault[i] && !init.isWeak[i]) {
                frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                             "initializer must provide value for attribute '" + init.attrNames[i] +
                                               "' (class '" + importedClassName + "' has no default value)");
              }
            }
          }
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }
          int seqColLen = expr->columnEnd - expr->columnStart;
          if (seqColLen < 1) {
            seqColLen = 1;
          }
          InstCall newObj = {.inst = Inst_NewObject,
                             .offset = static_cast<ssize_t>(argsList.len),
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = seqColLen};
          AddInstruction(newObj);
          LOG_D << "Imported class sequential init: " << funcName << " with " << argsList.len << " args";
          return true;
        }
        // Check args count <= attr count (allow fewer, fill with defaults)
        if (argsList.len > info.attrNames.size()) {
          frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                       "too many arguments (" + std::to_string(argsList.len) + ") for class '" +
                                         actualClassName + "' (max: " + std::to_string(info.attrNames.size()) + ")");
        }

        // Native class path: info.classCodeIndex == static_cast<size_t>(-1) sentinel.
        if (info.classCodeIndex == static_cast<size_t>(-1)) {
          // Native classes have no Code entry. Push args in attrNames order.
          for (size_t i = 0; i < info.attrNames.size(); ++i) {
            if (i < argsList.len) {
              CallExprHandler(argsList.values[i]);
            } else {
              // No user value -- push void (factory receives SlotVoid for unspecified attrs).
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = callColLen};
              AddInstruction(loadVoid);
            }
          }
          InstCall newObj = {.inst = Inst_NewObject,
                             .offset = static_cast<ssize_t>(info.attrNames.size()),
                             .lineno = expr->lineStart,
                             .colStart = expr->columnStart,
                             .colLen = callColLen};
          AddInstruction(newObj);
          return true;
        }

        // IMPORTANT: Push arguments in SYMBOL order, not attribute order
        // Symbols include nested classes at the front, which need placeholders
        // For nested classes (found in parent scope via scope chain):
        // - Use the nested class's code index for classCode and symbols
        // - Use foundCodeIndex (parent) to find which nested classes belong to parent
        ssize_t classCodeIdx = -1;
        ssize_t parentCodeIdx = -1;  // Parent class code index (for nestedClassNames lookup)
        if (depth > 0 && scopeChainIndex != -1) {
          // This may be a nested class found in parent scope, or a false positive
          // from a method name that AddSymbolTo also registered. Try forward search
          // first; if it fails, fall through to the backwards search below.
          parentCodeIdx = static_cast<ssize_t>(foundCodeIndex);
          for (size_t c = static_cast<size_t>(parentCodeIdx) + 1; c < codes().size(); ++c) {
            if (codes()[c].name == actualClassName && codes()[c].type == CodeClass) {
              classCodeIdx = static_cast<ssize_t>(c);
              break;
            }
          }
        }
        if (classCodeIdx == -1) {
          // Top-level class (or nested class whose symbol was shadowed by a
          // method name) -- search backwards for most recently compiled class.
          for (size_t c = codes().size(); c > 0; --c) {
            if (codes()[c - 1].name == actualClassName && codes()[c - 1].type == CodeClass) {
              classCodeIdx = static_cast<ssize_t>(c - 1);
              break;
            }
          }
        }
        if (classCodeIdx == -1) {
          frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                       "class '" + actualClassName + "' code not found");
        }
        const auto &classCode = codes()[classCodeIdx];
        const auto &classSymbols = symbolPool(classCodeIdx);

        // Find nested class symbols in this class (for the class being instantiated)
        std::vector<std::string> nestedClassNamesInThisClass;
        const std::string classNameForLookup = codes()[classCodeIdx].name;

        // Look up the ClassInfo for the class being instantiated
        auto classInfoForNestedIter = classInfos_.find(classNameForLookup);
        if (classInfoForNestedIter != classInfos_.end()) {
          nestedClassNamesInThisClass = classInfoForNestedIter->second.nestedClassNames;
        } else {
          // Class not yet stored - infer from symbol pool
          for (const auto &sym : classSymbols) {
            for (size_t c = static_cast<size_t>(classCodeIdx) + 1; c < codes().size(); ++c) {
              if (codes()[c].name == sym && codes()[c].type == CodeClass) {
                nestedClassNamesInThisClass.emplace_back(sym);
                break;
              }
            }
          }
        }

        // Build a map: attrName -> (index in argsList, or default expr)
        std::unordered_map<std::string, std::pair<bool, ExprConstPtr>> attrValueMap;
        for (size_t i = 0; i < info.attrNames.size(); ++i) {
          if (i < argsList.len) {
            attrValueMap[info.attrNames[i]] = {true, argsList.values[i]};
          } else if (info.attrDefaults[i] != nullptr) {
            attrValueMap[info.attrNames[i]] = {false, info.attrDefaults[i]};
          } else {
            // No default expression -- skip map entry; will fall through to constants check below
          }
        }

        // Push values in SYMBOL order
        size_t argsPushed = 0;
        for (size_t symIdx = 0; symIdx < classSymbols.size(); ++symIdx) {
          const auto &sym = classSymbols[symIdx];

          // Skip method names -- methods are not initializer args
          if (codes_[classCodeIdx].classMethodNames.count(sym) > 0) {
            continue;
          }

          // Check if this symbol is a nested class
          bool isNestedClass = std::find(nestedClassNamesInThisClass.begin(), nestedClassNamesInThisClass.end(), sym) !=
                               nestedClassNamesInThisClass.end();

          int seqColLen = expr->columnEnd - expr->columnStart;
          if (seqColLen < 1) {
            seqColLen = 1;
          }
          if (isNestedClass) {
            // Nested class: push placeholder (class slot will be set by bytecode execution)
            InstCall loadVoid = {.inst = Inst_LoadConst,
                                 .offset = -1,
                                 .lineno = lineno,
                                 .colStart = funcNameExpr->columnStart,
                                 .colLen = seqColLen};
            AddInstruction(loadVoid);
            ++argsPushed;
            continue;
          }

          // Member-access compilation registers non-attribute names (e.g. the
          // last segment of mod.CONST inside a class-body initializer
          // expression) in the class symbol pool as LoadAttr operands. They
          // are not attributes: no constructor slot, no required-value check.
          if (codes_[classCodeIdx].classAttrNames.count(sym) == 0) {
            continue;
          }

          // Regular attribute
          auto iter = attrValueMap.find(sym);
          if (iter == attrValueMap.end()) {
            // Symbol not in attrValueMap - could be an inherited attribute or nested class.
            // An accessor property's default bypasses the setter: push the
            // placeholder, the runtime constants fallback writes the backing
            // slot directly (constructor ARGUMENTS go through the setter;
            // declared defaults do not).
            const bool seqIsAccessor =
              classCode.classGetterNames.count(sym) > 0 || classCode.classSetterNames.count(sym) > 0;
            if (seqIsAccessor) {
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = seqColLen};
              AddInstruction(loadVoid);
              ++argsPushed;
              continue;
            }
            // Check if this symbol has a constant at this position
            if (symIdx < classCode.constants.size() && classCode.constants[symIdx].type != End) {
              // Inherited attribute or attribute with default - load from constants
              const auto &classConst = classCode.constants[symIdx];
              size_t currentConstIndex = constantPool(CurrentCodeIndex()).size();
              constantPool(CurrentCodeIndex()).emplace_back(classConst);
              InstCall loadConst = {.inst = Inst_LoadConst,
                                    .offset = static_cast<ssize_t>(currentConstIndex),
                                    .lineno = lineno,
                                    .colStart = funcNameExpr->columnStart,
                                    .colLen = seqColLen};
              AddInstruction(loadConst);
            } else if (ClassInitStoresToSymbol(classCode, static_cast<ssize_t>(symIdx))) {
              // Attribute has no constant default, but the class's init
              // bytecode fills it at NewObject time (non-literal inherited
              // default copied from a cross-module parent). Push a placeholder.
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = seqColLen};
              AddInstruction(loadVoid);
            } else if (classCode.classWeakAttrNames.count(sym) > 0) {
              // A `weak` slot takes no initializer: it starts void (the
              // store side wraps, the read side unwraps).
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = seqColLen};
              AddInstruction(loadVoid);
            } else {
              auto inheritedIt = classCode.classInheritedAttrDefaults.find(sym);
              if (inheritedIt == classCode.classInheritedAttrDefaults.end()) {
                // No default - should have been provided by user or inherited constant
                frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                             "initializer must provide value for attribute '" + sym + "' (class '" +
                                               actualClassName + "' has no default value)");
              }
              const auto &inheritedDefault = inheritedIt->second;
              if (inheritedDefault.type != End) {
                // Literal inherited default: the class constants table is not
                // built yet while the class is still compiling, so load the
                // recorded parent constant instead.
                size_t currentConstIndex = constantPool(CurrentCodeIndex()).size();
                constantPool(CurrentCodeIndex()).emplace_back(inheritedDefault);
                auto &copied = constantPool(CurrentCodeIndex()).back();
                if ((copied.type == ConstType_str || copied.type == ConstType_fstr || copied.type == ConstType_bytes) &&
                    copied.value.str != nullptr) {
                  copied.value.str = InternString(ConstantString(copied));
                }
                InstCall loadConst = {.inst = Inst_LoadConst,
                                      .offset = static_cast<ssize_t>(currentConstIndex),
                                      .lineno = lineno,
                                      .colStart = funcNameExpr->columnStart,
                                      .colLen = seqColLen};
                AddInstruction(loadConst);
              } else {
                // Non-literal inherited default: the class's init bytecode
                // (copied segment or inherited-init marker) fills the slot at
                // NewObject time. Push a placeholder.
                InstCall loadVoid = {.inst = Inst_LoadConst,
                                     .offset = -1,
                                     .lineno = lineno,
                                     .colStart = funcNameExpr->columnStart,
                                     .colLen = seqColLen};
                AddInstruction(loadVoid);
              }
            }
          } else if (iter->second.first) {
            // User provided value - compile it
            CallExprHandler(iter->second.second);
          } else if (iter->second.second != nullptr) {
            // Has default value. An accessor property's default bypasses the
            // setter (see the attrValueMap-miss branch above).
            const bool defIsAccessor =
              classCode.classGetterNames.count(sym) > 0 || classCode.classSetterNames.count(sym) > 0;
            if (defIsAccessor) {
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = seqColLen};
              AddInstruction(loadVoid);
              ++argsPushed;
              continue;
            }
            if (iter->second.second->type == ExprType_Literal) {
              // Literal default: load from class constants, add to current pool
              ssize_t attrSymIndex = static_cast<ssize_t>(symIdx);
              if (attrSymIndex < static_cast<ssize_t>(classCode.constants.size())) {
                const auto &classConst = classCode.constants[attrSymIndex];
                if (classConst.type != End) {
                  // Add this constant to current pool and use its index
                  size_t currentConstIndex = constantPool(CurrentCodeIndex()).size();
                  constantPool(CurrentCodeIndex()).emplace_back(classConst);
                  InstCall loadConst = {.inst = Inst_LoadConst,
                                        .offset = static_cast<ssize_t>(currentConstIndex),
                                        .lineno = lineno,
                                        .colStart = funcNameExpr->columnStart,
                                        .colLen = seqColLen};
                  AddInstruction(loadConst);
                } else {
                  // Placeholder - load void
                  InstCall loadVoid = {.inst = Inst_LoadConst,
                                       .offset = -1,
                                       .lineno = lineno,
                                       .colStart = funcNameExpr->columnStart,
                                       .colLen = seqColLen};
                  AddInstruction(loadVoid);
                }
              } else {
                // Class constants not built yet -- the class is still being
                // compiled (self-construction from a member method). Compile
                // the literal default expression directly, matching what the
                // named-initializer path does for literal defaults.
                CallExprHandler(iter->second.second);
              }
            } else {
              // Non-literal default: push placeholder (will be filled by class bytecode execution)
              InstCall loadVoid = {.inst = Inst_LoadConst,
                                   .offset = -1,
                                   .lineno = lineno,
                                   .colStart = funcNameExpr->columnStart,
                                   .colLen = seqColLen};
              AddInstruction(loadVoid);
            }
          }
          // attrValueMap entries are either {true, arg} or {false, non-null
          // default} (see the map construction above), so no further case exists.

          ++argsPushed;
        }

        int seqColLen = expr->columnEnd - expr->columnStart;
        if (seqColLen < 1) {
          seqColLen = 1;
        }
        InstCall newObj = {.inst = Inst_NewObject,
                           .offset = static_cast<ssize_t>(argsPushed),
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = seqColLen};
        AddInstruction(newObj);
        LOG_D << "Sequential initializer: " << funcName << " (class " << actualClassName << ") with " << argsList.len
              << " args, " << argsPushed << " total symbols";
        return true;
      }
    }

    // Not a class or alias - check local and global function calls
    // But skip symbols that were added for outer scope access (they're not local vars)
    if (localIndex != -1 && !IsOuterScopeSymbol(funcName)) {
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstType loadInst = UseDictAccess() ? Inst_LoadName : Inst_LoadLocal;
      InstCall loadFunc = {.inst = loadInst,
                           .offset = localIndex,
                           .lineno = lineno,
                           .colStart = funcNameExpr->columnStart,
                           .colLen = callColLen};
      AddInstruction(loadFunc);

      if (!hasKeywordArgs) {
        // No keyword args - standard positional call
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_DoCall,
                         .offset = static_cast<ssize_t>(argsList.len),
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call local function: " << funcName << " with " << argsList.len << " args, inst: " << loadInst;
      } else {
        // Has keyword args - use DoCallKw (dynamic target, cannot de-kwargs at compile time)
        EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
        GuardKwCallFieldWidth(positionalArgs.size(), keywordPairs.size(), expr->lineStart, expr->columnStart, 1);
        ssize_t packedOffset =
          (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
        InstCall call = {.inst = Inst_DoCallKw,
                         .offset = packedOffset,
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call local function (kw): " << funcName << " with " << positionalArgs.size() << " pos args, "
              << keywordPairs.size() << " kw args, inst: " << loadInst;
      }
      return true;
    }

    // (4) Implicit this.method() call via pre-built class member sets.
    // Priority after local functions (3), before global functions (5).
    // Uses O(1) set lookup instead of scanning codes_.
    if (CurrentCode().type == CodeFunction) {
      size_t classIdx = CurrentCode().parentClassCodeIndex;
      if (classIdx > 0 && classIdx < codes_.size() && codes_[classIdx].type == CodeClass &&
          (codes_[classIdx].classMethodNames.count(funcName) || codes_[classIdx].classAttrNames.count(funcName))) {
        ssize_t thisIndex = FindSymbolIndex("this");
        if (thisIndex != -1) {
          int callColLen = expr->columnEnd - expr->columnStart;
          if (callColLen < 1) {
            callColLen = 1;
          }

          // Load 'this' object
          InstCall loadThis = {.inst = Inst_LoadLocal,
                               .offset = thisIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadThis);

          // Get method name index for CallMethodImm encoding
          ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
          Constant methodConst;
          methodConst.type = ConstType_str;
          methodConst.value.str = funcName.c_str();
          constantPool(CurrentCodeIndex()).emplace_back(methodConst);

          if (!hasKeywordArgs) {
            // No keyword args - push arguments and CallMethod
            const auto &argsList = expr->expr.Call.list->expr.List;
            for (size_t i = 0; i < argsList.len; ++i) {
              CallExprHandler(argsList.values[i]);
            }
            GuardMethodNameIndex(methodNameIndex, expr->lineStart, expr->columnStart);
            InstCall callMethod = {.inst = Inst_CallMethodImm,
                                   .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method (implicit this): " << funcName << " with " << argsList.len << " args";
          } else {
            // Has keyword args - try de-kwargs if method code index is known
            auto methodIter = codes_[classIdx].methodTable.find(funcName);
            if (methodIter != codes_[classIdx].methodTable.end()) {
              // Known method - de-kwargs: reorder keyword args by parameter order
              size_t totalArgs = DeKwargsAndEmitArgs(methodIter->second, 1, positionalArgs, keywordPairs, funcName,
                                                     lineno, funcNameExpr->columnStart, callColLen);
              GuardMethodNameIndex(methodNameIndex, expr->lineStart, expr->columnStart);
              InstCall callMethod = {.inst = Inst_CallMethodImm,
                                     .offset = (static_cast<ssize_t>(totalArgs) << 24) | methodNameIndex,
                                     .lineno = expr->lineStart,
                                     .colStart = expr->columnStart,
                                     .colLen = callColLen};
              AddInstruction(callMethod);
              LOG_D << "Call method (implicit this, de-kwargs): " << funcName << " with " << totalArgs
                    << " reordered args";
            } else {
              // Method code index not known - use CallMethodKw for runtime resolution
              InstCall loadMethodName = {.inst = Inst_LoadConst,
                                         .offset = methodNameIndex,
                                         .lineno = lineno,
                                         .colStart = funcNameExpr->columnStart,
                                         .colLen = callColLen};
              AddInstruction(loadMethodName);
              EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
              GuardKwCallFieldWidth(positionalArgs.size(), keywordPairs.size(), expr->lineStart, expr->columnStart, 1);
              ssize_t packedOffset =
                (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
              InstCall callMethod = {.inst = Inst_CallMethodKw,
                                     .offset = packedOffset,
                                     .lineno = expr->lineStart,
                                     .colStart = expr->columnStart,
                                     .colLen = callColLen};
              AddInstruction(callMethod);
              LOG_D << "Call method (implicit this, kw): " << funcName << " with " << positionalArgs.size()
                    << " pos args, " << keywordPairs.size() << " kw args";
            }
          }
          return true;
        }
      }
    }

    // Recursive self-call optimization (fast path for non-method functions).
    // Performance: avoids LoadGlobal + DoCall slot indirection by using
    // CallDirect (direct jump to code index). Only applies when the
    // function calls itself by name (e.g., fibonacci(n-1)).
    // For class methods, recursive calls are already handled by (4) above.
    // Skip this optimization if keyword args are present (de-kwargs needed).
    // Generator codes are excluded too: a generator call must build a fresh
    // generator object, and the direct-call fast paths run the body inline on
    // the reused/pushed frame instead.
    if (CurrentCode().type == CodeFunction && funcName == CurrentCode().name && localIndex == -1 && !hasKeywordArgs &&
        !CurrentCode().isGenerator) {
      const auto &argsList = expr->expr.Call.list->expr.List;
      if (argsList.len == 1 && argsList.values[0]->type == ExprType_Binary &&
          argsList.values[0]->expr.Binary.op == OpId_Sub &&
          argsList.values[0]->expr.Binary.left->type == ExprType_Name &&
          argsList.values[0]->expr.Binary.right->type == ExprType_Literal) {
        const auto &leftName = *argsList.values[0]->expr.Binary.left->expr.Name.identifier;
        const auto argLocalIndex = FindSymbolIndex(leftName);
        const auto &literal = argsList.values[0]->expr.Binary.right->expr.Literal;
        const auto constKind = static_cast<ConstType>(literal.kind);
        if (argLocalIndex >= 0 && argLocalIndex <= 0xFFFF &&
            (constKind == ConstType_int || constKind == ConstType_float)) {
          const auto &constValue = *literal.value;
          auto constIndex = FindConstantIndex(constValue, constKind);
          if (constIndex == -1) {
            constIndex = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size());
            Constant cons = {.type = static_cast<ConstType>(constKind)};
            if (constKind == ConstType_int) {
              cons.value.int_ = ParseIntLiteralOrDie(constValue, parser_->filename(), argsList.values[0]->lineStart,
                                                     argsList.values[0]->columnStart, 1);
            } else {
              cons.value.float_ = ParseFloatLiteralOrDie(constValue, parser_->filename(), argsList.values[0]->lineStart,
                                                         argsList.values[0]->columnStart, 1);
            }
            constantPool(CurrentCodeIndex()).emplace_back(cons);
          }
          if (constIndex <= 0xFFFF && CurrentCodeIndex() <= 0xFFFFFFFFULL) {
            const auto packedOffset = (static_cast<ssize_t>(CurrentCodeIndex()) << 32) |
                                      (static_cast<ssize_t>(argLocalIndex) << 16) | static_cast<ssize_t>(constIndex);
            int callColLen = expr->columnEnd - expr->columnStart;
            if (callColLen < 1) {
              callColLen = 1;
            }
            InstCall call = {.inst = Inst_CallDirectLocalConstSub,
                             .offset = packedOffset,
                             .lineno = expr->lineStart,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
            AddInstruction(call);
            LOG_D << "Call direct self function with local-const arg: " << funcName;
            return true;
          }
        }
      }
      for (size_t i = 0; i < argsList.len; ++i) {
        CallExprHandler(argsList.values[i]);
      }
      const auto packedOffset = (static_cast<ssize_t>(CurrentCodeIndex()) << 32) | static_cast<ssize_t>(argsList.len);
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstCall call = {.inst = Inst_CallDirect,
                       .offset = packedOffset,
                       .lineno = expr->lineStart,
                       .colStart = expr->columnStart,
                       .colLen = callColLen};
      AddInstruction(call);
      LOG_D << "Call direct self function: " << funcName << " with " << argsList.len << " args";
      return true;
    }

    // Forward-local capture: a callee an enclosing function
    // assigns later in its body is a parent local regardless of statement
    // order -- same rule as CompileName's read path, and the capture
    // precedes the module tier so the parent local shadows a same-name
    // module binding. Fires only on a full scope-chain miss; an existing
    // chain entry keeps the legacy resolution above.
    if (CurrentCode().type == CodeFunction && localIndex == -1 && (scopeChainIndex == -1 || depth == 0)) {
      int fwdDepth = FindForwardLocalDepth(funcName);
      if (fwdDepth > 0) {
        ssize_t upvalIndex = UpvalueIndexForName(funcName);
        PropagateFreeVar(funcName, fwdDepth, -1, 0, false);
        MarkOuterNameRead(funcName);
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadFunc = {.inst = Inst_LoadUpvalue,
                             .offset = upvalIndex,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
        AddInstruction(loadFunc);
        LOG_D << "Call forward-local function from outer scope: " << funcName << " (depth " << fwdDepth << ")";
        if (!hasKeywordArgs) {
          const auto &argsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }
          InstCall call = {.inst = Inst_DoCall,
                           .offset = static_cast<ssize_t>(argsList.len),
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
        } else {
          EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
          GuardKwCallFieldWidth(positionalArgs.size(), keywordPairs.size(), expr->lineStart, expr->columnStart, 1);
          ssize_t packedOffset =
            (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
          InstCall call = {.inst = Inst_DoCallKw,
                           .offset = packedOffset,
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
        }
        return true;
      }
    }

    // Parent-function locals shadow module globals for calls too (LEGB, the
    // same rule CompileName's read path implements): a name found in an
    // enclosing function's pool is captured as an upvalue when it is a real
    // local of that scope. Without this, a module symbol of the same name -
    // including the phantom entry registered by the undefined-call fallback
    // below - silently wins over the enclosing binding. Pool entries that
    // are not real locals (attribute-name strings added for this.attr
    // compilation) fall through to the module lookup: capturing one would
    // read an unwritten frame slot (same guard as CompileName's capture).
    if (scopeChainIndex != -1 && depth > 0 && codes_[foundCodeIndex].localDeclNames.count(funcName) > 0) {
      if (NameMaybeUnassignedIn(foundCodeIndex, funcName)) {
        RejectMaybeUnassignedRead(funcName, funcNameExpr->lineStart, funcNameExpr->columnStart, 1);
      }
      // The function's own name in call position denotes the running closure
      // (the same rule the direct-call fast path implements for plain
      // self-calls, which never reach this tier): loading the enclosing
      // binding would capture the closure through its own upvalue. Keyword
      // self-calls skip the fast path, so the load switches to the running
      // closure here.
      const bool isSelfName =
        CurrentCode().type == CodeFunction && CurrentCode().parentClassCodeIndex == 0 && funcName == CurrentCode().name;
      // The self-name load is not a capture: no upvalue index is allocated
      // and the enclosing scope's capture logs stay untouched, so the
      // sibling-cycle detector does not see a self-edge here.
      ssize_t upvalIndex = -1;
      if (!isSelfName) {
        upvalIndex = UpvalueIndexForName(funcName);
        PropagateFreeVar(funcName, depth, scopeChainIndex, foundCodeIndex, false);
      }
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstCall loadFunc = {.inst = isSelfName ? Inst_LoadSelf : Inst_LoadUpvalue,
                           .offset = isSelfName ? 0 : upvalIndex,
                           .lineno = lineno,
                           .colStart = funcNameExpr->columnStart,
                           .colLen = callColLen};
      AddInstruction(loadFunc);

      if (!hasKeywordArgs) {
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_DoCall,
                         .offset = static_cast<ssize_t>(argsList.len),
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call function from outer scope: " << funcName << " with " << argsList.len << " args (depth " << depth
              << ")";
      } else {
        EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
        GuardKwCallFieldWidth(positionalArgs.size(), keywordPairs.size(), expr->lineStart, expr->columnStart, 1);
        ssize_t packedOffset =
          (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
        InstCall call = {.inst = Inst_DoCallKw,
                         .offset = packedOffset,
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call function from outer scope (kw): " << funcName << " with " << positionalArgs.size()
              << " pos args, " << keywordPairs.size() << " kw args (depth " << depth << ")";
      }
      return true;
    }

    // Module-level block binding callee (a per-iteration loop element, a
    // block-owned name): a call from a nested function captures it like an
    // enclosing local (the same rule CompileName's read path applies). The
    // binding is scoped to the block or to the iteration - a global load
    // would read the namespace, which never sees block-owned values.
    if (CurrentCode().type == CodeFunction && index != -1 && localIndex == -1 && IsLiveBlockBinding(0, index)) {
      if (NameMaybeUnassignedIn(0, funcName)) {
        RejectMaybeUnassignedRead(funcName, funcNameExpr->lineStart, funcNameExpr->columnStart, 1);
      }
      ssize_t upvalIndex = UpvalueIndexForName(funcName);
      PropagateFreeVar(funcName, 0, index, 0, true);
      MarkOuterNameRead(funcName);
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstCall loadFunc = {.inst = Inst_LoadUpvalue,
                           .offset = upvalIndex,
                           .lineno = lineno,
                           .colStart = funcNameExpr->columnStart,
                           .colLen = callColLen};
      AddInstruction(loadFunc);
      if (!hasKeywordArgs) {
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_DoCall,
                         .offset = static_cast<ssize_t>(argsList.len),
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call module-block binding from enclosing function: " << funcName;
      } else {
        EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
        GuardKwCallFieldWidth(positionalArgs.size(), keywordPairs.size(), expr->lineStart, expr->columnStart, 1);
        ssize_t packedOffset =
          (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
        InstCall call = {.inst = Inst_DoCallKw,
                         .offset = packedOffset,
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
        LOG_D << "Call module-block binding from enclosing function (kw): " << funcName;
      }
      return true;
    }

    if (index != -1) {
      // This is a function - generate DoCall (classes and aliases already handled above)
      auto funcIter = funcNameToCodeIndex_.find(funcName);
      if (funcIter != funcNameToCodeIndex_.end()) {
        // Known function: use CallDirect (avoids LoadGlobal + slot indirection)
        const auto codeIndex = funcIter->second;
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        if (!hasKeywordArgs) {
          // No keyword args - push positional args directly
          const auto &argsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }
          const auto packedOffset = (static_cast<ssize_t>(codeIndex) << 32) | static_cast<ssize_t>(argsList.len);
          InstCall call = {.inst = Inst_CallDirect,
                           .offset = packedOffset,
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
          LOG_D << "Call direct function: " << funcName << " (code " << codeIndex << ") with " << argsList.len
                << " args";
        } else {
          // Has keyword args - de-kwargs: reorder to match target parameter order
          size_t totalArgs = DeKwargsAndEmitArgs(codeIndex, 0, positionalArgs, keywordPairs, funcName, lineno,
                                                 funcNameExpr->columnStart, callColLen);
          const auto packedOffset = (static_cast<ssize_t>(codeIndex) << 32) | static_cast<ssize_t>(totalArgs);
          InstCall call = {.inst = Inst_CallDirect,
                           .offset = packedOffset,
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
          LOG_D << "Call direct function (de-kwargs): " << funcName << " (code " << codeIndex << ") with " << totalArgs
                << " reordered args";
        }
      } else {
        // Unknown function: use LoadGlobal + DoCall
        int callColLen = expr->columnEnd - expr->columnStart;
        if (callColLen < 1) {
          callColLen = 1;
        }
        InstCall loadFunc = {.inst = Inst_LoadGlobal,
                             .offset = index,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
        AddInstruction(loadFunc);
        if (!hasKeywordArgs) {
          const auto &argsList = expr->expr.Call.list->expr.List;
          for (size_t i = 0; i < argsList.len; ++i) {
            CallExprHandler(argsList.values[i]);
          }
          InstCall call = {.inst = Inst_DoCall,
                           .offset = static_cast<ssize_t>(argsList.len),
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
          LOG_D << "Call function: " << funcName << " with " << argsList.len << " args";
        } else {
          // Has keyword args - use DoCallKw (dynamic target)
          EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
          GuardKwCallFieldWidth(positionalArgs.size(), keywordPairs.size(), expr->lineStart, expr->columnStart, 1);
          ssize_t packedOffset =
            (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
          InstCall call = {.inst = Inst_DoCallKw,
                           .offset = packedOffset,
                           .lineno = expr->lineStart,
                           .colStart = expr->columnStart,
                           .colLen = callColLen};
          AddInstruction(call);
          LOG_D << "Call function (kw): " << funcName << " with " << positionalArgs.size() << " pos args, "
                << keywordPairs.size() << " kw args";
        }
      }
      return true;
    } else {  // Call undefined function (or a non-real-local scope-chain hit:
              // the module lookup below keeps the legacy behavior for those)
      // Last-resort dynamic dispatch inside class methods:
      // a bare callee that no scope binds must still reach the instance
      // method table -- a multi-inheritance sibling-branch method is
      // statically invisible to the enclosing class but present on the
      // runtime instance. The name is NOT in moduleTopLevelNames_ (no
      // module binding exists, now or later in the file), so the legacy
      // LoadGlobal below would NameError at runtime; dispatch through
      // 'this' instead and let the instance method table decide.
      if (CurrentCode().type == CodeFunction && moduleTopLevelNames_.count(funcName) == 0) {
        ssize_t dynThisIndex = FindSymbolIndex("this");
        if (dynThisIndex != -1) {
          int callColLen = expr->columnEnd - expr->columnStart;
          if (callColLen < 1) {
            callColLen = 1;
          }
          InstCall loadThis = {.inst = Inst_LoadLocal,
                               .offset = dynThisIndex,
                               .lineno = lineno,
                               .colStart = funcNameExpr->columnStart,
                               .colLen = callColLen};
          AddInstruction(loadThis);
          ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
          Constant methodConst;
          methodConst.type = ConstType_str;
          methodConst.value.str = funcName.c_str();
          constantPool(CurrentCodeIndex()).emplace_back(methodConst);
          if (!hasKeywordArgs) {
            const auto &argsList = expr->expr.Call.list->expr.List;
            for (size_t i = 0; i < argsList.len; ++i) {
              CallExprHandler(argsList.values[i]);
            }
            GuardMethodNameIndex(methodNameIndex, expr->lineStart, expr->columnStart);
            InstCall callMethod = {.inst = Inst_CallMethodImm,
                                   .offset = (static_cast<ssize_t>(argsList.len) << 24) | methodNameIndex,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method (dynamic sibling dispatch): " << funcName << " with " << argsList.len << " args";
          } else {
            InstCall loadMethodName = {.inst = Inst_LoadConst,
                                       .offset = methodNameIndex,
                                       .lineno = lineno,
                                       .colStart = funcNameExpr->columnStart,
                                       .colLen = callColLen};
            AddInstruction(loadMethodName);
            EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
            GuardKwCallFieldWidth(positionalArgs.size(), keywordPairs.size(), expr->lineStart, expr->columnStart, 1);
            ssize_t packedOffset =
              (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
            InstCall callMethod = {.inst = Inst_CallMethodKw,
                                   .offset = packedOffset,
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
            AddInstruction(callMethod);
            LOG_D << "Call method (dynamic sibling dispatch, kw): " << funcName;
          }
          return true;
        }
      }
      int callColLen = expr->columnEnd - expr->columnStart;
      if (callColLen < 1) {
        callColLen = 1;
      }
      InstCall loadFunc = {.inst = Inst_LoadGlobal,
                           .offset = (index == -1 ? static_cast<ssize_t>(symbolPool(0).size()) : index),
                           .lineno = lineno,
                           .colStart = funcNameExpr->columnStart,
                           .colLen = callColLen};
      if (index == -1) {  // Not used before.
        // Block-scoped callee: the deferred tier must not silently re-bind
        // a name whose block binding ended (intrinsic names recover).
        const auto expiredGlobalIdx = FindGlobalSymbolIndex(funcName);
        const bool expiredIsIntrinsic =
          expiredGlobalIdx != -1 && expiredGlobalIdx < static_cast<ssize_t>(intrinsicSize_);
        if (NameExpired(CurrentCodeIndex(), funcName) && !expiredIsIntrinsic) {
          frontend::RaiseFrontendFatal(parser_->filename(), funcNameExpr->lineStart, funcNameExpr->columnStart, 1,
                                       "'" + funcName +
                                         "' is not visible here: it was created inside a block and died at "
                                         "block exit (block scoping)");
        }
        AddGlobalSymbol(funcName);
      }
      LOG_D << "function name: " << funcName << ", index: " << loadFunc.offset;
      AddInstruction(loadFunc);

      if (hasKeywordArgs) {
        EmitKeywordArgs(positionalArgs, keywordPairs, lineno, funcNameExpr->columnStart, callColLen);
        GuardKwCallFieldWidth(positionalArgs.size(), keywordPairs.size(), expr->lineStart, expr->columnStart, 1);
        ssize_t packedOffset =
          (static_cast<ssize_t>(positionalArgs.size()) << 20) | static_cast<ssize_t>(keywordPairs.size());
        InstCall call = {.inst = Inst_DoCallKw,
                         .offset = packedOffset,
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
      } else {
        const auto &argsList = expr->expr.Call.list->expr.List;
        for (size_t i = 0; i < argsList.len; ++i) {
          CallExprHandler(argsList.values[i]);
        }
        InstCall call = {.inst = Inst_DoCall,
                         .offset = static_cast<ssize_t>(argsList.len),  // Set arguments size as offset.
                         .lineno = expr->lineStart,
                         .colStart = expr->columnStart,
                         .colLen = callColLen};
        AddInstruction(call);
      }
      return true;
    }
  }
  CallExprHandler(funcNameExpr);
  const auto &argsList = expr->expr.Call.list->expr.List;
  std::vector<ExprConstPtr> callablePosArgs;
  std::vector<std::pair<std::string, ExprConstPtr>> callableKwPairs;
  bool callableHasKw = false;
  for (size_t i = 0; i < argsList.len; ++i) {
    if (IsKeywordArgPair(argsList.values[i])) {
      callableKwPairs.emplace_back(GetKeywordArgName(argsList.values[i]), GetKeywordArgValue(argsList.values[i]));
    } else {
      callablePosArgs.emplace_back(argsList.values[i]);
    }
  }
  callableHasKw = !callableKwPairs.empty();
  int callColLen = expr->columnEnd - expr->columnStart;
  if (callColLen < 1) {
    callColLen = 1;
  }
  if (callableHasKw) {
    EmitKeywordArgs(callablePosArgs, callableKwPairs, expr->lineStart, expr->columnStart, callColLen);
    GuardKwCallFieldWidth(callablePosArgs.size(), callableKwPairs.size(), expr->lineStart, expr->columnStart, 1);
    ssize_t packedOffset =
      (static_cast<ssize_t>(callablePosArgs.size()) << 20) | static_cast<ssize_t>(callableKwPairs.size());
    InstCall call = {.inst = Inst_DoCallKw,
                     .offset = packedOffset,
                     .lineno = expr->lineStart,
                     .colStart = expr->columnStart,
                     .colLen = callColLen};
    AddInstruction(call);
    LOG_D << "Call callable expression (kw) with " << callablePosArgs.size() << " pos + " << callableKwPairs.size()
          << " kw pairs";
  } else {
    for (size_t i = 0; i < argsList.len; ++i) {
      CallExprHandler(argsList.values[i]);
    }
    InstCall call = {.inst = Inst_DoCall,
                     .offset = static_cast<ssize_t>(argsList.len),
                     .lineno = expr->lineStart,
                     .colStart = expr->columnStart,
                     .colLen = callColLen};
    AddInstruction(call);
    LOG_D << "Call callable expression with " << argsList.len << " args";
  }
  return true;
}

}  // namespace compiler
}  // namespace lang
