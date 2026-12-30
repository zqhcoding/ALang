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

// List/dict/set literals and the keyword-argument stack-layout
// helpers, extracted verbatim from compiler.cc.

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

bool IsKeywordArgPair(ExprConstPtr elem) {
  return elem != nullptr && elem->type == ExprType_KwPair && elem->expr.KwPair.name != nullptr &&
         elem->expr.KwPair.name->type == ExprType_Name && elem->expr.KwPair.value != nullptr;
}

// Extract keyword name from a keyword arg pair node
const std::string &GetKeywordArgName(ExprConstPtr pair) { return *pair->expr.KwPair.name->expr.Name.identifier; }

// Extract keyword value expression from a keyword arg pair node
ExprConstPtr GetKeywordArgValue(ExprConstPtr pair) { return pair->expr.KwPair.value; }

// Emit keyword args as DoCallKw/CallMethodKw stack layout: posArgs, then kwNameStr+kwValue pairs

bool ClassInitStoresToSymbol(const Code &classCode, ssize_t symIdx) {
  for (const auto &inst : classCode.insts) {
    if ((inst.inst == Inst_StoreLocal || inst.inst == Inst_StoreLocalFast) && inst.offset == symIdx) {
      return true;
    }
  }
  return false;
}

bool Compiler::CompileList(ExprConstPtr expr) { return CompileListWithHolders(expr, nullptr); }

bool Compiler::CompileListWithHolders(ExprConstPtr expr, ExprConstPtr *holders) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_List) {
    return false;
  }
  const auto &list = expr->expr.List;
  const auto lineno = expr->lineStart;

  // Load 'list' intrinsic FIRST (so it's at the bottom of args on stack)
  ssize_t listIntrinIndex = -1;
  for (size_t i = 0; i < static_cast<size_t>(intrinsicSize_); ++i) {
    if (symbolPool(0)[i] == "list") {
      listIntrinIndex = static_cast<ssize_t>(i);
      break;
    }
  }
  if (listIntrinIndex == -1) {
    LOG_E << "list intrinsic not found";
    return false;
  }
  int listColLen = expr->columnEnd - expr->columnStart;
  if (listColLen < 1) {
    listColLen = 1;
  }
  InstCall loadList = {.inst = Inst_LoadIntrin,
                       .offset = listIntrinIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = listColLen};
  AddInstruction(loadList);

  // Push all elements onto stack AFTER intrinsic
  for (size_t i = 0; i < list.len; ++i) {
    // A multiple-assignment target that is a simple name hands its name to
    // an anonymous function literal at the same position: the closure then
    // reads the holder as its own binding instead of capturing the
    // enclosing one, and the holder registration feeds the nested
    // capture-cycle check.
    const bool holdsAnon = holders != nullptr && holders[i] != nullptr && holders[i]->type == ExprType_Name &&
                           list.values[i] != nullptr && list.values[i]->type == ExprType_AnonFunc;
    if (holdsAnon) {
      pendingAnonHolderName_ = *holders[i]->expr.Name.identifier;
    }
    CallExprHandler(list.values[i]);
    if (holdsAnon) {
      pendingAnonHolderName_.clear();
    }
  }

  // Call list intrinsic to create array object (argsSize = list.len)
  InstCall callList = {.inst = Inst_CallIntrin,
                       .offset = static_cast<ssize_t>(list.len),
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = listColLen};
  AddInstruction(callList);
  LOG_D << "Create list object with " << list.len << " elements";

  return true;
}

bool Compiler::CompileDict(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Dict) {
    return false;
  }
  const auto &dict = expr->expr.Dict;
  const auto lineno = expr->lineStart;

  // Load 'dict' intrinsic FIRST
  ssize_t dictIntrinIndex = -1;
  for (size_t i = 0; i < static_cast<size_t>(intrinsicSize_); ++i) {
    if (symbolPool(0)[i] == "dict") {
      dictIntrinIndex = static_cast<ssize_t>(i);
      break;
    }
  }
  if (dictIntrinIndex == -1) {
    LOG_E << "dict intrinsic not found";
    return false;
  }
  int dictColLen = expr->columnEnd - expr->columnStart;
  if (dictColLen < 1) {
    dictColLen = 1;
  }
  InstCall loadDict = {.inst = Inst_LoadIntrin,
                       .offset = dictIntrinIndex,
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = dictColLen};
  AddInstruction(loadDict);

  // Duplicate constant keys are rejected at compile time (a literal repeated
  // in one dict display is almost always a bug; the runtime otherwise kept
  // the last value silently). Only literal keys are comparable statically;
  // non-constant keys (variables, expressions) keep the runtime last-wins
  // semantics. Value identity is by parsed value, not spelling, so 0b1 and
  // 1 collide while int 1 and str "1" do not.
  auto constKeyIdentity = [&](ExprConstPtr key) -> std::string {
    if (key == nullptr || key->type != ExprType_Literal) {
      return "";
    }
    const auto &literal = key->expr.Literal;
    const auto &text = *literal.value;
    switch (literal.kind) {
      case LiteralId_int:
        return "int:" +
               std::to_string(ParseIntLiteralOrDie(text, parser_->filename(), key->lineStart, key->columnStart, 1));
      case LiteralId_float:
        return "float:" +
               std::to_string(ParseFloatLiteralOrDie(text, parser_->filename(), key->lineStart, key->columnStart, 1));
      case LiteralId_bool:
        return "bool:" + text;
      case LiteralId_str:
        return "str:" + text;
      default:
        return "";  // fstr and other kinds stay runtime-judged
    }
  };
  std::unordered_map<std::string, ExprConstPtr> seenKeys;
  for (size_t i = 0; i < dict.len; ++i) {
    const std::string identity = constKeyIdentity(dict.keys[i]);
    if (identity.empty()) {
      continue;
    }
    auto [it, inserted] = seenKeys.emplace(identity, dict.keys[i]);
    if (!inserted) {
      frontend::RaiseFrontendFatal(
        parser_->filename(), dict.keys[i]->lineStart, dict.keys[i]->columnStart,
        dict.keys[i]->columnEnd > dict.keys[i]->columnStart ? dict.keys[i]->columnEnd - dict.keys[i]->columnStart : 1,
        "duplicate key '" + *dict.keys[i]->expr.Literal.value + "' in dict literal; keep one entry per key");
    }
  }

  // Push all key-value pairs onto stack AFTER intrinsic
  // Order: key0, value0, key1, value1, ...
  for (size_t i = 0; i < dict.len; ++i) {
    CallExprHandler(dict.keys[i]);
    CallExprHandler(dict.values[i]);
  }

  // Call dict intrinsic to create dict object (argsSize = 2 * dict.len)
  InstCall callDict = {.inst = Inst_CallIntrin,
                       .offset = static_cast<ssize_t>(2 * dict.len),
                       .lineno = lineno,
                       .colStart = expr->columnStart,
                       .colLen = dictColLen};
  AddInstruction(callDict);
  LOG_D << "Create dict object with " << dict.len << " entries";

  return true;
}

bool Compiler::CompileSet(ExprConstPtr expr) {
  CHECK_IF_NULL(expr);
  LOG_D << ToString(expr);
  if (expr->type != ExprType_Set) {
    return false;
  }
  const auto &set = expr->expr.Set;
  const auto lineno = expr->lineStart;

  // Load 'set' intrinsic FIRST
  ssize_t setIntrinIndex = -1;
  for (size_t i = 0; i < static_cast<size_t>(intrinsicSize_); ++i) {
    if (symbolPool(0)[i] == "set") {
      setIntrinIndex = static_cast<ssize_t>(i);
      break;
    }
  }
  if (setIntrinIndex == -1) {
    LOG_E << "set intrinsic not found";
    return false;
  }
  int setColLen = expr->columnEnd - expr->columnStart;
  if (setColLen < 1) {
    setColLen = 1;
  }
  InstCall loadSet = {.inst = Inst_LoadIntrin,
                      .offset = setIntrinIndex,
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = setColLen};
  AddInstruction(loadSet);

  // Push all elements onto stack AFTER intrinsic
  for (size_t i = 0; i < set.len; ++i) {
    CallExprHandler(set.values[i]);
  }

  // Call set intrinsic to create set object (argsSize = set.len)
  InstCall callSet = {.inst = Inst_CallIntrin,
                      .offset = static_cast<ssize_t>(set.len),
                      .lineno = lineno,
                      .colStart = expr->columnStart,
                      .colLen = setColLen};
  AddInstruction(callSet);
  LOG_D << "Create set object with " << set.len << " elements";

  return true;
}

// Check if an expression node is a keyword arg pair (name=value)
void Compiler::EmitKeywordArgs(const std::vector<ExprConstPtr> &positionalArgs,
                               const std::vector<std::pair<std::string, ExprConstPtr>> &keywordPairs, int lineno,
                               int colStart, int colLen) {
  for (size_t i = 0; i < positionalArgs.size(); ++i) {
    CallExprHandler(positionalArgs[i]);
  }
  for (size_t i = 0; i < keywordPairs.size(); ++i) {
    ssize_t kwNameIndex = constantPool(CurrentCodeIndex()).size();
    Constant kwNameConst;
    kwNameConst.type = ConstType_str;
    kwNameConst.value.str = InternString(keywordPairs[i].first);
    constantPool(CurrentCodeIndex()).emplace_back(kwNameConst);
    InstCall loadKwName = {
      .inst = Inst_LoadConst, .offset = kwNameIndex, .lineno = lineno, .colStart = colStart, .colLen = colLen};
    AddInstruction(loadKwName);
    CallExprHandler(keywordPairs[i].second);
  }
}

// De-kwargs: reorder keyword args to match target function's parameter order
// and emit reordered positional args on stack (including default values for unfilled slots).
// For method calls, thisSlotOffset=1 to skip 'this' in argNames[0].
// Returns the total number of args pushed (userParamCount after reordering).
size_t Compiler::DeKwargsAndEmitArgs(size_t codeIndex, size_t thisSlotOffset,
                                     const std::vector<ExprConstPtr> &positionalArgs,
                                     const std::vector<std::pair<std::string, ExprConstPtr>> &keywordPairs,
                                     const std::string &funcName, int lineno, int colStart, int colLen) {
  return DeKwargsAndEmitArgs(codes_[codeIndex], thisSlotOffset, positionalArgs, keywordPairs, funcName, lineno,
                             colStart, colLen);
}

size_t Compiler::DeKwargsAndEmitArgs(const Code &targetCode, size_t thisSlotOffset,
                                     const std::vector<ExprConstPtr> &positionalArgs,
                                     const std::vector<std::pair<std::string, ExprConstPtr>> &keywordPairs,
                                     const std::string &funcName, int lineno, int colStart, int colLen) {
  const auto &argNames = targetCode.argNames;
  size_t userParamCount = argNames.size() - thisSlotOffset;
  std::vector<ExprConstPtr> reorderedArgs(userParamCount, nullptr);
  // Track the source of each filled parameter for better error messages.
  // key=paramName, value="positional" or "keyword"
  std::unordered_map<std::string, std::string> filledNames;

  // Fill positional args
  for (size_t pi = 0; pi < userParamCount && pi < positionalArgs.size(); ++pi) {
    reorderedArgs[pi] = positionalArgs[pi];
    filledNames[argNames[pi + thisSlotOffset]] = "positional";
  }
  // Check positional arg count doesn't exceed params
  if (positionalArgs.size() > userParamCount) {
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, colStart, colLen,
                                 "too many positional arguments (" + std::to_string(positionalArgs.size()) +
                                   ") for function '" + funcName + "' (max: " + std::to_string(userParamCount) + ")");
  }
  // Fill keyword args
  for (const auto &kw : keywordPairs) {
    ssize_t paramIdx = -1;
    for (size_t pi = 0; pi < userParamCount; ++pi) {
      if (argNames[pi + thisSlotOffset] == kw.first) {
        paramIdx = static_cast<ssize_t>(pi);
        break;
      }
    }
    if (paramIdx == -1) {
      frontend::RaiseFrontendFatal(parser_->filename(), lineno, colStart, colLen,
                                   "function '" + funcName + "' has no parameter named '" + kw.first + "'");
    }
    if (filledNames.count(kw.first)) {
      frontend::RaiseFrontendFatal(
        parser_->filename(), lineno, colStart, colLen,
        "parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument");
    }
    reorderedArgs[paramIdx] = kw.second;
    filledNames[kw.first] = "keyword";
  }
  // Compile-time literal-argument check: when the target Code
  // carries parameter annotations, a literal argument that contradicts the
  // annotation is a compile error (non-literal args are validated at
  // runtime by the callee entry).
  auto ConstTypeName = [](ConstType t) -> const char * {
    switch (t) {
      case ConstType_int:
        return "int";
      case ConstType_float:
        return "float";
      case ConstType_bool:
        return "bool";
      case ConstType_str:
        return "str";
      case ConstType_bytes:
        return "bytes";
      case ConstType_list:
        return "list";
      case ConstType_set:
        return "set";
      case ConstType_dict:
        return "dict";
      case ConstType_tensor:
        return "tensor";
      case ConstType_void:
        return "void";
      default:
        return "?";
    }
  };
  for (size_t pi = 0; pi < userParamCount; ++pi) {
    size_t argIdx = pi + thisSlotOffset;
    if (argIdx >= targetCode.argTypes.size() || targetCode.argTypes[argIdx] == End) {
      continue;
    }
    ExprConstPtr arg = reorderedArgs[pi];
    if (arg == nullptr || arg->type != ExprType_Literal) {
      continue;
    }
    ConstType got = End;
    switch (arg->expr.Literal.kind) {
      case LiteralId_int:
        got = ConstType_int;
        break;
      case LiteralId_float:
        got = ConstType_float;
        break;
      case LiteralId_bool:
        got = ConstType_bool;
        break;
      case LiteralId_str:
      case LiteralId_fstr:
        got = ConstType_str;
        break;
      default:
        got = End;
        break;
    }
    const ConstType expected = targetCode.argTypes[argIdx];
    if (got != End && got != expected) {
      frontend::RaiseFrontendFatal(parser_->filename(), arg->lineStart, arg->columnStart, 1,
                                   "parameter '" + argNames[argIdx] + "' expects '" + ConstTypeName(expected) +
                                     "', got literal '" + ConstTypeName(got) + "'");
    }
  }
  // Emit all args in parameter order, fill defaults for unfilled slots
  for (size_t pi = 0; pi < userParamCount; ++pi) {
    if (reorderedArgs[pi] == nullptr) {
      size_t argIdx = pi + thisSlotOffset;
      if (argIdx < targetCode.argDefaults.size()) {
        const auto &def = targetCode.argDefaults[argIdx];
        // Same accepted set as the runtime's HasArgDefault: scalars, the
        // void literal, and container aggregates (fresh container per fill).
        // Aggregate/void defaults used to fall through to the missing-
        // argument error while the positional call path filled them fine.
        bool hasDef = (def.type == ConstType_int || def.type == ConstType_float || def.type == ConstType_bool ||
                       ((def.type == ConstType_str || def.type == ConstType_fstr) && def.value.str != nullptr) ||
                       def.type == ConstType_void ||
                       ((def.type == ConstType_list || def.type == ConstType_set || def.type == ConstType_dict) &&
                        def.agg != nullptr));
        if (hasDef) {
          size_t constIdx = constantPool(CurrentCodeIndex()).size();
          constantPool(CurrentCodeIndex()).emplace_back(def);
          InstCall loadDef = {.inst = Inst_LoadConst,
                              .offset = static_cast<ssize_t>(constIdx),
                              .lineno = lineno,
                              .colStart = colStart,
                              .colLen = colLen};
          AddInstruction(loadDef);
          continue;
        }
      }
      frontend::RaiseFrontendFatal(
        parser_->filename(), lineno, colStart, colLen,
        "missing required argument '" + argNames[pi + thisSlotOffset] + "' for function '" + funcName + "'");
    }
    CallExprHandler(reorderedArgs[pi]);
  }
  return userParamCount;
}

// Returns true when the class's init bytecode stores to the given symbol index
// (i.e. NewObject fills the attribute at runtime), so a constructor may push a
// placeholder for it instead of rejecting it as a missing attribute. Covers
// non-literal attribute defaults, including segments copied from cross-module
// parent classes.
const Code *Compiler::FindMethodCodeForKwargs(const Code &cls, const std::vector<Code> *ownerCodes,
                                              const std::string &methodName, const std::vector<Code> **outOwner,
                                              int depth) {
  if (depth > 32) {
    return nullptr;  // Inheritance cycle guard
  }
  auto mtIter = cls.methodTable.find(methodName);
  if (mtIter != cls.methodTable.end() && (ownerCodes == nullptr || mtIter->second < ownerCodes->size())) {
    *outOwner = ownerCodes;
    return ownerCodes != nullptr ? &(*ownerCodes)[mtIter->second] : &codes_[mtIter->second];
  }
  for (const auto &baseName : cls.baseClassNames) {
    const Code *baseCode = nullptr;
    const std::vector<Code> *baseOwner = nullptr;
    if (ownerCodes != nullptr) {
      for (const auto &cand : *ownerCodes) {
        if (cand.type == CodeClass && cand.name == baseName) {
          baseCode = &cand;
          baseOwner = ownerCodes;
          break;
        }
      }
    }
    if (baseCode == nullptr) {
      for (const auto &[modName, modCodes] : sharedModuleData_->codes) {
        auto modInfoIter = sharedModuleData_->infos.find(modName);
        if (modInfoIter == sharedModuleData_->infos.end() || modInfoIter->second.classNames.count(baseName) == 0) {
          continue;
        }
        for (const auto &cand : modCodes) {
          if (cand.type == CodeClass && cand.name == baseName) {
            baseCode = &cand;
            baseOwner = &modCodes;
            break;
          }
        }
        if (baseCode != nullptr) {
          break;
        }
      }
    }
    if (baseCode != nullptr) {
      const Code *found = FindMethodCodeForKwargs(*baseCode, baseOwner, methodName, outOwner, depth + 1);
      if (found != nullptr) {
        return found;
      }
    }
  }
  return nullptr;
}

bool Compiler::EmitParentClassMethodCall(const std::string &targetClassName, bool importedParent,
                                         const std::string &displayPath, const std::string &funcName, ExprConstPtr expr,
                                         ExprConstPtr funcNameExpr, const std::vector<ExprConstPtr> &posArgs,
                                         const std::vector<std::pair<std::string, ExprConstPtr>> &kwPairs, bool hasKw,
                                         const std::string &definingModule) {
  ssize_t thisIndex = FindSymbolIndex("this");
  if (thisIndex == -1) {
    return false;  // Top-level code: caller falls through to the generic paths
  }
  const auto lineno = funcNameExpr->lineStart;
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

  // Load target class name as string constant. InternString copies into the
  // code's string pool: targetClassName is a local std::string (unlike the
  // AST-backed entityName) and a .c_str() pointer would dangle.
  //
  // The target alone cannot be the bare class name: two modules can define
  // classes with one name, and the runtime resolves an explicit parent call
  // against the loaded class tables. When the defining module is known, the
  // constant carries it prefixed before a unit separator so the runtime
  // scopes the lookup to that module's code range instead of letting module
  // load order decide which same-named class wins.
  std::string targetClassKey = targetClassName;
  if (!definingModule.empty()) {
    targetClassKey = definingModule + "\x1f" + targetClassName;
  }
  ssize_t targetClassNameIndex = constantPool(CurrentCodeIndex()).size();
  Constant classNameConst;
  classNameConst.type = ConstType_str;
  classNameConst.value.str = InternString(targetClassKey);
  constantPool(CurrentCodeIndex()).emplace_back(classNameConst);
  InstCall loadTargetClass = {.inst = Inst_LoadConst,
                              .offset = targetClassNameIndex,
                              .lineno = lineno,
                              .colStart = funcNameExpr->columnStart,
                              .colLen = callColLen};
  AddInstruction(loadTargetClass);

  // Load method name as string constant (AST-backed reference, stable)
  ssize_t methodNameIndex = constantPool(CurrentCodeIndex()).size();
  Constant methodConst;
  methodConst.type = ConstType_str;
  methodConst.value.str = funcName.c_str();
  constantPool(CurrentCodeIndex()).emplace_back(methodConst);
  InstCall loadMethodName = {.inst = Inst_LoadConst,
                             .offset = methodNameIndex,
                             .lineno = lineno,
                             .colStart = funcNameExpr->columnStart,
                             .colLen = callColLen};
  AddInstruction(loadMethodName);

  if (!hasKw) {
    for (const auto &arg : posArgs) {
      CallExprHandler(arg);
    }
    // Call method with explicit target class
    InstCall callMethodExplicit = {.inst = Inst_CallMethodExplicit,
                                   .offset = static_cast<ssize_t>(posArgs.size()),
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
    AddInstruction(callMethodExplicit);
    LOG_D << "Call parent class method: " << displayPath << "." << funcName << " with implicit this";
    return true;
  }

  // Has keyword args - de-kwargs if the method code index is known.
  // Resolve the parent class Code: same-module classes live in codes_;
  // imported classes live in the defining module's codes
  // (sharedModuleData_->codes). The reorder reads the method's parameter
  // list from that Code.
  const Code *parentClassCode = nullptr;
  const std::vector<Code> *ownerCodes = nullptr;
  if (!importedParent) {
    for (size_t c = codes_.size(); c > 0; --c) {
      if (codes_[c - 1].name == targetClassName && codes_[c - 1].type == CodeClass) {
        parentClassCode = &codes_[c - 1];
        break;
      }
    }
  } else {
    for (const auto &[modName, modCodes] : sharedModuleData_->codes) {
      auto modInfoIter = sharedModuleData_->infos.find(modName);
      if (modInfoIter == sharedModuleData_->infos.end() || modInfoIter->second.classNames.count(targetClassName) == 0) {
        continue;
      }
      for (size_t ci = 0; ci < modCodes.size(); ++ci) {
        if (modCodes[ci].type == CodeClass && modCodes[ci].name == targetClassName) {
          parentClassCode = &modCodes[ci];
          ownerCodes = &modCodes;
          break;
        }
      }
      if (parentClassCode != nullptr) {
        break;
      }
    }
  }
  if (parentClassCode == nullptr) {
    frontend::RaiseFrontendFatal(parser_->filename(), lineno, expr->columnStart, callColLen,
                                 "class '" + targetClassName + "' code not found");
  }
  const std::vector<Code> *methodOwner = nullptr;
  const Code *parentMethodCode = FindMethodCodeForKwargs(*parentClassCode, ownerCodes, funcName, &methodOwner, 0);
  if (parentMethodCode != nullptr) {
    // Known method - de-kwargs. The resolved Code lives in methodOwner
    // (nullptr = this compiler's codes_).
    size_t totalArgs = DeKwargsAndEmitArgs(*parentMethodCode, 1, posArgs, kwPairs, funcName, lineno,
                                           funcNameExpr->columnStart, callColLen);
    InstCall callMethodExplicit = {.inst = Inst_CallMethodExplicit,
                                   .offset = static_cast<ssize_t>(totalArgs),
                                   .lineno = expr->lineStart,
                                   .colStart = expr->columnStart,
                                   .colLen = callColLen};
    AddInstruction(callMethodExplicit);
    LOG_D << "Call parent class method (de-kwargs): " << displayPath << "." << funcName << " with " << totalArgs
          << " reordered args";
  } else {
    // Unknown method across the whole MRO - can't de-kwargs statically
    frontend::RaiseFrontendFatal(
      parser_->filename(), lineno, expr->columnStart, callColLen,
      "cannot resolve keyword arguments for method '" + funcName + "' on parent class '" + targetClassName + "'");
  }
  return true;
}

}  // namespace compiler
}  // namespace lang
