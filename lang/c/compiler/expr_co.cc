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

// KwPair and coroutine (co) expression compilation, extracted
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

bool Compiler::CompileKwPair(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_KwPair) {
    return false;
  }
  // KwPair nodes should only appear inside argument lists, never as standalone expressions.
  // If reached here, it means a keyword arg pair was encountered outside a call context.
  frontend::RaiseFrontendFatal(parser_->filename(), expr->lineStart, expr->columnStart, 1,
                               "keyword argument pair cannot be used as a standalone expression");
}

bool Compiler::CompileCo(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Co) {
    return false;
  }

  auto *callExpr = expr->expr.Co.call;
  if (callExpr == nullptr || callExpr->type != ExprType_Call) {
    frontend::RaiseFrontendFatal(parser_->filename(), expr->lineStart, expr->columnStart, 1,
                                 "'co' requires a function call");
  }

  // Keyword arguments in a co call: only the module-level-function shape can
  // resolve them statically (the callee's parameter names are known at
  // compile time). Every other shape (bare method, attribute/native call,
  // intrinsic wrapper) gets a guiding error instead of the generic
  // standalone-expression complaint the raw KwPair used to produce.
  const auto &coArgList = callExpr->expr.Call.list;
  bool coHasKwArgs = false;
  if (coArgList != nullptr && coArgList->type == ExprType_List) {
    for (size_t i = 0; i < coArgList->expr.List.len; ++i) {
      if (IsKeywordArgPair(coArgList->expr.List.values[i])) {
        coHasKwArgs = true;
        break;
      }
    }
  }

  // Method call: co obj.Method(args)
  if (callExpr->expr.Call.function->type == ExprType_Attribute) {
    const auto &attr = callExpr->expr.Call.function->expr.Attribute;
    const auto &attrName = *attr.attribute->expr.Name.identifier;
    if (coHasKwArgs) {
      frontend::RaiseFrontendFatal(parser_->filename(), callExpr->lineStart, callExpr->columnStart, 1,
                                   "keyword arguments in a co call require a module-level function; '" + attrName +
                                     "' is a method or module call");
    }

    // Native-module function call: co http.get(...) / co http.serve(...).
    // The callee is a SlotNativeFunc, which InstCo cannot start as a bytecode
    // coroutine; wrap it in a synthetic bytecode function that receives the
    // namespace object as a hidden first argument, loads the function
    // attribute and calls it. Same shape as the intrinsic wrapper (__co_intr_*)
    // so CoroBlock/retryPc work.
    if (attr.entity->type == ExprType_Name) {
      const auto &entityName = *attr.entity->expr.Name.identifier;
      auto nativeIter = nativeNamespaceImports_.find(entityName);
      if (nativeIter != nativeNamespaceImports_.end()) {
        int argc = 0;
        if (callExpr->expr.Call.list != nullptr) {
          if (callExpr->expr.Call.list->type == ExprType_List) {
            argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
          } else {
            argc = 1;
          }
        }
        int colLen = callExpr->columnEnd - callExpr->columnStart;
        if (colLen < 1) {
          colLen = 1;
        }

        std::string wrapperName = "__co_mod_" + entityName + "_" + attrName + "_" + std::to_string(codes_.size());

        // Wrapper signature: (ns, arg0..argN-1). The namespace object is
        // passed as an explicit hidden first argument by the caller below
        // (attr.entity resolves through the normal expression path in the
        // enclosing scope), so the wrapper never needs to resolve a module
        // global at coroutine runtime.
        Code wrapperCode;
        wrapperCode.type = CodeFunction;
        wrapperCode.name = wrapperName;
        wrapperCode.sourceFile = filename_;
        wrapperCode.symbols.push_back("__co_mod_ns");
        wrapperCode.argNames.push_back("__co_mod_ns");
        for (int i = 0; i < argc; ++i) {
          std::string argName = "__co_mod_arg" + std::to_string(i);
          wrapperCode.symbols.push_back(argName);
          wrapperCode.argNames.push_back(argName);
        }
        // Attr name must live in wrapperCode.symbols so InstLoadAttr's
        // LocalSyms() offset resolves within this code entry.
        wrapperCode.symbols.push_back(attrName);
        const size_t attrSymOffset = static_cast<size_t>(argc) + 1;

        // LoadLocal 0: push namespace object
        wrapperCode.insts.push_back({.inst = Inst_LoadLocal,
                                     .offset = 0,
                                     .lineno = callExpr->lineStart,
                                     .colStart = callExpr->columnStart,
                                     .colLen = colLen});
        // LoadAttr <attrName>: push the native function
        wrapperCode.insts.push_back({.inst = Inst_LoadAttr,
                                     .offset = static_cast<ssize_t>(attrSymOffset),
                                     .lineno = callExpr->lineStart,
                                     .colStart = callExpr->columnStart,
                                     .colLen = colLen});
        // Load each arg (offset 1..N)
        for (int i = 0; i < argc; ++i) {
          wrapperCode.insts.push_back({.inst = Inst_LoadLocal,
                                       .offset = static_cast<ssize_t>(i + 1),
                                       .lineno = callExpr->lineStart,
                                       .colStart = callExpr->columnStart,
                                       .colLen = colLen});
        }
        wrapperCode.insts.push_back({.inst = Inst_DoCall,
                                     .offset = argc,
                                     .lineno = callExpr->lineStart,
                                     .colStart = callExpr->columnStart,
                                     .colLen = colLen});
        wrapperCode.insts.push_back({.inst = Inst_ReturnVal,
                                     .offset = 0,
                                     .lineno = callExpr->lineStart,
                                     .colStart = callExpr->columnStart,
                                     .colLen = colLen});

        size_t wrapperCodeIndex = codes_.size();
        AddInstruction({.inst = Inst_DefineFunc,
                        .offset = static_cast<ssize_t>(wrapperCodeIndex),
                        .lineno = callExpr->lineStart,
                        .colStart = callExpr->columnStart,
                        .colLen = colLen});
        codes_.emplace_back(std::move(wrapperCode));
        funcNameToCodeIndex_[wrapperName] = codes_.size() - 1;
        LOG_D << "Generated native-module coroutine wrapper: " << wrapperName;

        // Push namespace object, then args: stack = [func, ns, arg0..argN-1].
        CallExprHandler(attr.entity);
        if (callExpr->expr.Call.list != nullptr) {
          if (callExpr->expr.Call.list->type == ExprType_List) {
            for (size_t i = 0; i < static_cast<size_t>(argc); ++i) {
              CallExprHandler(callExpr->expr.Call.list->expr.List.values[i]);
            }
          } else {
            CallExprHandler(callExpr->expr.Call.list);
          }
        }

        // Inst_Co pops the function at offset = argc+1 (ns + N args).
        AddInstruction({.inst = Inst_Co,
                        .offset = static_cast<ssize_t>(argc + 1),
                        .lineno = callExpr->lineStart,
                        .colStart = callExpr->columnStart,
                        .colLen = colLen});
        return true;
      }
    }

    // Load the object
    CallExprHandler(attr.entity);

    // Load method name as string constant
    ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
    Constant methodConst;
    methodConst.type = ConstType_str;
    methodConst.value.str = attrName.c_str();
    constantPool(CurrentCodeIndex()).emplace_back(methodConst);
    int colLen = callExpr->columnEnd - callExpr->columnStart;
    if (colLen < 1) {
      colLen = 1;
    }
    InstCall loadMethodName = {.inst = Inst_LoadConst,
                               .offset = methodNameIndex,
                               .lineno = callExpr->lineStart,
                               .colStart = callExpr->columnStart,
                               .colLen = colLen};
    AddInstruction(loadMethodName);

    // Compile arguments
    int argc = 0;
    if (callExpr->expr.Call.list != nullptr) {
      if (callExpr->expr.Call.list->type == ExprType_List) {
        argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
        for (size_t i = 0; i < static_cast<size_t>(argc); ++i) {
          CallExprHandler(callExpr->expr.Call.list->expr.List.values[i]);
        }
      } else {
        argc = 1;
        CallExprHandler(callExpr->expr.Call.list);
      }
    }

    // Emit Inst_Co (offset = argc, same encoding as function coroutine)
    InstCall inst = {.inst = Inst_Co,
                     .offset = static_cast<ssize_t>(argc),
                     .lineno = callExpr->lineStart,
                     .colStart = callExpr->columnStart,
                     .colLen = colLen};
    AddInstruction(inst);
    return true;
  }

  // Module-level function call: co func(args)
  // For intrinsic functions (e.g. co readLine()), generate a synthetic wrapper
  // function that calls the intrinsic, so InstCo creates a normal coroutine
  // with bytecode that can properly handle CoroBlock and retryPc.
  bool isIntrinsicCoro = false;
  if (callExpr->expr.Call.function->type == ExprType_Name) {
    const auto &funcName = *callExpr->expr.Call.function->expr.Name.identifier;
    auto symIndex = FindGlobalSymbolIndex(funcName);
    if (symIndex >= 0 && symIndex < intrinsicSize_) {
      if (coHasKwArgs) {
        frontend::RaiseFrontendFatal(parser_->filename(), callExpr->lineStart, callExpr->columnStart, 1,
                                     "keyword arguments in a co call require a module-level function; '" + funcName +
                                       "' is an intrinsic coroutine wrapper");
      }
      isIntrinsicCoro = true;

      // Count arguments
      int argc = 0;
      if (callExpr->expr.Call.list != nullptr) {
        if (callExpr->expr.Call.list->type == ExprType_List) {
          argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
        } else {
          argc = 1;
        }
      }

      // Generate unique wrapper name
      std::string wrapperName = "__co_intr_" + funcName + "_" + std::to_string(codes_.size());

      // Create wrapper Code entry
      Code wrapperCode;
      wrapperCode.type = CodeFunction;
      wrapperCode.name = wrapperName;
      wrapperCode.sourceFile = filename_;

      // Symbols for args (so funcFrame.vars is big enough for InstCo to store args)
      for (int i = 0; i < argc; ++i) {
        std::string argName = "__co_intr_arg" + std::to_string(i);
        wrapperCode.symbols.push_back(argName);
        wrapperCode.argNames.push_back(argName);
      }

      int colLen = callExpr->columnEnd - callExpr->columnStart;
      if (colLen < 1) {
        colLen = 1;
      }

      // Bytecode: LoadIntrin <symIndex>, then for each arg: LoadLocal <i>,
      // then CallIntrin <argc>, then ReturnVal
      InstCall loadIntrin = {.inst = Inst_LoadIntrin,
                             .offset = symIndex,
                             .lineno = callExpr->lineStart,
                             .colStart = callExpr->columnStart,
                             .colLen = colLen};
      wrapperCode.insts.push_back(loadIntrin);

      for (int i = 0; i < argc; ++i) {
        InstCall loadArg = {.inst = Inst_LoadLocal,
                            .offset = i,
                            .lineno = callExpr->lineStart,
                            .colStart = callExpr->columnStart,
                            .colLen = colLen};
        wrapperCode.insts.push_back(loadArg);
      }

      InstCall callIntrin = {.inst = Inst_CallIntrin,
                             .offset = argc,
                             .lineno = callExpr->lineStart,
                             .colStart = callExpr->columnStart,
                             .colLen = colLen};
      wrapperCode.insts.push_back(callIntrin);

      InstCall ret = {.inst = Inst_ReturnVal,
                      .offset = 0,
                      .lineno = callExpr->lineStart,
                      .colStart = callExpr->columnStart,
                      .colLen = colLen};
      wrapperCode.insts.push_back(ret);

      // Emit DefineFunc before args so the function slot is on the stack
      size_t wrapperCodeIndex = codes_.size();
      InstCall defineFunc = {.inst = Inst_DefineFunc,
                             .offset = static_cast<ssize_t>(wrapperCodeIndex),
                             .lineno = callExpr->lineStart,
                             .colStart = callExpr->columnStart,
                             .colLen = colLen};
      AddInstruction(defineFunc);

      // Add wrapper code to codes_
      codes_.emplace_back(std::move(wrapperCode));
      funcNameToCodeIndex_[wrapperName] = codes_.size() - 1;

      LOG_D << "Generated intrinsic coroutine wrapper: " << wrapperName;
    }
  }

  // Check for bare-name class method call: co methodName(args) inside another method
  // Uses the same detection logic as CompileCall's isMethodCall (methodTable scan).
  bool isBareMethodCoro = false;
  if (!isIntrinsicCoro && callExpr->expr.Call.function->type == ExprType_Name) {
    const auto &bareFuncName = *callExpr->expr.Call.function->expr.Name.identifier;
    if (CurrentCode().type == CodeFunction) {
      size_t classIdx = CurrentCode().parentClassCodeIndex;
      if (classIdx > 0 && classIdx < codes_.size() && codes_[classIdx].type == CodeClass) {
        for (size_t ci = classIdx + 1; ci < codes_.size(); ++ci) {
          if (codes_[ci].type == CodeFunction && codes_[ci].parentClassCodeIndex == classIdx) {
            const auto &fullName = codes_[ci].name;
            size_t pos = fullName.find("::");
            if (pos != std::string::npos && pos + 2 < fullName.size() && fullName.substr(pos + 2) == bareFuncName) {
              isBareMethodCoro = true;
              break;
            }
          }
        }
        if (!isBareMethodCoro) {
          isBareMethodCoro = (codes_[classIdx].methodTable.count(bareFuncName) > 0);
        }
        if (!isBareMethodCoro) {
          for (const auto &baseName : codes_[classIdx].baseClassNames) {
            for (size_t j = codes_.size(); j > 0; --j) {
              size_t ci = j - 1;
              if (codes_[ci].type == CodeClass && codes_[ci].name == baseName) {
                if (codes_[ci].methodTable.count(bareFuncName) > 0) {
                  isBareMethodCoro = true;
                  break;
                }
                for (size_t k = ci + 1; k < codes_.size(); ++k) {
                  if (codes_[k].type == CodeFunction && codes_[k].parentClassCodeIndex == ci) {
                    const auto &fullName = codes_[k].name;
                    size_t pos = fullName.find("::");
                    if (pos != std::string::npos && pos + 2 < fullName.size() &&
                        fullName.substr(pos + 2) == bareFuncName) {
                      isBareMethodCoro = true;
                      break;
                    }
                  }
                }
                if (isBareMethodCoro) {
                  break;
                }
              }
            }
            if (isBareMethodCoro) {
              break;
            }
          }
        }
      }
    }
  }

  if (isBareMethodCoro) {
    const auto &bareFuncName = *callExpr->expr.Call.function->expr.Name.identifier;
    if (coHasKwArgs) {
      frontend::RaiseFrontendFatal(
        parser_->filename(), callExpr->lineStart, callExpr->columnStart, 1,
        "keyword arguments in a co call require a module-level function; '" + bareFuncName + "' is a method call");
    }
    // Bare-name method coroutine: co methodName(args)
    // Compile as method-call pattern: LoadLocal(this) + LoadConst("methodName") + args + Inst_Co
    ssize_t thisIndex = FindSymbolIndex("this");

    int colLen = callExpr->columnEnd - callExpr->columnStart;
    if (colLen < 1) {
      colLen = 1;
    }

    // Load 'this' object
    InstCall loadThis = {.inst = Inst_LoadLocal,
                         .offset = thisIndex,
                         .lineno = callExpr->lineStart,
                         .colStart = callExpr->columnStart,
                         .colLen = colLen};
    AddInstruction(loadThis);

    // Load method name as string constant
    ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
    Constant methodConst;
    methodConst.type = ConstType_str;
    methodConst.value.str = bareFuncName.c_str();
    constantPool(CurrentCodeIndex()).emplace_back(methodConst);
    InstCall loadMethodName = {.inst = Inst_LoadConst,
                               .offset = methodNameIndex,
                               .lineno = callExpr->lineStart,
                               .colStart = callExpr->columnStart,
                               .colLen = colLen};
    AddInstruction(loadMethodName);

    // Compile arguments
    int argc = 0;
    if (callExpr->expr.Call.list != nullptr) {
      if (callExpr->expr.Call.list->type == ExprType_List) {
        argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
        for (size_t i = 0; i < static_cast<size_t>(argc); ++i) {
          CallExprHandler(callExpr->expr.Call.list->expr.List.values[i]);
        }
      } else {
        argc = 1;
        CallExprHandler(callExpr->expr.Call.list);
      }
    }

    // Emit Inst_Co (method path -- InstCo sees SlotString and binds this)
    InstCall inst = {.inst = Inst_Co,
                     .offset = static_cast<ssize_t>(argc),
                     .lineno = callExpr->lineStart,
                     .colStart = callExpr->columnStart,
                     .colLen = colLen};
    AddInstruction(inst);
    LOG_D << "bare-name method coroutine: this." << bareFuncName;
    return true;
  }

  // Compile the function expression (pushes function reference onto stack)
  // For intrinsic coroutines, DefineFunc already pushed the wrapper function slot
  if (!isIntrinsicCoro) {
    CallExprHandler(callExpr->expr.Call.function);
  }

  // Compile arguments
  int argc = 0;
  if (coHasKwArgs) {
    // Module-level function with keyword args: resolve the callee's Code and
    // reorder statically (same contract as a plain call's de-kwargs). The
    // guards above already rejected every non-function shape, so an unknown
    // callee name here means the function is not resolvable at compile time.
    if (callExpr->expr.Call.function->type != ExprType_Name) {
      frontend::RaiseFrontendFatal(parser_->filename(), callExpr->lineStart, callExpr->columnStart, 1,
                                   "keyword arguments in a co call require a module-level function");
    }
    const auto &funcName = *callExpr->expr.Call.function->expr.Name.identifier;
    // The static de-kwargs below validates the arguments against the
    // module-level function of this name, while InstCo starts whatever value
    // the scope chain actually resolves at runtime. When the name resolves to
    // a local/parameter binding, an enclosing scope binding, or a reassigned
    // module slot, the validated Code and the spawned callee diverge - reject
    // the shape with a guiding error (the plain-call form keeps runtime
    // dispatch and stays legal).
    size_t shadowFoundCodeIndex;
    int shadowDepth = 0;
    const auto coShadowScopeIndex = FindSymbolInScopeChain(funcName, shadowFoundCodeIndex, shadowDepth);
    if (CurrentCode().type == CodeFunction) {
      const auto coLocalIndex = FindSymbolIndex(funcName);
      if (coLocalIndex != -1 && !IsOuterScopeSymbol(funcName)) {
        frontend::RaiseFrontendFatal(parser_->filename(), callExpr->lineStart, callExpr->columnStart, 1,
                                     "keyword arguments in a co call require a module-level function; '" + funcName +
                                       "' resolves to a local or parameter binding at the call site");
      }
      if (coShadowScopeIndex != -1 && shadowDepth > 0 &&
          codes_[shadowFoundCodeIndex].localDeclNames.count(funcName) > 0) {
        frontend::RaiseFrontendFatal(parser_->filename(), callExpr->lineStart, callExpr->columnStart, 1,
                                     "keyword arguments in a co call require a module-level function; '" + funcName +
                                       "' resolves to an enclosing scope binding at the call site");
      }
    }
    if (moduleFuncRebindNames_.count(funcName) > 0) {
      frontend::RaiseFrontendFatal(parser_->filename(), callExpr->lineStart, callExpr->columnStart, 1,
                                   "keyword arguments in a co call require a module-level function; '" + funcName +
                                     "' has been reassigned at module level before this call");
    }
    auto codeIter = funcNameToCodeIndex_.find(funcName);
    if (codeIter == funcNameToCodeIndex_.end()) {
      frontend::RaiseFrontendFatal(parser_->filename(), callExpr->lineStart, callExpr->columnStart, 1,
                                   "keyword arguments in a co call require a module-level function; '" + funcName +
                                     "' is not resolvable at compile time");
    }
    std::vector<ExprConstPtr> positionalArgs;
    std::vector<std::pair<std::string, ExprConstPtr>> keywordPairs;
    for (size_t i = 0; i < coArgList->expr.List.len; ++i) {
      ExprConstPtr elem = coArgList->expr.List.values[i];
      if (IsKeywordArgPair(elem)) {
        keywordPairs.emplace_back(GetKeywordArgName(elem), GetKeywordArgValue(elem));
      } else {
        positionalArgs.push_back(elem);
      }
    }
    int lineno = callExpr->lineStart;
    int colStart = callExpr->columnStart;
    int colLen = callExpr->columnEnd - callExpr->columnStart;
    if (colLen < 1) {
      colLen = 1;
    }
    argc = static_cast<int>(
      DeKwargsAndEmitArgs(codeIter->second, 0, positionalArgs, keywordPairs, funcName, lineno, colStart, colLen));
    InstCall inst = {
      .inst = Inst_Co, .offset = static_cast<ssize_t>(argc), .lineno = lineno, .colStart = colStart, .colLen = colLen};
    AddInstruction(inst);
    return true;
  }
  if (callExpr->expr.Call.list != nullptr) {
    if (callExpr->expr.Call.list->type == ExprType_List) {
      argc = static_cast<int>(callExpr->expr.Call.list->expr.List.len);
      for (size_t i = 0; i < static_cast<size_t>(argc); ++i) {
        CallExprHandler(callExpr->expr.Call.list->expr.List.values[i]);
      }
    } else {
      argc = 1;
      CallExprHandler(callExpr->expr.Call.list);
    }
  }

  // Emit Inst_Co
  int lineno = callExpr->lineStart;
  int colStart = callExpr->columnStart;
  int colLen = callExpr->columnEnd - callExpr->columnStart;
  if (colLen < 1) {
    colLen = 1;
  }
  InstCall inst = {
    .inst = Inst_Co, .offset = static_cast<ssize_t>(argc), .lineno = lineno, .colStart = colStart, .colLen = colLen};
  AddInstruction(inst);
  return true;
}

}  // namespace compiler
}  // namespace lang
