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

// Control-flow statements: Block/If/While/For/ForRangeSingle/Break/
// Continue/Pass, extracted verbatim from compiler.cc.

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

// ---- Loop-body binding reset pre-scan ----
// A loop-body binding that some body read reaches textually before the
// assignment that creates it would serve the previous iteration's stale
// value on every iteration after the first (the slot keeps its old payload;
// block scoping only ends the binding, not the slot). The scan walks the body
// syntax before the body compiles: it records which top-level assignment
// targets will create fresh body bindings (mirroring, read-only, the
// compiler's own resolution of whether an assignment creates a binding or
// updates the existing outer binding) and which statements read
// a name before its creating statement. Every such name gets a ResetSlot
// instruction at each iteration start; reads of the unassigned slot then
// raise NameError instead of falling through to an outer binding or a stale
// value.

void Compiler::CollectNameReadsInExpr(ExprConstPtr expr, std::unordered_set<std::string> &reads) {
  if (expr == nullptr) {
    return;
  }
  switch (expr->type) {
    case ExprType_Name: {
      reads.insert(*expr->expr.Name.identifier);
      break;
    }
    case ExprType_Binary: {
      CollectNameReadsInExpr(expr->expr.Binary.left, reads);
      CollectNameReadsInExpr(expr->expr.Binary.right, reads);
      break;
    }
    case ExprType_Ternary: {
      CollectNameReadsInExpr(expr->expr.Ternary.condition, reads);
      CollectNameReadsInExpr(expr->expr.Ternary.trueExpr, reads);
      CollectNameReadsInExpr(expr->expr.Ternary.falseExpr, reads);
      break;
    }
    case ExprType_Unary: {
      CollectNameReadsInExpr(expr->expr.Unary.operand, reads);
      break;
    }
    case ExprType_Attribute: {
      CollectNameReadsInExpr(expr->expr.Attribute.entity, reads);
      break;
    }
    case ExprType_Subscript: {
      CollectNameReadsInExpr(expr->expr.Subscript.entity, reads);
      CollectNameReadsInExpr(expr->expr.Subscript.index, reads);
      break;
    }
    case ExprType_Slice: {
      CollectNameReadsInExpr(expr->expr.Slice.entity, reads);
      CollectNameReadsInExpr(expr->expr.Slice.start, reads);
      CollectNameReadsInExpr(expr->expr.Slice.end, reads);
      CollectNameReadsInExpr(expr->expr.Slice.step, reads);
      break;
    }
    case ExprType_List: {
      for (size_t i = 0; i < expr->expr.List.len; ++i) {
        CollectNameReadsInExpr(expr->expr.List.values[i], reads);
      }
      break;
    }
    case ExprType_Dict: {
      for (size_t i = 0; i < expr->expr.Dict.len; ++i) {
        CollectNameReadsInExpr(expr->expr.Dict.keys[i], reads);
        CollectNameReadsInExpr(expr->expr.Dict.values[i], reads);
      }
      break;
    }
    case ExprType_Set: {
      for (size_t i = 0; i < expr->expr.Set.len; ++i) {
        CollectNameReadsInExpr(expr->expr.Set.values[i], reads);
      }
      break;
    }
    case ExprType_Call: {
      CollectNameReadsInExpr(expr->expr.Call.function, reads);
      CollectNameReadsInExpr(expr->expr.Call.list, reads);
      break;
    }
    case ExprType_KwPair: {
      CollectNameReadsInExpr(expr->expr.KwPair.value, reads);
      break;
    }
    case ExprType_TypeAnnotated: {
      for (size_t i = 0; i < expr->expr.TypeAnnotated.paramsLen; ++i) {
        CollectNameReadsInExpr(expr->expr.TypeAnnotated.params[i], reads);
      }
      break;
    }
    case ExprType_Co: {
      CollectNameReadsInExpr(expr->expr.Co.call, reads);
      break;
    }
    case ExprType_AnonFunc: {
      // Nested function bodies count: a read inside a closure defined before
      // the creating assignment is exactly the stale-capture shape.
      if (expr->expr.AnonFunc.func != nullptr) {
        CollectNameReadsInStmt(expr->expr.AnonFunc.func, reads);
      }
      break;
    }
    default:
      break;
  }
}

void Compiler::CollectNameReadsInStmt(StmtConstPtr stmt, std::unordered_set<std::string> &reads) {
  if (stmt == nullptr) {
    return;
  }
  // Subscript/attribute assignment targets read their entity (and index);
  // a plain Name target is a pure write and contributes nothing.
  auto collectTargetReads = [&reads, this](ExprConstPtr target) {
    if (target == nullptr) {
      return;
    }
    if (target->type == ExprType_Subscript) {
      CollectNameReadsInExpr(target->expr.Subscript.entity, reads);
      CollectNameReadsInExpr(target->expr.Subscript.index, reads);
    } else if (target->type == ExprType_Attribute) {
      CollectNameReadsInExpr(target->expr.Attribute.entity, reads);
    }
  };
  switch (stmt->type) {
    case StmtType_Expr: {
      CollectNameReadsInExpr(stmt->stmt.Expr.value, reads);
      break;
    }
    case StmtType_Assign: {
      CollectNameReadsInExpr(stmt->stmt.Assign.value, reads);
      CollectNameReadsInExpr(stmt->stmt.Assign.typeName, reads);
      collectTargetReads(stmt->stmt.Assign.target);
      break;
    }
    case StmtType_MultiAssign: {
      CollectNameReadsInExpr(stmt->stmt.MultiAssign.value, reads);
      for (size_t i = 0; i < stmt->stmt.MultiAssign.targetsLen; ++i) {
        collectTargetReads(stmt->stmt.MultiAssign.targets[i]);
      }
      break;
    }
    case StmtType_AugAssign: {
      // Augmented assignment reads the target before writing it.
      CollectNameReadsInExpr(stmt->stmt.AugAssign.target, reads);
      CollectNameReadsInExpr(stmt->stmt.AugAssign.value, reads);
      collectTargetReads(stmt->stmt.AugAssign.target);
      break;
    }
    case StmtType_Return: {
      CollectNameReadsInExpr(stmt->stmt.Return.value, reads);
      break;
    }
    case StmtType_Throw: {
      CollectNameReadsInExpr(stmt->stmt.Throw.value, reads);
      break;
    }
    case StmtType_Yield: {
      CollectNameReadsInExpr(stmt->stmt.Yield.value, reads);
      break;
    }
    case StmtType_StdCin: {
      CollectNameReadsInExpr(stmt->stmt.StdCin.value, reads);
      break;
    }
    case StmtType_StdCout: {
      CollectNameReadsInExpr(stmt->stmt.StdCout.value, reads);
      break;
    }
    case StmtType_If: {
      CollectNameReadsInExpr(stmt->stmt.If.condition, reads);
      for (size_t i = 0; i < stmt->stmt.If.ifLen; ++i) {
        CollectNameReadsInStmt(stmt->stmt.If.ifBody[i], reads);
      }
      for (size_t i = 0; i < stmt->stmt.If.elseLen; ++i) {
        CollectNameReadsInStmt(stmt->stmt.If.elseBody[i], reads);
      }
      break;
    }
    case StmtType_While: {
      CollectNameReadsInExpr(stmt->stmt.While.condition, reads);
      for (size_t i = 0; i < stmt->stmt.While.len; ++i) {
        CollectNameReadsInStmt(stmt->stmt.While.body[i], reads);
      }
      break;
    }
    case StmtType_For: {
      CollectNameReadsInExpr(stmt->stmt.For.iterator, reads);
      for (size_t i = 0; i < stmt->stmt.For.len; ++i) {
        CollectNameReadsInStmt(stmt->stmt.For.body[i], reads);
      }
      break;
    }
    case StmtType_Try: {
      for (size_t i = 0; i < stmt->stmt.Try.tryLen; ++i) {
        CollectNameReadsInStmt(stmt->stmt.Try.tryBody[i], reads);
      }
      for (size_t c = 0; c < stmt->stmt.Try.catchCount; ++c) {
        for (size_t i = 0; i < stmt->stmt.Try.catchBodyLens[c]; ++i) {
          CollectNameReadsInStmt(stmt->stmt.Try.catchBodies[c][i], reads);
        }
      }
      for (size_t i = 0; i < stmt->stmt.Try.finallyLen; ++i) {
        CollectNameReadsInStmt(stmt->stmt.Try.finallyBody[i], reads);
      }
      break;
    }
    case StmtType_Block: {
      for (size_t i = 0; i < stmt->stmt.Block.len; ++i) {
        CollectNameReadsInStmt(stmt->stmt.Block.body[i], reads);
      }
      break;
    }
    case StmtType_Function: {
      // Named nested function: its body compiles as a separate code; reads
      // inside it still reach the enclosing binding through capture.
      for (size_t i = 0; i < stmt->stmt.Function.len; ++i) {
        CollectNameReadsInStmt(stmt->stmt.Function.body[i], reads);
      }
      break;
    }
    case StmtType_Class: {
      for (size_t i = 0; i < stmt->stmt.Class.len; ++i) {
        CollectNameReadsInStmt(stmt->stmt.Class.body[i], reads);
      }
      break;
    }
    case StmtType_Property: {
      CollectNameReadsInExpr(stmt->stmt.Property.initializer, reads);
      for (size_t i = 0; i < stmt->stmt.Property.getLen; ++i) {
        CollectNameReadsInStmt(stmt->stmt.Property.getBody[i], reads);
      }
      for (size_t i = 0; i < stmt->stmt.Property.setLen; ++i) {
        CollectNameReadsInStmt(stmt->stmt.Property.setBody[i], reads);
      }
      break;
    }
    case StmtType_Graph: {
      for (size_t i = 0; i < stmt->stmt.Graph.argsLen; ++i) {
        CollectNameReadsInStmt(stmt->stmt.Graph.args[i], reads);
      }
      for (size_t i = 0; i < stmt->stmt.Graph.len; ++i) {
        CollectNameReadsInStmt(stmt->stmt.Graph.body[i], reads);
      }
      break;
    }
    case StmtType_Import: {
      CollectNameReadsInExpr(stmt->stmt.Import.initializerList, reads);
      break;
    }
    default:
      break;
  }
}

bool Compiler::AssignWouldCreateLocalBinding(const std::string &name,
                                             const std::unordered_set<std::string> &simulatedCreated) {
  if (UseDictAccess() || externDeclaredNames_.count(name) > 0) {
    return false;
  }
  // An earlier top-level statement of the same body already bound the name:
  // every later assignment stores through it.
  if (simulatedCreated.count(name) > 0) {
    return false;
  }
  const ssize_t localIndex = FindSymbolIndex(name);
  if (localIndex != -1 && !IsOuterScopeSymbol(name)) {
    // A class-attribute name interned by an earlier member read is not a
    // local: the write stores through the implicit this (same exclusion as
    // CompileAssign).
    if (CurrentCode().localDeclNames.count(name) == 0 && CurrentCode().parentClassCodeIndex > 0) {
      const size_t classIdx = CurrentCode().parentClassCodeIndex;
      if (classIdx < codes_.size() && codes_[classIdx].type == CodeClass &&
          codes_[classIdx].classAttrNames.count(name) > 0) {
        bool shadowedByParam = false;
        for (const auto &argName : CurrentCode().argNames) {
          if (argName == name) {
            shadowedByParam = true;
            break;
          }
        }
        if (!shadowedByParam) {
          return false;
        }
      }
    }
    return false;
  }
  size_t chainCodeIndex = 0;
  int chainDepth = 0;
  const ssize_t chainIdx = FindSymbolInScopeChain(name, chainCodeIndex, chainDepth);
  if (chainIdx != -1 && chainDepth > 0 && chainCodeIndex < codes_.size() && codes_[chainCodeIndex].type == CodeClass) {
    return false;
  }
  if (CurrentCode().type == CodeFunction && OuterNameWasRead(name)) {
    return false;
  }
  return true;
}

void Compiler::ScanLoopBodyResetCandidates(const StmtConstPtr *body, size_t len, std::vector<std::string> &candidates) {
  // Dict-access frames (eval/exec) resolve names at runtime through the
  // name dict; the reset diagnostic path does not apply there.
  if (UseDictAccess() || body == nullptr || len == 0) {
    return;
  }
  std::unordered_set<std::string> createdSoFar;
  std::unordered_map<std::string, size_t> creationIndex;
  std::vector<std::unordered_set<std::string>> readsPerStmt(len);
  for (size_t k = 0; k < len; ++k) {
    if (body[k] == nullptr) {
      continue;
    }
    CollectNameReadsInStmt(body[k], readsPerStmt[k]);
    std::vector<std::string> targets;
    if (body[k]->type == StmtType_Assign && body[k]->stmt.Assign.target != nullptr &&
        body[k]->stmt.Assign.target->type == ExprType_Name) {
      targets.push_back(*body[k]->stmt.Assign.target->expr.Name.identifier);
    } else if (body[k]->type == StmtType_MultiAssign) {
      for (size_t t = 0; t < body[k]->stmt.MultiAssign.targetsLen; ++t) {
        if (body[k]->stmt.MultiAssign.targets[t] != nullptr &&
            body[k]->stmt.MultiAssign.targets[t]->type == ExprType_Name) {
          targets.push_back(*body[k]->stmt.MultiAssign.targets[t]->expr.Name.identifier);
        }
      }
    }
    for (const auto &name : targets) {
      if (createdSoFar.count(name) > 0) {
        continue;
      }
      if (!AssignWouldCreateLocalBinding(name, createdSoFar)) {
        continue;
      }
      createdSoFar.insert(name);
      creationIndex[name] = k;
    }
  }
  std::unordered_set<std::string> seen;
  for (size_t k = 0; k < len; ++k) {
    for (const auto &name : readsPerStmt[k]) {
      if (seen.count(name) > 0) {
        continue;
      }
      auto it = creationIndex.find(name);
      if (it != creationIndex.end() && it->second >= k) {
        candidates.push_back(name);
        seen.insert(name);
      }
    }
  }
}

bool Compiler::CompileBlock(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Block) {
    return false;
  }

#if 0
  // Push the block code.
  auto codeIndex = codes_.size();
  Code code{.type = CodeBlock, .name = "block{#" + std::to_string(codeIndex) + "}"};
  codeStack_.emplace(codes_.size());
  codes_.emplace_back(std::move(code));
#endif

  // Block body. A bare {} block owns the names created inside it; they go
  // out of scope at block exit (frame slots stay allocated for closures that
  // captured them).
  // captured them).
  const auto &blockStmt = stmt->stmt.Block;
  LOG_D << "block body len: " << blockStmt.len;
  PushBlockScope();
  const size_t blkSnap = SnapshotCapturedSlots();
  for (size_t i = 0; i < blockStmt.len; ++i) {
    const auto &stmt = blockStmt.body[i];
    CallStmtHandler(stmt);
    LOG_D << "block body[" << i << "]: " << ToString(stmt);
  }
  PopBlockScopeWithClear(blkSnap, stmt->lineStart, stmt->columnStart, false);

#if 0
  // Make extra return if no explicit return.
  if (lastInst_.inst != Inst_ReturnVal) {
    InstCall ret = {.inst = Inst_ReturnVal,
                    .offset = -1, // offset is not 0, means return void.
                    .lineno = stmt->lineStart};
    AddInstruction(ret);
  }

  codeStack_.pop();
  InstCall enterBlock = {.inst = Inst_EnterBlock,
                         .offset = static_cast<ssize_t>(codeIndex),
                         .lineno = lineno};
  AddInstruction(enterBlock);
#endif

  return true;
}

bool Compiler::CompileIf(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_If) {
    return false;
  }
  // Handle if condition.
  const auto &cond = stmt->stmt.If.condition;
  CallExprHandler(cond);

  size_t pendingJumpFalseIndex;
  int condColLen = cond->columnEnd - cond->columnStart;
  if (condColLen < 1) {
    condColLen = 1;
  }
  InstCall jumpFalseInst = {.inst = Inst_JumpFalse,
                            .offset = 0,
                            .lineno = cond->lineStart,
                            .colStart = cond->columnStart,
                            .colLen = condColLen};
  AddInstruction(jumpFalseInst);
  pendingJumpFalseIndex = CurrentCode().insts.size() - 1;

  // Handle if body. Control-flow bodies do NOT introduce a scope: branch
  // assignments bind in the enclosing function/module scope, so the
  // conditional-init idiom works without pre-declaring. A name whose first
  // binding happens here stays marked "maybe unassigned" unless the
  // alternative path assigns it too: a later read of a name some path may
  // leave unassigned is a compile error.
  const auto ifLen = stmt->stmt.If.ifLen;
  const auto &ifBody = stmt->stmt.If.ifBody;
  const size_t poolSizeBeforeIfBody = symbolPool(CurrentCodeIndex()).size();
  const auto marksBeforeIfBody = SnapshotMaybeUnassigned();
  const size_t logIdxBeforeIfBody = assignedDuringCompileLog_.size();
  const int savedMarkClearLimitIf = markClearDepthLimit_;
  controlFlowBodyDepth_ += 1;
  markClearDepthLimit_ = controlFlowBodyDepth_;
  for (size_t i = 0; i < ifLen; ++i) {
    CallStmtHandler(ifBody[i]);
  }
  markClearDepthLimit_ = savedMarkClearLimitIf;
  controlFlowBodyDepth_ -= 1;
  RestoreMaybeUnassigned(marksBeforeIfBody);
  const bool condIsLiteralTrue = (cond->type == ExprType_Literal && cond->expr.Literal.kind == LiteralId_bool &&
                                  *cond->expr.Literal.value == "true");
  std::unordered_set<std::string> ifBoundNames =
    FirstBindingsInPoolRange(poolSizeBeforeIfBody, symbolPool(CurrentCodeIndex()).size());
  if (!condIsLiteralTrue) {
    // Provisional: the else path may prove the assignment complete below. A
    // literal-true condition skips the mark: the branch always runs.
    for (const auto &bound : ifBoundNames) {
      MarkNameMaybeUnassigned(bound);
    }
  }
  // Add jump instruction for true branch, skip false branch instructions.
  const auto elseLen = stmt->stmt.If.elseLen;
  bool hasLastStmtRetInIfBody = (ifLen != 0 && ifBody[ifLen - 1]->type == StmtType_Return);
  size_t pendingJumpIndex = 0;
  if (elseLen != 0 && !hasLastStmtRetInIfBody) {
    int condColLen = cond->columnEnd - cond->columnStart;
    if (condColLen < 1) {
      condColLen = 1;
    }
    InstCall jumpInst = {.inst = Inst_Jump,
                         .offset = 0,  // Set as if ending offset later.
                         .lineno = cond->lineStart,
                         .colStart = cond->columnStart,
                         .colLen = condColLen};
    AddInstruction(jumpInst);
    pendingJumpIndex = CurrentCode().insts.size() - 1;
  }
  CurrentCode().insts[pendingJumpFalseIndex].offset = CurrentCode().insts.size();

  // Handle else body (the else-if chain recurses through CompileIf). Reads of
  // the if-side bindings inside the else branch are rejected: when the else
  // path runs, those names were never assigned.
  const auto &elseBody = stmt->stmt.If.elseBody;
  const size_t poolSizeBeforeElseBody = symbolPool(CurrentCodeIndex()).size();
  const auto marksBeforeElseBody = SnapshotMaybeUnassigned();
  const size_t logIdxBeforeElse = assignedDuringCompileLog_.size();
  controlFlowBodyDepth_ += 1;
  // The branch's DIRECT assignments prove the name assigned on this path:
  // lift the clear limit to the branch level (a passthrough assignment
  // creates no pool entry, so a pool comparison cannot see it). Nested
  // conditional bodies inside the branch stay above the limit.
  const int savedMarkClearLimit = markClearDepthLimit_;
  markClearDepthLimit_ = controlFlowBodyDepth_;
  for (size_t i = 0; i < elseLen; ++i) {
    CallStmtHandler(elseBody[i]);
  }
  markClearDepthLimit_ = savedMarkClearLimit;
  controlFlowBodyDepth_ -= 1;
  RestoreMaybeUnassigned(marksBeforeElseBody);
  // A name assigned by BOTH paths is definitely assigned from here on: the
  // else's direct assignments clear the if-side marks. Names the if path
  // never assigned keep their mark even when the else assigns them.
  std::unordered_set<std::string> elseAssignedNames;
  for (size_t li = logIdxBeforeElse; li < assignedDuringCompileLog_.size(); ++li) {
    elseAssignedNames.insert(assignedDuringCompileLog_[li]);
  }
  for (const auto &bound : ifBoundNames) {
    if (elseAssignedNames.count(bound) > 0) {
      ClearNameMaybeUnassigned(bound);
    }
  }
  // Names the IF path assigned (its clearing assignments are in the log): a
  // bare-declared name assigned by both paths keeps its lifted mark, because
  // the bare declaration is the pre-declaration both branches assign
  // through. The restore after the if body re-applied the pre-if mark, so
  // the join re-lifts it here on the two-path proof.
  for (size_t li = logIdxBeforeIfBody; li < logIdxBeforeElse; ++li) {
    const std::string &ifAssigned = assignedDuringCompileLog_[li];
    if (elseAssignedNames.count(ifAssigned) > 0) {
      ClearNameMaybeUnassigned(ifAssigned);
    }
  }
  // Names first-bound in the else branch are unassigned on the if path.
  std::unordered_set<std::string> elseBoundNames =
    FirstBindingsInPoolRange(poolSizeBeforeElseBody, symbolPool(CurrentCodeIndex()).size());
  for (const auto &bound : elseBoundNames) {
    MarkNameMaybeUnassigned(bound);
  }

  // Set if ending offset to jump instruction offset.
  if (elseLen != 0 && !hasLastStmtRetInIfBody) {
    CurrentCode().insts[pendingJumpIndex].offset = CurrentCode().insts.size();
  }
  return true;
}

bool Compiler::CompileWhile(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_While) {
    return false;
  }

  // Push empty vectors for break/continue tracking
  pendingBreakJumps_.emplace_back(std::vector<size_t>());
  pendingContinueJumps_.emplace_back(std::vector<size_t>());
  // Snapshot the enclosing-try stack so break/continue only leave tries
  // opened inside this loop body (loopTryDepths_ parallels pendingBreakJumps_).
  loopTryDepths_.push_back(enclosingTries_.size());
  pendingLoopCodeIndices_.emplace_back(CurrentCodeIndex());

  // Handle while condition.
  const auto condIndex = CurrentCode().insts.size();
  const auto &cond = stmt->stmt.While.condition;
  CallExprHandler(cond);

  size_t pendingJumpIndex = 0;
  int condColLen = cond->columnEnd - cond->columnStart;
  if (condColLen < 1) {
    condColLen = 1;
  }
  InstCall jumpFalseInst = {.inst = Inst_JumpFalse,
                            .offset = 0,
                            .lineno = cond->lineStart,
                            .colStart = cond->columnStart,
                            .colLen = condColLen};
  AddInstruction(jumpFalseInst);
  pendingJumpIndex = CurrentCode().insts.size() - 1;

  // Handle while body. Control-flow bodies do NOT introduce a scope: body
  // assignments bind in the enclosing function/module scope and share one
  // slot across iterations, so a closure created in the body observes the
  // live (final) value.
  const auto len = stmt->stmt.While.len;
  const auto &body = stmt->stmt.While.body;
  const size_t poolSizeBeforeWhileBody = symbolPool(CurrentCodeIndex()).size();
  const auto marksBeforeWhileBody = SnapshotMaybeUnassigned();
  const int savedMarkClearLimitWhile = markClearDepthLimit_;
  controlFlowBodyDepth_ += 1;
  markClearDepthLimit_ = controlFlowBodyDepth_;
  for (size_t i = 0; i < len; ++i) {
    CallStmtHandler(body[i]);
  }
  markClearDepthLimit_ = savedMarkClearLimitWhile;
  controlFlowBodyDepth_ -= 1;
  RestoreMaybeUnassigned(marksBeforeWhileBody);
  // The body may run zero times: a name whose first binding happens inside
  // stays maybe-unassigned for reads after the loop (a pre-declared binding
  // is a passthrough write and is never marked).
  MarkFirstBindingsInPoolRange(poolSizeBeforeWhileBody, symbolPool(CurrentCodeIndex()).size());

  // Just jump back to while start position.
  condColLen = cond->columnEnd - cond->columnStart;
  if (condColLen < 1) {
    condColLen = 1;
  }
  InstCall jumpInst = {.inst = Inst_Jump,
                       .offset = static_cast<ssize_t>(condIndex),  // Set offset as while beginning.
                       .lineno = cond->lineStart,
                       .colStart = cond->columnStart,
                       .colLen = condColLen};
  AddInstruction(jumpInst);

  CurrentCode().insts[pendingJumpIndex].offset = CurrentCode().insts.size();

  // Patch all break jumps to exit the loop
  auto &breakJumps = pendingBreakJumps_.back();
  for (size_t jumpIdx : breakJumps) {
    CurrentCode().insts[jumpIdx].offset = CurrentCode().insts.size();
  }

  // Patch all continue jumps to jump to condition check
  auto &continueJumps = pendingContinueJumps_.back();
  for (size_t jumpIdx : continueJumps) {
    CurrentCode().insts[jumpIdx].offset = condIndex;
  }

  // Pop break/continue tracking vectors
  pendingBreakJumps_.pop_back();
  pendingContinueJumps_.pop_back();
  loopTryDepths_.pop_back();
  pendingLoopCodeIndices_.pop_back();

  return true;
}

bool Compiler::CompileFor(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_For) {
    return false;
  }

  const auto &element = stmt->stmt.For.element;
  const auto &iterator = stmt->stmt.For.iterator;
  const auto len = stmt->stmt.For.len;
  const auto &body = stmt->stmt.For.body;

  if (element->type != ExprType_Name) {
    frontend::RaiseFrontendFatal(parser_->filename(), stmt->lineStart, stmt->columnStart, 1,
                                 "for loop element must be a variable name");
  }
  const auto &elemName = *element->expr.Name.identifier;
  const auto lineno = element->lineStart;

  // Unique sequence number per for-loop instance: hidden variables are plain
  // function-scoped symbols, so nested loops reusing the same element name
  // must not share counter/iterator state.
  const int hiddenSeq = ++forHiddenSeq_;

  // Element binding: an extern-declared element name
  // without a local slot routes every iteration to the outer variable through
  // a hidden temp slot; otherwise the element reuses an existing local/param
  // binding or creates a new local. Creating a local for an outer name that
  // was already read is the read-then-shadow hazard and is rejected (6.7).
  const bool elemExtern = CurrentCode().type == CodeFunction && externDeclaredNames_.count(elemName) > 0;
  // Block scoping: the element is ALWAYS a fresh binding scoped to the loop
  // (industry for-of semantics), at module level too. An existing same-name
  // binding is shadowed for the loop's duration and restored afterwards; the
  // loop never writes an outer slot, so the old reuse/const-reject/
  // read-then-shadow rules no longer apply to the element position. The
  // binding registers into the loop-body scope with the entry it displaced,
  // so the scope pop restores the shadowed name and releases the element
  // slot; the module namespace case is the same mechanism (an import binding
  // is restored like any other).
  bool elemRouteExtern = false;
  ssize_t elemShadowedIndex = FindSymbolIndex(elemName);
  ssize_t elemIndex = -1;
  if (elemExtern) {
    // Hidden element slot: the element name itself gains no local binding, so
    // body reads/writes keep resolving to the outer binding via extern while
    // the loop head keeps its own temp.
    std::string elemVarName = "__for_elem_" + std::to_string(hiddenSeq) + "_" + elemName;
    elemIndex = AddSymbol(elemVarName);
    RegisterLoopElementSlot(elemIndex);
    elemRouteExtern = true;
  } else {
    // Pool entry now, name binding deferred: the iterator expression (and
    // the range-shadow checks) must resolve against the pre-loop bindings.
    elemIndex = AddSymbolNoMap(elemName);
    RegisterLoopElementSlot(elemIndex);
    CurrentCode().localDeclNames.insert(elemName);
    NoteModuleFuncRebind(elemName);
    // An expired name (a previous loop's element, or a block-owned binding
    // of the same name) is re-created: the new binding is authoritative.
    if (NameExpired(CurrentCodeIndex(), elemName)) {
      expiredNamesByCode_[CurrentCodeIndex()].erase(elemName);
    }
  }
  auto bindElementName = [&]() {
    if (!elemRouteExtern) {
      BindSymbolName(elemName, elemIndex);
      // The element store is an unconditional per-round assignment: any
      // earlier maybe-unassigned mark on the name (e.g. from a preceding
      // try body binding the same name) no longer applies.
      ClearNameMaybeUnassigned(elemName);
    }
  };

  int forColLen = element->columnEnd - element->columnStart;
  if (forColLen < 1) {
    forColLen = 1;
  }

  // Detect reversed iteration sugar: for v : ~arr
  ExprConstPtr actualIterator = iterator;
  bool isReversed = false;
  if (iterator->type == ExprType_Unary && iterator->expr.Unary.op == OpId_Tilde) {
    isReversed = true;
    actualIterator = iterator->expr.Unary.operand;
  }

  // T9: Specialize 'for elem : range(N)' pattern.
  // Skip list allocation; lower as 'elem = 0; while elem < N { body; elem += 1 }'.
  // Only single-argument range() with non-reversed iteration is supported.
  // The bare name must still resolve to the builtin intrinsic (same shadow
  // rules as the bare intrinsic call path): a shadowing binding must drive
  // the loop from its own return value, not the spelling-matched lowering.
  const auto rangeIntrinsicIndex = FindGlobalSymbolIndex("range");
  const auto rangeShadowLocalIdx = FindSymbolIndex("range");
  const bool rangeShadowedByLocal =
    (CurrentCode().type != CodeModule && functionShadowedIntrinsics_.count("range") > 0 && rangeShadowLocalIdx != -1 &&
     !IsOuterScopeSymbol("range"));
  const bool rangeShadowedInModule = (rangeIntrinsicIndex != -1 && rangeIntrinsicIndex < intrinsicSize_ &&
                                      moduleScopeShadowedIntrinsics_.count(rangeIntrinsicIndex) > 0);
  const bool rangeIsBuiltin = (rangeIntrinsicIndex != -1 && rangeIntrinsicIndex < intrinsicSize_ &&
                               !rangeShadowedByLocal && !rangeShadowedInModule);
  const size_t rangeCodesSnap = SnapshotCapturedSlots();
  if (!isReversed && rangeIsBuiltin && actualIterator->type == ExprType_Call &&
      actualIterator->expr.Call.function != nullptr && actualIterator->expr.Call.function->type == ExprType_Name &&
      *(actualIterator->expr.Call.function->expr.Name.identifier) == "range" &&
      actualIterator->expr.Call.list != nullptr && actualIterator->expr.Call.list->type == ExprType_List &&
      actualIterator->expr.Call.list->expr.List.len == 1) {
    bool rangeOk =
      CompileForRangeSingle(stmt, actualIterator->expr.Call.list->expr.List.values[0], elemName, elemIndex, lineno,
                            element, len, body, elemRouteExtern, bindElementName, elemShadowedIndex);
    // The element's fresh binding dies. A shadowed outer binding (including
    // an imported module namespace) gets its original pool index restored so
    // post-loop references resolve to it again; the dead slots are cleared
    // so they do not pin their last heap values.
    bool rangeElementUncaptured = true;
    if (!elemRouteExtern) {
      rangeElementUncaptured = CapturedNamesSince(rangeCodesSnap).count(elemName) == 0;
      if (rangeElementUncaptured) {
        for (ssize_t capturedSlot : CapturedSlotsSince(rangeCodesSnap)) {
          if (capturedSlot == elemIndex) {
            rangeElementUncaptured = false;
            break;
          }
        }
      }
    }
    if (!elemRouteExtern) {
      if (elemShadowedIndex >= 0) {
        symbolIndexMap(CurrentCodeIndex())[elemName] = elemShadowedIndex;
      } else {
        if (!UseDictAccess() && CurrentCode().type != CodeModule) {
          symbolIndexMap(CurrentCodeIndex()).erase(elemName);
          ExpireName(CurrentCodeIndex(), elemName);
        }
        if (rangeElementUncaptured && CurrentCode().type != CodeModule) {
          AddInstruction({.inst = Inst_ClearSlot,
                          .offset = elemIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen});
        }
      }
    }
    return rangeOk;
  }

  // Evaluate the iterator expression exactly once and keep it in a hidden
  // local for the whole loop ('for x : expr' is a one-time snapshot, like
  // Python/C++/JS range-for). Re-evaluating it per iteration broke
  // side-effecting iterators: 'for n : fs.listDir(dir)' re-listed the
  // shrinking directory on every iteration and silently skipped entries.
  // Simple Name iterators keep direct name loads (no extra temp), preserving
  // the existing mutation-visibility semantics and the T8 len-hoist path.
  ssize_t iterIndex = -1;
  if (actualIterator->type != ExprType_Name) {
    std::string iterVarName = "__for_iter_" + std::to_string(hiddenSeq) + "_" + elemName;
    iterIndex = FindSymbolIndex(iterVarName);
    if (iterIndex == -1) {
      iterIndex = AddSymbol(iterVarName);
    }
    CallExprHandler(actualIterator);
    InstCall storeIter = {.inst = Inst_StoreLocal,
                          .offset = iterIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeIter);
  }

  // Module-scope element binding over an intrinsic name (e.g. 'for id : ...')
  // shadows the builtin from here on: body reads resolve to the element slot
  // instead of the LoadIntrin fast path, and the binding keeps the last
  // element value after the loop, matching a module-level assignment of the
  // same name. Registered only after the iterator expression compiles so a
  // self-referencing iterator (e.g. 'for sum : sum(xs)') still snapshots the
  // builtin call form before the first element store lands in the slot.
  if (CurrentCode().type == CodeModule && elemIndex >= 0 && elemIndex < intrinsicSize_) {
    moduleScopeShadowedIntrinsics_.insert(elemIndex);
  }

  // Emit the iterator value for condition/element-load: hidden local when the
  // iterator was materialized into a temp, otherwise the original expression.
  auto EmitIteratorLoad = [&]() {
    if (iterIndex >= 0) {
      InstCall loadIter = {.inst = Inst_LoadLocal,
                           .offset = iterIndex,
                           .lineno = lineno,
                           .colStart = element->columnStart,
                           .colLen = forColLen};
      AddInstruction(loadIter);
    } else if (isReversed) {
      CallExprHandler(actualIterator);
    } else {
      CallExprHandler(iterator);
    }
  };

  // Create hidden counter variable "__for_idx_<seq>_<elemName>"
  std::string idxVarName = "__for_idx_" + std::to_string(hiddenSeq) + "_" + elemName;
  ssize_t idxIndex = FindSymbolIndex(idxVarName);
  if (idxIndex == -1) {
    idxIndex = AddSymbol(idxVarName);
  }
  // Hidden counter is always int (initialized with 0 or array.len-1)
  {
    auto &cd = codes_[CurrentCodeIndex()];
    if (static_cast<size_t>(idxIndex) >= cd.varTypes.size()) {
      cd.varTypes.resize(static_cast<size_t>(idxIndex) + 1, End);
    }
    cd.varTypes[static_cast<size_t>(idxIndex)] = ConstType_int;
  }

  // Initialize counter
  if (isReversed) {
    // idx = array.len - 1
    EmitIteratorLoad();
    ssize_t lenSymIndex = FindSymbolIndex("len");
    if (lenSymIndex == -1) {
      lenSymIndex = AddSymbol("len");
    }
    InstCall loadAttr = {.inst = Inst_LoadAttr,
                         .offset = lenSymIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadAttr);
    InstCall loadOne = {.inst = Inst_LoadConst,
                        .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    Constant oneConst2;
    oneConst2.type = ConstType_int;
    oneConst2.value.int_ = 1;
    constantPool(CurrentCodeIndex()).emplace_back(oneConst2);
    AddInstruction(loadOne);
    InstCall subOne = {
      .inst = Inst_BinarySub, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(subOne);
    InstCall storeIdxInit = {.inst = Inst_StoreLocal,
                             .offset = idxIndex,
                             .lineno = lineno,
                             .colStart = element->columnStart,
                             .colLen = forColLen};
    AddInstruction(storeIdxInit);
  } else {
    // idx = 0
    InstCall loadZero = {.inst = Inst_LoadConst,
                         .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    Constant zeroConst;
    zeroConst.type = ConstType_int;
    zeroConst.value.int_ = 0;
    constantPool(CurrentCodeIndex()).emplace_back(zeroConst);
    AddInstruction(loadZero);
    InstCall storeIdx = {.inst = Inst_StoreLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(storeIdx);
  }

  // NOTE: The old T8 len-hoist (evaluating arr.len once into a hidden local
  // via LoadAttr for simple Name iterators) was removed. ForInAdvance reads
  // the container length inline with no per-iteration LoadAttr, and the
  // LoadAttr-based hoist broke for-in over SlotIterator values, which carry
  // no .len attribute. All forward loops now take the unified T10 path.

  // Hidden bound local: the source's live entry count as of loop entry. The
  // loop head pushes it next to the cursor so ForInAdvance freezes the visit
  // count: body-driven appends / inserts cannot extend the walk (removals
  // still end it early through the live-length checks).
  ssize_t boundIndex = -1;
  if (!isReversed) {
    std::string boundVarName = "__for_bound_" + std::to_string(hiddenSeq) + "_" + elemName;
    boundIndex = FindSymbolIndex(boundVarName);
    if (boundIndex == -1) {
      boundIndex = AddSymbol(boundVarName);
    }
    {
      auto &cd = codes_[CurrentCodeIndex()];
      if (static_cast<size_t>(boundIndex) >= cd.varTypes.size()) {
        cd.varTypes.resize(static_cast<size_t>(boundIndex) + 1, End);
      }
      cd.varTypes[static_cast<size_t>(boundIndex)] = ConstType_int;
    }
    EmitIteratorLoad();
    InstCall forInBound = {
      .inst = Inst_ForInBound, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(forInBound);
    InstCall storeBound = {.inst = Inst_StoreLocal,
                           .offset = boundIndex,
                           .lineno = lineno,
                           .colStart = element->columnStart,
                           .colLen = forColLen};
    AddInstruction(storeBound);
  }

  // The iterator expression saw the pre-loop bindings; the element name
  // binds now (before the loop head and body compile).
  bindElementName();

  // Loop start position
  const auto loopStartIndex = CurrentCode().insts.size();

  // T10: Unified for-in loop head for the generic (non-T8-hoisted, forward)
  // path. The ForInAdvance instruction pops [iter, idx] and pushes
  // [elem, newIdx], dispatching at runtime between the SlotIterator protocol
  // (native generators, map/filter chains) and the legacy container shapes
  // (List/String/Bytes, with LoadSubscript-identical element access). The
  // cursor lives in the same hidden idx local, so continue lands on the loop
  // head and break falls out of the exit jump patched below.
  ssize_t pendingJumpFalseIndex = -1;     // legacy condition path
  ssize_t pendingForInAdvanceIndex = -1;  // T10 unified path
  if (!isReversed) {
    EmitIteratorLoad();
    InstCall loadBound = {.inst = Inst_LoadLocal,
                          .offset = boundIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(loadBound);
    InstCall loadIdx = {.inst = Inst_LoadLocal,
                        .offset = idxIndex,
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    AddInstruction(loadIdx);
    InstCall forInAdvance = {.inst = Inst_ForInAdvance,
                             .offset = 0,  // patched to the loop exit below
                             .lineno = lineno,
                             .colStart = element->columnStart,
                             .colLen = forColLen};
    AddInstruction(forInAdvance);
    pendingForInAdvanceIndex = CurrentCode().insts.size() - 1;
    InstCall storeIdxNew = {.inst = Inst_StoreLocal,
                            .offset = idxIndex,
                            .lineno = lineno,
                            .colStart = element->columnStart,
                            .colLen = forColLen};
    AddInstruction(storeIdxNew);
    InstCall storeElem = {.inst = Inst_StoreLocal,
                          .offset = elemIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeElem);
    if (elemRouteExtern) {
      // Route the element to the outer binding declared by extern:
      // the loop head loads the hidden element temp and stores it outward, so
      // body reads and writes of the element name operate on the outer
      // variable and the outer keeps the last iterated value after the loop.
      InstCall loadElemRoute = {.inst = Inst_LoadLocal,
                                .offset = elemIndex,
                                .lineno = lineno,
                                .colStart = element->columnStart,
                                .colLen = forColLen};
      AddInstruction(loadElemRoute);
      EmitExternStore(elemName, lineno, element->columnStart, forColLen);
    }
  } else {
    // Legacy loop head: condition check
    InstCall loadIdx = {.inst = Inst_LoadLocal,
                        .offset = idxIndex,
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    AddInstruction(loadIdx);
    if (isReversed) {
      // idx >= 0
      InstCall loadZeroCheck = {.inst = Inst_LoadConst,
                                .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                                .lineno = lineno,
                                .colStart = element->columnStart,
                                .colLen = forColLen};
      Constant zeroConstCheck;
      zeroConstCheck.type = ConstType_int;
      zeroConstCheck.value.int_ = 0;
      constantPool(CurrentCodeIndex()).emplace_back(zeroConstCheck);
      AddInstruction(loadZeroCheck);
      InstCall compare = {.inst = Inst_Compare,
                          .offset = OpId_GreaterEqual,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
      AddInstruction(compare);
    }

    InstCall jumpFalseInst = {
      .inst = Inst_JumpFalse, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(jumpFalseInst);
    pendingJumpFalseIndex = CurrentCode().insts.size() - 1;

    // Load array element: array[index]
    EmitIteratorLoad();
    InstCall loadIdx2 = {.inst = Inst_LoadLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadIdx2);
    InstCall loadSubscript = {
      .inst = Inst_LoadSubscript, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(loadSubscript);

    InstCall storeElem = {.inst = Inst_StoreLocal,
                          .offset = elemIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeElem);
    if (elemRouteExtern) {
      // Route the element to the outer binding declared by extern:
      // the loop head loads the hidden element temp and stores it outward, so
      // body reads and writes of the element name operate on the outer
      // variable and the outer keeps the last iterated value after the loop.
      InstCall loadElemRoute = {.inst = Inst_LoadLocal,
                                .offset = elemIndex,
                                .lineno = lineno,
                                .colStart = element->columnStart,
                                .colLen = forColLen};
      AddInstruction(loadElemRoute);
      EmitExternStore(elemName, lineno, element->columnStart, forColLen);
    }
  }

  pendingBreakJumps_.emplace_back(std::vector<size_t>());
  pendingContinueJumps_.emplace_back(std::vector<size_t>());
  loopTryDepths_.push_back(enclosingTries_.size());
  pendingLoopCodeIndices_.emplace_back(CurrentCodeIndex());

  // Loop body: control-flow bodies do NOT introduce a scope -- body
  // assignments bind in the enclosing function/module scope and share one
  // slot across iterations. Only the ELEMENT keeps its per-round fresh
  // binding. The element's displaced binding is restored manually at loop
  // exit (no block scope pops here).
  const size_t capturedBeforeBody = SnapshotCapturedSlots();
  const size_t capturedNamesBeforeBody = SnapshotCapturedNames();
  const size_t poolSizeBeforeForBody = symbolPool(CurrentCodeIndex()).size();
  const auto marksBeforeForBody = SnapshotMaybeUnassigned();
  const int savedMarkClearLimitFor = markClearDepthLimit_;
  PushActiveLoopElement(elemRouteExtern ? -1 : elemIndex);

  controlFlowBodyDepth_ += 1;
  markClearDepthLimit_ = controlFlowBodyDepth_;
  for (size_t i = 0; i < len; ++i) {
    CallStmtHandler(body[i]);
  }
  markClearDepthLimit_ = savedMarkClearLimitFor;
  controlFlowBodyDepth_ -= 1;
  PopActiveLoopElement();
  RestoreMaybeUnassigned(marksBeforeForBody);
  // The iterator may be empty: first bindings inside the body stay
  // maybe-unassigned for reads after the loop.
  MarkFirstBindingsInPoolRange(poolSizeBeforeForBody, symbolPool(CurrentCodeIndex()).size());

  // Back-edge per-round upvalue closes: closing at the round boundary
  // freezes this round's ELEMENT binding into the closures' upvalues, so the
  // next round's captures start fresh (per-iteration element binding).
  // Emitted only when a body closure actually captured the element --
  // uncaptured loops keep their exact pre-block-scoping bytecode (and JIT
  // traceability). The continue target is repointed to the close block so
  // the `continue` path isolates rounds identically.
  const auto capturedInBody = CapturedSlotsSince(capturedBeforeBody);
  std::vector<ssize_t> closeSlots;
  if (!elemRouteExtern) {
    bool elemCaptured = false;
    for (ssize_t capturedSlot : capturedInBody) {
      if (capturedSlot == elemIndex) {
        elemCaptured = true;
        break;
      }
    }
    // Module-level closures read their captures through baked LoadGlobal
    // offsets rather than frame-slot captures: consult the codes-level view
    // too, or the per-round element close never fires at module scope.
    if (!elemCaptured && CapturedNamesSince(capturedNamesBeforeBody).count(elemName) > 0) {
      elemCaptured = true;
    }
    if (elemCaptured) {
      closeSlots.emplace_back(elemIndex);
    }
  }
  const size_t closeBlockIndex = CurrentCode().insts.size();
  for (ssize_t slot : closeSlots) {
    AddInstruction({.inst = Inst_CloseSlotUpvalue,
                    .offset = slot,
                    .lineno = lineno,
                    .colStart = element->columnStart,
                    .colLen = forColLen});
  }

  // Update counter (this is where continue jumps to on the legacy paths).
  // The T10 unified path advances the cursor inside ForInAdvance, so continue
  // lands on the close block ahead of the loop head.
  size_t continueTarget = closeBlockIndex;
  if (isReversed) {
    const auto incrementIndex = CurrentCode().insts.size();
    continueTarget = incrementIndex;
    InstCall loadIdx3 = {.inst = Inst_LoadLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadIdx3);
    InstCall loadOneBC = {.inst = Inst_LoadConst,
                          .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    Constant oneConstBC;
    oneConstBC.type = ConstType_int;
    oneConstBC.value.int_ = 1;
    constantPool(CurrentCodeIndex()).emplace_back(oneConstBC);
    AddInstruction(loadOneBC);
    if (isReversed) {
      InstCall decOne = {
        .inst = Inst_BinarySub, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
      AddInstruction(decOne);
    } else {
      InstCall incOne = {
        .inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
      AddInstruction(incOne);
    }
    InstCall storeIdx2 = {.inst = Inst_StoreLocal,
                          .offset = idxIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeIdx2);
  }

  InstCall jumpBack = {.inst = Inst_Jump,
                       .offset = static_cast<ssize_t>(loopStartIndex),
                       .lineno = lineno,
                       .colStart = element->columnStart,
                       .colLen = forColLen};
  AddInstruction(jumpBack);

  const auto loopExitIndex = CurrentCode().insts.size();
  if (pendingJumpFalseIndex >= 0) {
    CurrentCode().insts[pendingJumpFalseIndex].offset = loopExitIndex;
  }
  if (pendingForInAdvanceIndex >= 0) {
    CurrentCode().insts[pendingForInAdvanceIndex].offset = loopExitIndex;
  }

  auto &breakJumps = pendingBreakJumps_.back();
  for (size_t jumpIdx : breakJumps) {
    CurrentCode().insts[jumpIdx].offset = loopExitIndex;
  }
  auto &continueJumps = pendingContinueJumps_.back();
  for (size_t jumpIdx : continueJumps) {
    CurrentCode().insts[jumpIdx].offset = continueTarget;
  }
  pendingBreakJumps_.pop_back();
  pendingContinueJumps_.pop_back();
  loopTryDepths_.pop_back();
  pendingLoopCodeIndices_.pop_back();

  // Loop exit: the element's fresh binding dies. A shadowed outer binding
  // (including an imported module namespace) gets its original pool index
  // restored so post-loop references resolve to it again; the dead slots are
  // cleared so they do not pin their last heap values.
  if (!elemRouteExtern) {
    if (elemShadowedIndex >= 0) {
      symbolIndexMap(CurrentCodeIndex())[elemName] = elemShadowedIndex;
    } else {
      // Dict-based frames keep the entry (runtime name resolution); the
      // killed-name gate handles post-loop read visibility. Module-level
      // element bindings persist (the module-level binding rule).
      if (!UseDictAccess() && CurrentCode().type != CodeModule) {
        symbolIndexMap(CurrentCodeIndex()).erase(elemName);
        ExpireName(CurrentCodeIndex(), elemName);
      }
      // Module-level element slots are read by closures through the baked
      // LoadGlobal offset (module globals are live views, not upvalues), so
      // clearing here would hand every later closure read a void. The slot
      // keeps the last element value until the module frame ends.
      if (closeSlots.empty() && CurrentCode().type != CodeModule) {
        AddInstruction({.inst = Inst_ClearSlot,
                        .offset = elemIndex,
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen});
      }
    }
  }

  return true;
}

// Helper: check if an expression contains a mutating method call on 'iterName'.
// Mutating methods: append, pop, clear, insert, remove, extend, erase, push, shift, unshift.
// Conservative: only checks direct 'iterName.method(...)' patterns; does not
// track aliases or nested calls. Returns true if a mutating call is found.
// T9: Specialized lowering for 'for elem : range(N)'.
// Semantics match the documented range() behavior (the range is
// materialized before the loop starts) and the observable behavior of the
// generic for-in path:
//   - the bound expression is evaluated exactly ONCE into a hidden temp;
//   - a hidden counter drives the iteration and the element slot is re-stored
//     from the counter every iteration, so assigning to the element inside the
//     body neither truncates the loop nor corrupts the iteration state.
// No list is allocated. Only single-arg range with non-reversed iteration is
// supported; other forms fall back to the generic CompileFor path.
bool Compiler::CompileForRangeSingle(StmtConstPtr stmt, ExprConstPtr rangeArg, const std::string &elemName,
                                     ssize_t elemIndex, int lineno, ExprConstPtr element, size_t len,
                                     const StmtConstPtr *body, bool elemRouteExtern,
                                     const std::function<void()> &bindElement, ssize_t elemReplacedBinding) {
  CHECK_IF_NULL(stmt);
  const int forColLen = (element->columnEnd > element->columnStart) ? (element->columnEnd - element->columnStart) : 1;
  const int hiddenSeq = ++forHiddenSeq_;

  // Bound snapshot: evaluate the range argument exactly once into a hidden
  // temp (aligns with the __for_iter_* pattern of the generic path). With
  // materialized-list semantics, body mutations of the bound variable must
  // not extend or shrink the iteration.
  const std::string boundVarName = "__for_iter_" + std::to_string(hiddenSeq) + "_" + elemName;
  ssize_t boundIndex = FindSymbolIndex(boundVarName);
  if (boundIndex == -1) {
    boundIndex = AddSymbol(boundVarName);
  }
  CallExprHandler(rangeArg);
  // The range argument saw the pre-loop bindings; the element name binds now
  // (before the loop head and body compile).
  bindElement();
  {
    InstCall storeBound = {.inst = Inst_StoreLocal,
                           .offset = boundIndex,
                           .lineno = lineno,
                           .colStart = element->columnStart,
                           .colLen = forColLen};
    AddInstruction(storeBound);
  }

  // Same module-scope intrinsic shadow registration as the generic path,
  // placed after the bound expression compiles: the pre-loop bound read (the
  // 'len' in 'for len : range(len(xs))') must still reach the builtin, while
  // body reads resolve to the element slot.
  if (CurrentCode().type == CodeModule && elemIndex >= 0 && elemIndex < intrinsicSize_) {
    moduleScopeShadowedIntrinsics_.insert(elemIndex);
  }

  // Runtime int guard. The counter loop assumes an int bound: a float bound
  // iterates by numeric compare (looping past the call form's element count),
  // str/bool/void bounds fall into the ordering-false fallback with zero
  // iterations and no diagnostic. The call form rejects every one of those
  // with TypeError, so route a non-int bound through the real range() call
  // and let the loop form fail exactly like range(2.5) does.
  {
    auto &pool = constantPool(CurrentCodeIndex());
    ssize_t tcIdx = FindConstantIndex("int", ConstType_str);
    if (tcIdx == -1) {
      tcIdx = static_cast<ssize_t>(pool.size());
      pool.emplace_back(Constant{.type = ConstType_str, .value = {.str = InternString("int")}});
    }
    AddInstruction({.inst = Inst_LoadLocal,
                    .offset = boundIndex,
                    .lineno = lineno,
                    .colStart = element->columnStart,
                    .colLen = forColLen});
    AddInstruction({.inst = Inst_TypeCheck,
                    .offset = tcIdx,
                    .lineno = lineno,
                    .colStart = element->columnStart,
                    .colLen = forColLen});
    const size_t guardPassIdx = CurrentCode().insts.size();
    AddInstruction(
      {.inst = Inst_JumpTrue, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen});
    // Non-int bound: raise the TypeError through the real call form (this
    // path always throws - range() rejects every non-int argument - and the
    // PopTop only keeps the stack shape sane for unwinders).
    AddInstruction({.inst = Inst_LoadIntrin,
                    .offset = FindGlobalSymbolIndex("range"),
                    .lineno = lineno,
                    .colStart = element->columnStart,
                    .colLen = forColLen});
    AddInstruction({.inst = Inst_LoadLocal,
                    .offset = boundIndex,
                    .lineno = lineno,
                    .colStart = element->columnStart,
                    .colLen = forColLen});
    AddInstruction(
      {.inst = Inst_CallIntrin, .offset = 1, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen});
    AddInstruction(
      {.inst = Inst_PopTop, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen});
    CurrentCode().insts[guardPassIdx].offset = CurrentCode().insts.size();
  }

  // Hidden counter is always int (aligned with the generic path's counter).
  const std::string idxVarName = "__for_idx_" + std::to_string(hiddenSeq) + "_" + elemName;
  ssize_t idxIndex = FindSymbolIndex(idxVarName);
  if (idxIndex == -1) {
    idxIndex = AddSymbol(idxVarName);
  }
  {
    auto &cd = codes_[CurrentCodeIndex()];
    if (static_cast<size_t>(idxIndex) >= cd.varTypes.size()) {
      cd.varTypes.resize(static_cast<size_t>(idxIndex) + 1, End);
    }
    cd.varTypes[static_cast<size_t>(idxIndex)] = ConstType_int;
  }

  // counter = 0
  {
    Constant zeroConst;
    zeroConst.type = ConstType_int;
    zeroConst.value.int_ = 0;
    InstCall loadZero = {.inst = Inst_LoadConst,
                         .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    constantPool(CurrentCodeIndex()).emplace_back(zeroConst);
    AddInstruction(loadZero);
    InstCall storeIdx = {.inst = Inst_StoreLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(storeIdx);
  }

  // Loop head: while counter < bound
  const auto loopStartIndex = CurrentCode().insts.size();
  size_t pendingJumpFalseIndex = 0;
  {
    InstCall loadIdx = {.inst = Inst_LoadLocal,
                        .offset = idxIndex,
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    AddInstruction(loadIdx);
    InstCall loadBound = {.inst = Inst_LoadLocal,
                          .offset = boundIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(loadBound);
    InstCall compare = {.inst = Inst_Compare,
                        .offset = OpId_LessThan,
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    AddInstruction(compare);
    InstCall jumpFalseInst = {
      .inst = Inst_JumpFalse, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(jumpFalseInst);
    pendingJumpFalseIndex = CurrentCode().insts.size() - 1;
  }

  // Element re-store: elem = counter on every iteration, like Inst_ForInAdvance
  // re-stores the element on the generic path. Body writes to the element are
  // overwritten by the next iteration instead of feeding back into the loop.
  {
    InstCall loadIdx2 = {.inst = Inst_LoadLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadIdx2);
    InstCall storeElem = {.inst = Inst_StoreLocal,
                          .offset = elemIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeElem);
    if (elemRouteExtern) {
      // Route the element to the outer binding declared by extern:
      // the loop head loads the hidden element temp and stores it outward, so
      // body reads and writes of the element name operate on the outer
      // variable and the outer keeps the last iterated value after the loop.
      InstCall loadElemRoute = {.inst = Inst_LoadLocal,
                                .offset = elemIndex,
                                .lineno = lineno,
                                .colStart = element->columnStart,
                                .colLen = forColLen};
      AddInstruction(loadElemRoute);
      EmitExternStore(elemName, lineno, element->columnStart, forColLen);
    }
  }

  // Loop body (control-flow bodies do NOT introduce a scope; only the
  // ELEMENT keeps its per-round fresh binding -- the range counter doubles
  // as the element slot). The element's displaced binding is restored
  // manually at loop exit (no block scope pops here).
  pendingBreakJumps_.emplace_back(std::vector<size_t>());
  pendingContinueJumps_.emplace_back(std::vector<size_t>());
  loopTryDepths_.push_back(enclosingTries_.size());
  pendingLoopCodeIndices_.emplace_back(CurrentCodeIndex());
  const size_t capturedBeforeRangeBody = SnapshotCapturedSlots();
  const size_t capturedNamesBeforeRangeBody = SnapshotCapturedNames();
  const size_t poolSizeBeforeRangeBody = symbolPool(CurrentCodeIndex()).size();
  PushActiveLoopElement(elemRouteExtern ? -1 : elemIndex);
  const auto marksBeforeRangeBody = SnapshotMaybeUnassigned();
  const int savedMarkClearLimitRange = markClearDepthLimit_;
  controlFlowBodyDepth_ += 1;
  markClearDepthLimit_ = controlFlowBodyDepth_;
  for (size_t i = 0; i < len; ++i) {
    CallStmtHandler(body[i]);
  }
  markClearDepthLimit_ = savedMarkClearLimitRange;
  controlFlowBodyDepth_ -= 1;
  PopActiveLoopElement();
  RestoreMaybeUnassigned(marksBeforeRangeBody);
  MarkFirstBindingsInPoolRange(poolSizeBeforeRangeBody, symbolPool(CurrentCodeIndex()).size());
  // Back-edge per-round close for the element when a body closure captured
  // it. The continue target is repointed to the close block so the continue
  // path isolates rounds.
  const auto capturedInRangeBody = CapturedSlotsSince(capturedBeforeRangeBody);
  std::vector<ssize_t> rangeCloseSlots;
  if (!elemRouteExtern) {
    bool elemCaptured = false;
    for (ssize_t capturedSlot : capturedInRangeBody) {
      if (capturedSlot == elemIndex) {
        elemCaptured = true;
        break;
      }
    }
    if (!elemCaptured && CapturedNamesSince(capturedNamesBeforeRangeBody).count(elemName) > 0) {
      elemCaptured = true;
    }
    if (elemCaptured) {
      rangeCloseSlots.emplace_back(elemIndex);
    }
  }
  const size_t rangeCloseBlockIndex = CurrentCode().insts.size();
  for (ssize_t slot : rangeCloseSlots) {
    AddInstruction({.inst = Inst_CloseSlotUpvalue,
                    .offset = slot,
                    .lineno = lineno,
                    .colStart = element->columnStart,
                    .colLen = forColLen});
  }
  // Increment block: counter += 1
  {
    InstCall loadIdx3 = {.inst = Inst_LoadLocal,
                         .offset = idxIndex,
                         .lineno = lineno,
                         .colStart = element->columnStart,
                         .colLen = forColLen};
    AddInstruction(loadIdx3);
    Constant oneConst;
    oneConst.type = ConstType_int;
    oneConst.value.int_ = 1;
    InstCall loadOne = {.inst = Inst_LoadConst,
                        .offset = static_cast<ssize_t>(constantPool(CurrentCodeIndex()).size()),
                        .lineno = lineno,
                        .colStart = element->columnStart,
                        .colLen = forColLen};
    constantPool(CurrentCodeIndex()).emplace_back(oneConst);
    AddInstruction(loadOne);
    InstCall incOne = {
      .inst = Inst_BinaryAdd, .offset = 0, .lineno = lineno, .colStart = element->columnStart, .colLen = forColLen};
    AddInstruction(incOne);
    InstCall storeIdx2 = {.inst = Inst_StoreLocal,
                          .offset = idxIndex,
                          .lineno = lineno,
                          .colStart = element->columnStart,
                          .colLen = forColLen};
    AddInstruction(storeIdx2);
  }

  InstCall jumpBack = {.inst = Inst_Jump,
                       .offset = static_cast<ssize_t>(loopStartIndex),
                       .lineno = lineno,
                       .colStart = element->columnStart,
                       .colLen = forColLen};
  AddInstruction(jumpBack);

  // Patch loop exit and break/continue jumps. The element's displaced
  // binding is restored by the caller after this returns.
  const auto loopExitIndex = CurrentCode().insts.size();
  CurrentCode().insts[pendingJumpFalseIndex].offset = loopExitIndex;
  auto &breakJumps = pendingBreakJumps_.back();
  for (size_t jumpIdx : breakJumps) {
    CurrentCode().insts[jumpIdx].offset = loopExitIndex;
  }
  // Patch continue jumps to the close block (per-iteration binding isolation), which falls
  // into the increment block below.
  auto &continueJumps = pendingContinueJumps_.back();
  for (size_t jumpIdx : continueJumps) {
    CurrentCode().insts[jumpIdx].offset = rangeCloseBlockIndex;
  }
  pendingBreakJumps_.pop_back();
  pendingContinueJumps_.pop_back();
  loopTryDepths_.pop_back();
  pendingLoopCodeIndices_.pop_back();

  return true;
}

bool Compiler::CompileBreak(StmtConstPtr stmt) {
  lastStatementTerminated_ = true;
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Break) {
    return false;
  }

  // break must belong to a loop compiled in THIS code object. A nested or
  // anonymous function inside a loop body opens a new code object while the
  // enclosing loop's pending stacks stay alive; letting break through would
  // record the jump against the inner code and have the outer loop patch an
  // arbitrary instruction offset in the outer code object (runtime corruption).
  //
  // Leave only the tries opened inside this loop, innermost first: pop their
  // still-live handlers and inline their finally bodies so the finally runs
  // on this exit path too. Tries that WRAP the loop keep their handlers: the
  // loop exit is still lexically inside them, so their protection must stay
  // armed for the code after the loop.
  if (pendingBreakJumps_.empty() || loopTryDepths_.empty() || pendingLoopCodeIndices_.back() != CurrentCodeIndex()) {
    frontend::RaiseFrontendFatal(parser_->filename(), stmt->lineStart, stmt->columnStart, 1,
                                 "break statement not inside a loop");
  }
  const size_t loopEntryDepth = loopTryDepths_.back();
  // Path-scoped handled-set semantics: see CompileReturn. A break compiled
  // inside a finally copy skips the layers that path already left.
  // Walk by index with a fresh access per use: a finally body may itself
  // contain a try, whose compilation pushes onto enclosingTries_ and can
  // reallocate the vector - a reference held across that call would dangle.
  const bool exitWalkFresh = exitHandledSeqs_.empty();
  for (size_t ti = enclosingTries_.size(); ti-- > loopEntryDepth;) {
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
  // Generate jump to loop exit
  // The actual jump target will be patched by the enclosing loop (while/for)
  // We use a placeholder offset that will be fixed up later
  int breakColLen = stmt->columnEnd - stmt->columnStart;
  if (breakColLen < 1) {
    breakColLen = 1;
  }
  InstCall jumpToExit = {
    .inst = Inst_Jump, .offset = -1, .lineno = stmt->lineStart, .colStart = stmt->columnStart, .colLen = breakColLen};
  AddInstruction(jumpToExit);

  // Track this jump instruction for later patching
  // Store in a pendingBreakJumps_ list that the loop will resolve
  pendingBreakJumps_.back().emplace_back(CurrentCode().insts.size() - 1);

  return true;
}

bool Compiler::CompileContinue(StmtConstPtr stmt) {
  lastStatementTerminated_ = true;
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Continue) {
    return false;
  }

  // Same code-object ownership rule as break: continue inside a nested or
  // anonymous function must not reach the enclosing loop's pending stacks.
  //
  // Leave only the tries opened inside this loop, innermost first: pop their
  // still-live handlers and inline their finally bodies so the finally runs
  // on this exit path too. Tries that WRAP the loop keep their handlers: the
  // loop condition/increment is still lexically inside them, so their
  // protection must stay armed.
  if (pendingContinueJumps_.empty() || loopTryDepths_.empty() || pendingLoopCodeIndices_.back() != CurrentCodeIndex()) {
    frontend::RaiseFrontendFatal(parser_->filename(), stmt->lineStart, stmt->columnStart, 1,
                                 "continue statement not inside a loop");
  }
  const size_t loopEntryDepth = loopTryDepths_.back();
  // Path-scoped handled-set semantics: see CompileReturn.
  const bool exitWalkFresh = exitHandledSeqs_.empty();
  for (size_t ti = enclosingTries_.size(); ti-- > loopEntryDepth;) {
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
  // Generate jump to loop condition/increment
  // The actual jump target will be patched by the enclosing loop (while/for)
  int continueColLen = stmt->columnEnd - stmt->columnStart;
  if (continueColLen < 1) {
    continueColLen = 1;
  }
  InstCall jumpToLoop = {.inst = Inst_Jump,
                         .offset = -1,
                         .lineno = stmt->lineStart,
                         .colStart = stmt->columnStart,
                         .colLen = continueColLen};
  AddInstruction(jumpToLoop);

  // Track this jump instruction for later patching
  pendingContinueJumps_.back().emplace_back(CurrentCode().insts.size() - 1);

  return true;
}

bool Compiler::CompilePass(StmtConstPtr stmt) {
  LOG_D << ToString(stmt);
  // Pass is a no-op statement, no bytecode needed
  return true;
}

}  // namespace compiler
}  // namespace lang
