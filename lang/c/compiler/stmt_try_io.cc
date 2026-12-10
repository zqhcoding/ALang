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

// try/throw/yield and stdin/stdout statement compilation, extracted
// verbatim from compiler.cc.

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

bool Compiler::CompileStdCin(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_StdCin) {
    return false;
  }
  // Handle stdin variable.
  const auto &in = stmt->stmt.StdCin.value;
  if (in->type != ExprType_Name) {
    // `x = >:input` parses the `>:input` piece as a StdCin statement whose
    // "value" is empty (the assignment prefix is dropped downstream): the
    // read happens, the assignment target is silently lost, and x never
    // gets a value. Guide instead of silently dropping the assignment.
    frontend::RaiseFrontendFatal(parser_->filename(), stmt->lineStart, stmt->columnStart, 1,
                                 "'>:' reads into the variable that follows it and is not a value; "
                                 "write 'x = input()' instead of 'x = >:input'");
  }
  const auto &name = *in->expr.Name.identifier;
  const auto lineno = in->lineStart;
  int cinColLen = in->columnEnd - in->columnStart;
  if (cinColLen < 1) {
    cinColLen = 1;
  }
  const auto index = FindSymbolIndex(name);
  InstCall stdcin = {.inst = Inst_StdCin,
                     .offset = (index == -1 ? static_cast<ssize_t>(symbolPool(CurrentCodeIndex()).size()) : index),
                     .lineno = lineno,
                     .colStart = in->columnStart,
                     .colLen = cinColLen};
  if (index == -1) {  // Not used before.
    RegisterBlockOwned(AddSymbol(name));
  }
  // StdCin stores the read line into this slot: a real local binding even
  // when the pool entry pre-existed as an attribute name string.
  CurrentCode().localDeclNames.insert(name);
  NoteModuleFuncRebind(name);
  AddInstruction(stdcin);
  return true;
}

bool Compiler::CompileStdCout(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_StdCout) {
    return false;
  }
  // Handle stdout value.
  const auto &stdoutVal = stmt->stmt.StdCout.value;
  CallExprHandler(stdoutVal);
  // Make stdout instruction.
  const auto lineno = stdoutVal->lineStart;
  int coutColLen = stdoutVal->columnEnd - stdoutVal->columnStart;
  if (coutColLen < 1) {
    coutColLen = 1;
  }
  InstCall stdcout = {
    .inst = Inst_StdCout, .offset = 0, .lineno = lineno, .colStart = stdoutVal->columnStart, .colLen = coutColLen};
  AddInstruction(stdcout);
  return true;
}

bool Compiler::CompileTry(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Try) {
    return false;
  }
  const auto &tryStmt = stmt->stmt.Try;
  const auto tryLineno = stmt->lineStart;
  int tryColLen = stmt->columnEnd - stmt->columnStart;
  if (tryColLen < 1) {
    tryColLen = 1;
  }
  const size_t catchCount = tryStmt.catchCount;
  const bool hasFinally = (tryStmt.finallyLen > 0);
  // Total number of exception handlers pushed onto the VM stack: one per catch
  // clause plus one for the finally handler (if any). tryDepth_ must track this
  // exact count so return/break/continue emit enough Inst_TryExit to avoid
  // leaking handlers (which would otherwise corrupt later exception routing).
  const size_t handlerCount = catchCount + (hasFinally ? 1 : 0);

  // Track this try for return/break/continue exits (see EnclosingTry).
  enclosingTries_.push_back(EnclosingTry{.tryStmt = stmt,
                                         .handlerCount = handlerCount,
                                         .activeHandlers = handlerCount,
                                         .hasFinally = hasFinally,
                                         .seq = trySeqCounter_++});

  // Compute catch variable symbol indices upfront: the TryEnter encoding
  // stores the caught exception straight into the slot, so the index must
  // exist before any handler is armed. Each clause owns a FRESH binding
  // (a same-name outer binding is shadowed and restored when the clause
  // scope pops). The name-map entry is withheld until the clause starts so
  // the try body cannot resolve the variable.
  std::vector<ssize_t> catchVarIndices(catchCount, -1);
  std::vector<ssize_t> catchVarReplaced(catchCount, -1);
  for (size_t i = 0; i < catchCount; ++i) {
    if (tryStmt.catchVars[i] != nullptr) {
      const auto &varName = *tryStmt.catchVars[i]->expr.Name.identifier;
      const ssize_t replacedIdx = FindSymbolIndex(varName);
      const ssize_t symIdx = AddSymbolForceNew(varName);
      if (!UseDictAccess()) {
        symbolIndexMap(CurrentCodeIndex()).erase(varName);
      }
      // The catch clause stores the exception into this slot: a real local,
      // even when the pool entry pre-existed as an attribute name string.
      CurrentCode().localDeclNames.insert(varName);
      NoteModuleFuncRebind(varName);
      catchVarIndices[i] = symIdx;
      catchVarReplaced[i] = replacedIdx;
    }
  }

  // --- Push exception handlers (outermost first) ---
  //   finally handler (if hasFinally) -> outermost (last resort)
  //   catch_N -> middle
  //   ...
  //   catch_0 (innermost) -> innermost = first tried

  std::vector<ssize_t> catchEnterIndices(catchCount, -1);
  ssize_t finallyEnterIndex = -1;
  if (hasFinally) {
    InstCall fe = {
      .inst = Inst_TryEnter, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen};
    finallyEnterIndex = CurrentCode().insts.size();
    AddInstruction(fe);
  }
  for (size_t i = catchCount; i > 0; --i) {
    size_t ci = i - 1;
    InstCall ce = {
      .inst = Inst_TryEnter, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen};
    catchEnterIndices[ci] = CurrentCode().insts.size();
    AddInstruction(ce);
  }

  // --- Compile try body ---
  // Save/restore style instead of +/-: a return inside the body consumes the
  // live-handler count (via the enclosingTries_ exit loop), and the restore
  // must not depend on the body leaving tryDepth_ untouched.
  // The try body is a block scope: names it creates die when the body ends
  // normally (clears inline on the normal path only - an exception path
  // skips them, and the frame exit releases the slots).
  // Maybe-unassigned bookkeeping: each path through the try statement (the
  // try body completing, each catch body completing) has its own view of
  // which bare-declared names got assigned. Every catch compiles from the
  // pre-try baseline, so the diffs are independent; the flags that survive
  // the statement are the intersection over the paths that reach the join.
  const auto marksBeforeTry = SnapshotMaybeUnassigned();
  const size_t savedTryDepthAtBody = tryDepth_;
  tryDepth_ = savedTryDepthAtBody + handlerCount;
  PushBlockScope();
  const size_t capturedBeforeTryBody = SnapshotCapturedSlots();
  for (size_t i = 0; i < tryStmt.tryLen; ++i) {
    CallStmtHandler(tryStmt.tryBody[i]);
  }
  PopBlockScopeWithClear(capturedBeforeTryBody, tryLineno, stmt->columnStart, false);
  tryDepth_ = savedTryDepthAtBody;
  const bool tryBodyTerminated = lastStatementTerminated_;
  const auto afterTryBody = SnapshotMaybeUnassigned();

  // --- Normal path: pop all catch handlers + finally handler, inline finally, jump past ---
  for (size_t i = 0; i < handlerCount; ++i) {
    AddInstruction(
      {.inst = Inst_TryExit, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
  }
  if (hasFinally) {
    // Handlers are popped above; while the copy compiles, a return/break
    // inside it must not re-inline this try's finally (it IS the finally).
    // The finally body is its own block scope.
    enclosingTries_.back().activeHandlers = 0;
    PushBlockScope();
    const size_t capturedBeforeFinally = SnapshotCapturedSlots();
    for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
      ++finallyBodyDepth_;
      CallStmtHandler(tryStmt.finallyBody[i]);
      --finallyBodyDepth_;
    }
    PopBlockScopeWithClear(capturedBeforeFinally, tryLineno, stmt->columnStart, false);
  }
  size_t jumpPastAllIdx = CurrentCode().insts.size();
  AddInstruction(
    {.inst = Inst_Jump, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});

  // --- Catch landing pads (innermost first) ---
  std::vector<size_t> catchEndJumps;
  std::vector<bool> catchTerminated(catchCount, false);
  std::vector<std::unordered_set<std::string>> afterCatch(catchCount);

  // Every catch compiles from the pre-try baseline: a name the try body
  // assigned may have thrown BEFORE that assignment, so a catch body cannot
  // rely on it (conservative).
  RestoreMaybeUnassigned(marksBeforeTry);

  for (size_t ci = 0; ci < catchCount; ++ci) {
    size_t catchPc = CurrentCode().insts.size();
    CurrentCode().insts[catchEnterIndices[ci]].offset =
      (static_cast<ssize_t>(catchPc) << 32) | (catchVarIndices[ci] & 0xFFFFFFFFLL);

    bool hasTypeName = (tryStmt.catchTypeNames[ci] != nullptr);
    bool hasVar = (catchVarIndices[ci] != -1);
    ssize_t typeCheckJfIdx = -1;

    // Type check: if type doesn't match, jump to re-throw (emitted after this clause)
    if (hasTypeName) {
      AddInstruction(
        {.inst = Inst_DupTop, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
      auto &pool = constantPool(CurrentCodeIndex());
      ssize_t tcIdx = FindConstantIndex(*tryStmt.catchTypeNames[ci]->expr.Name.identifier, ConstType_str);
      if (tcIdx == -1) {
        tcIdx = static_cast<ssize_t>(pool.size());
        pool.emplace_back(Constant{.type = ConstType_str,
                                   .value = {.str = InternString(*tryStmt.catchTypeNames[ci]->expr.Name.identifier)}});
      }
      AddInstruction({.inst = Inst_TypeCheck,
                      .offset = tcIdx,
                      .lineno = tryLineno,
                      .colStart = stmt->columnStart,
                      .colLen = tryColLen});
      typeCheckJfIdx = static_cast<ssize_t>(CurrentCode().insts.size());
      AddInstruction(
        {.inst = Inst_JumpFalse, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
    }

    if (hasVar) {
      AddInstruction({.inst = Inst_StoreLocal,
                      .offset = catchVarIndices[ci],
                      .lineno = tryLineno,
                      .colStart = stmt->columnStart,
                      .colLen = tryColLen});
    }

    // The catch body is a block scope owning the catch variable: the name
    // binds here (it was withheld during the try body) and dies when the
    // clause ends, restoring the binding it displaced.
    PushBlockScope();
    if (hasVar) {
      const auto &clauseVarName = *tryStmt.catchVars[ci]->expr.Name.identifier;
      BindSymbolName(clauseVarName, catchVarIndices[ci]);
      RegisterBlockOwned(catchVarIndices[ci], catchVarReplaced[ci]);
    }
    const size_t capturedBeforeCatchBody = SnapshotCapturedSlots();

    // Handler bookkeeping for the catch path: once the type check passed and
    // the exception was stored, the sibling catch clauses must not see any
    // exception thrown by THIS catch body - an exception raised in the body
    // leaves the whole try statement (the finally handler, still armed, runs
    // its landing pad and the exception propagates past the siblings). Pop
    // the sibling handlers here, at catch-body entry, after the rethrow
    // branch (the JumpFalse target above still reaches its Throw with the
    // siblings armed, so the next clause gets its chance first).
    // With the siblings popped, return/break/continue inside the catch body
    // only need to pop the finally handler (tracked in activeHandlers).
    for (size_t p = 0; p < catchCount - 1 - ci; ++p) {
      AddInstruction(
        {.inst = Inst_TryExit, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
    }
    enclosingTries_.back().activeHandlers = hasFinally ? 1 : 0;
    const size_t savedTryDepthAtCatch = tryDepth_;
    tryDepth_ = savedTryDepthAtCatch + (hasFinally ? 1 : 0);
    for (size_t i = 0; i < tryStmt.catchBodyLens[ci]; ++i) {
      CallStmtHandler(tryStmt.catchBodies[ci][i]);
    }
    PopBlockScopeWithClear(capturedBeforeCatchBody, tryLineno, stmt->columnStart, false);
    catchTerminated[ci] = lastStatementTerminated_;
    afterCatch[ci] = SnapshotMaybeUnassigned();
    // The next catch compiles from the same baseline again.
    RestoreMaybeUnassigned(marksBeforeTry);

    // Inline finally (catch path, normal completion of the catch body): the
    // finally handler is the only one of this try still armed - pop it before
    // the copy so the copy runs with nothing of this try armed. A throw from
    // inside the copy then propagates without re-entering this try's finally
    // landing pad (no double execution), and an exit statement inside the
    // copy pops only the outer tries' handlers.
    if (hasFinally) {
      AddInstruction(
        {.inst = Inst_TryExit, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
      enclosingTries_.back().activeHandlers = 0;
      PushBlockScope();
      const size_t capturedBeforeCatchFinally = SnapshotCapturedSlots();
      for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
        ++finallyBodyDepth_;
        CallStmtHandler(tryStmt.finallyBody[i]);
        --finallyBodyDepth_;
      }
      PopBlockScopeWithClear(capturedBeforeCatchFinally, tryLineno, stmt->columnStart, false);
    }
    tryDepth_ = savedTryDepthAtCatch;

    // All of this try's handlers were popped on this path (siblings at catch
    // entry, the finally before its inline copy): nothing left to pop.
    catchEndJumps.push_back(CurrentCode().insts.size());
    AddInstruction(
      {.inst = Inst_Jump, .offset = 0, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});

    // Type-check failure re-throw: patch JumpFalse to here
    if (hasTypeName && typeCheckJfIdx != -1) {
      CurrentCode().insts[typeCheckJfIdx].offset = CurrentCode().insts.size();
      AddInstruction(
        {.inst = Inst_Throw, .offset = -1, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
    }
  }

  // Flags surviving the try statement: the intersection of the mark sets
  // over the paths that reach the join (the try body completing, each
  // non-terminating catch completing). A body that ends in return/throw/
  // break/continue never reaches the join and is exempt. With no live path
  // the join is unreachable and nothing stays marked.
  {
    std::vector<const std::unordered_set<std::string> *> liveAfter;
    if (!tryBodyTerminated) {
      liveAfter.push_back(&afterTryBody);
    }
    for (size_t ci = 0; ci < catchCount; ++ci) {
      if (!catchTerminated[ci]) {
        liveAfter.push_back(&afterCatch[ci]);
      }
    }
    if (liveAfter.empty()) {
      RestoreMaybeUnassigned({});
    } else {
      // A name stays maybe-unassigned after the try when ANY live path left
      // it unassigned (the unassigned path may reach the join): the union of
      // the paths' still-flagged sets, restricted to the pre-try marks.
      // Names every live path assigned drop out of the flag set entirely.
      auto join = std::unordered_set<std::string>{};
      for (const auto &name : marksBeforeTry) {
        for (const auto *after : liveAfter) {
          if (after->count(name) > 0) {
            join.insert(name);
            break;
          }
        }
      }
      RestoreMaybeUnassigned(join);
    }
  }

  // --- Finally handler (for uncaught/re-thrown exceptions) ---
  if (hasFinally) {
    size_t finallyPc = CurrentCode().insts.size();
    CurrentCode().insts[finallyEnterIndex].offset =
      (static_cast<ssize_t>(finallyPc) << 32) | (static_cast<ssize_t>(-2) & 0xFFFFFFFFLL);
    // The VM's exception routing has already popped this try's handlers by
    // the time control reaches the landing pad; a return inside the finally
    // body must not re-inline it (documented: return inside finally swallows
    // the active exception).
    enclosingTries_.back().activeHandlers = 0;
    PushBlockScope();
    const size_t capturedBeforeLandingFinally = SnapshotCapturedSlots();
    for (size_t i = 0; i < tryStmt.finallyLen; ++i) {
      ++finallyBodyDepth_;
      CallStmtHandler(tryStmt.finallyBody[i]);
      --finallyBodyDepth_;
    }
    PopBlockScopeWithClear(capturedBeforeLandingFinally, tryLineno, stmt->columnStart, false);
    AddInstruction(
      {.inst = Inst_Throw, .offset = -1, .lineno = tryLineno, .colStart = stmt->columnStart, .colLen = tryColLen});
  }

  enclosingTries_.pop_back();

  // Patch all jumps (normal path + catch body ends) to after the try/catch construct
  ssize_t afterTarget = CurrentCode().insts.size();
  CurrentCode().insts[jumpPastAllIdx].offset = afterTarget;
  for (size_t i = 0; i < catchEndJumps.size(); ++i) {
    CurrentCode().insts[catchEndJumps[i]].offset = afterTarget;
  }

  return true;
}
bool Compiler::CompileThrow(StmtConstPtr stmt) {
  lastStatementTerminated_ = true;
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Throw) {
    return false;
  }
  const auto &throwStmt = stmt->stmt.Throw;
  const auto lineno = stmt->lineStart;
  int throwColLen = stmt->columnEnd - stmt->columnStart;
  if (throwColLen < 1) {
    throwColLen = 1;
  }

  if (throwStmt.value != nullptr) {
    CallExprHandler(throwStmt.value);
    AddInstruction(
      {.inst = Inst_Throw, .offset = 0, .lineno = lineno, .colStart = stmt->columnStart, .colLen = throwColLen});
  } else {
    // Re-throw: no value on stack
    AddInstruction(
      {.inst = Inst_Throw, .offset = -1, .lineno = lineno, .colStart = stmt->columnStart, .colLen = throwColLen});
  }
  return true;
}

bool Compiler::CompileYield(StmtConstPtr stmt) {
  CHECK_IF_NULL(stmt);
  LOG_D << ToString(stmt);
  if (stmt->type != StmtType_Yield) {
    return false;
  }
  int yieldColLen = stmt->columnEnd - stmt->columnStart;
  if (yieldColLen < 1) {
    yieldColLen = 1;
  }
  // Semantic split: 'yield expr' (value present) makes the enclosing function
  // a generator - the emitted Inst_Yield carries offset=1 so the VM consumes
  // the value on the stack top as the yielded result. Bare 'yield' stays the
  // cooperative coroutine yield (offset=0, no stack effect).
  const bool hasValue = stmt->stmt.Yield.value != nullptr;
  if (hasValue) {
    CallExprHandler(stmt->stmt.Yield.value);
    CurrentCode().isGenerator = true;
  }
  AddInstruction({.inst = Inst_Yield,
                  .offset = hasValue ? 1 : 0,
                  .lineno = stmt->lineStart,
                  .colStart = stmt->columnStart,
                  .colLen = yieldColLen});
  return true;
}

// Collect names bound by module-level statements into moduleTopLevelNames_.
// Walks nested control-flow bodies (a module-level if/for assignment still
// creates a module global) but never descends into function/class/graph
// bodies, where bindings are locals/attributes rather than module globals.

}  // namespace compiler
}  // namespace lang
