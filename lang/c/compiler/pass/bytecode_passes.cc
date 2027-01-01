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

#include "compiler/pass/bytecode_passes.h"

namespace lang {
namespace compiler {
namespace pass {

using namespace compiler;

static bool IsBinaryArithmeticInst(Inst inst) {
  return inst == Inst_BinaryAdd || inst == Inst_BinarySub || inst == Inst_BinaryMul || inst == Inst_BinaryDiv;
}

static Inst BinaryConstInstFor(Inst inst) {
  switch (inst) {
    case Inst_BinaryAdd:
      return Inst_BinaryAddConst;
    case Inst_BinarySub:
      return Inst_BinarySubConst;
    case Inst_BinaryMul:
      return Inst_BinaryMulConst;
    case Inst_BinaryDiv:
      return Inst_BinaryDivConst;
    default:
      return Inst_End;
  }
}

static ssize_t RemapTarget(ssize_t target, const std::vector<size_t> &boundaryMap) {
  if (target < 0) {
    return target;
  }
  const auto index = static_cast<size_t>(target);
  if (index >= boundaryMap.size()) {
    return target;
  }
  return static_cast<ssize_t>(boundaryMap[index]);
}

static void MarkConsumedBoundaries(std::vector<size_t> *boundaryMap, size_t start, size_t consumed, size_t newStart,
                                   size_t newEnd) {
  for (size_t j = 0; j < consumed; ++j) {
    (*boundaryMap)[start + j] = newStart;
  }
  (*boundaryMap)[start + consumed] = newEnd;
}

static void RemapInstructionTargets(std::vector<InstCall> *insts, const std::vector<size_t> &boundaryMap) {
  if (insts == nullptr) {
    return;
  }
  for (auto &inst : *insts) {
    switch (inst.inst) {
      case Inst_Jump:
      case Inst_JumpTrue:
      case Inst_JumpFalse: {
        inst.offset = RemapTarget(inst.offset, boundaryMap);
        break;
      }
      case Inst_ForInAdvance: {
        // offset is the loop-exit instruction index (jump target).
        inst.offset = RemapTarget(inst.offset, boundaryMap);
        break;
      }
      case Inst_CompareJumpTrue:
      case Inst_CompareJumpFalse: {
        const auto packed = static_cast<uint64_t>(inst.offset);
        const auto compareOp = static_cast<ssize_t>(packed >> 32);
        const auto target = static_cast<ssize_t>(packed & 0xFFFFFFFFULL);
        inst.offset = (compareOp << 32) | RemapTarget(target, boundaryMap);
        break;
      }
      case Inst_CompareLocalConstJumpFalse:
      case Inst_CompareLocalLocalJumpFalse: {
        const auto packed = static_cast<uint64_t>(inst.offset);
        const auto prefix = static_cast<ssize_t>(packed & ~0xFFFFFFULL);
        const auto target = static_cast<ssize_t>(packed & 0xFFFFFFULL);
        inst.offset = prefix | RemapTarget(target, boundaryMap);
        break;
      }
      case Inst_TryEnter: {
        const auto packed = static_cast<uint64_t>(inst.offset);
        const auto catchPc = static_cast<ssize_t>(packed >> 32);
        const auto catchVarIndex = static_cast<ssize_t>(packed & 0xFFFFFFFFULL);
        inst.offset = (RemapTarget(catchPc, boundaryMap) << 32) | catchVarIndex;
        break;
      }
      default:
        break;
    }
  }
}

// Branch-target bitmap over the instruction stream: one entry per instruction
// index plus one past-the-end slot. A set bit means some control-flow
// instruction can transfer execution to that index.
//
// Fusion passes consume instruction windows and replace them with one fused
// instruction whose runtime behavior assumes the window always executes as a
// straight-line unit. When control can ENTER the window at a consumed index
// (a branch target inside the window), that assumption breaks: the arrival
// stack shape differs from the one the fused instruction expects. The
// ternary-join family is the proven shape: `36 - (c ? 2 : 3)` compiles to
// `LoadConst 36; LoadLocal c; JumpFalse L; LoadConst 2; Jump E; L: LoadConst 3;
// E: BinarySub`, and fusing `LoadConst 3 + BinarySub` makes the true-branch
// arrival (at E, with 2 on top) compute `2 - 3` instead of `36 - 2` while
// leaving the left operand stranded on the stack.
//
// A consumed index only needs a guard when the fused form is NOT re-entrant
// equivalent at that index. Re-entry at a window's START is usually equivalent
// (the fused instruction recomputes the whole window's effect); re-entry at
// later indices usually is not. Each guarded pass below documents which of
// its consumed indices it checks and why.
//
// Inst_TryEnter's catch handler entry (high 32 bits of the packed offset) is a
// branch target too: exception dispatch lands there directly.
static std::vector<char> CollectBranchTargets(const std::vector<InstCall> &insts) {
  std::vector<char> targets(insts.size() + 1, 0);
  auto mark = [&](ssize_t target) {
    if (target >= 0 && static_cast<size_t>(target) <= insts.size()) {
      targets[static_cast<size_t>(target)] = 1;
    }
  };
  for (const auto &inst : insts) {
    switch (inst.inst) {
      case Inst_Jump:
      case Inst_JumpTrue:
      case Inst_JumpFalse:
      case Inst_ForInAdvance: {
        mark(inst.offset);
        break;
      }
      case Inst_CompareJumpTrue:
      case Inst_CompareJumpFalse: {
        mark(static_cast<ssize_t>(static_cast<uint64_t>(inst.offset) & 0xFFFFFFFFULL));
        break;
      }
      case Inst_CompareLocalConstJumpFalse:
      case Inst_CompareLocalLocalJumpFalse: {
        mark(static_cast<ssize_t>(static_cast<uint64_t>(inst.offset) & 0xFFFFFFULL));
        break;
      }
      case Inst_TryEnter: {
        mark(static_cast<ssize_t>(static_cast<uint64_t>(inst.offset) >> 32));
        break;
      }
      default:
        break;
    }
  }
  return targets;
}

// IncLocalFusionPass
//
// Matches:  LoadLocal(a) + LoadConst(c) + BinaryAdd + StoreLocal(a)
// Generates: IncLocal | IncLocalInt | IncLocalFloat
//   - IncLocalInt     if varType[a]==int  && const[c]==int
//   - IncLocalFloat   if varType[a]==float && const[c]==(float|int)
//   - IncLocal        otherwise (fallback, type-generic)
// Offset: (a << 16) | c
// Effect: Eliminates 2 stack ops (push local, push const) + 1 BinaryAdd + 1
// StoreLocal -> single in-place increment. IncLocalInt/Float are inlined via
// do_hot fast path in RunCoroSlice (no function-call dispatch).
//
// Branch-target discipline: the non-start consumed indices (i+1..i+3) are
// guarded. The window start stays unguarded on purpose: a loop back-edge
// re-enters exactly at the LoadLocal, and the fused in-place increment is
// re-entrant equivalent there (local[a] += const either way). Re-entry at the
// LoadConst/BinaryAdd/StoreLocal would either have been stack-misaligned in
// the original stream or would re-run a suffix with different semantics.
PassResult IncLocalFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();
    if (i + 3 < insts.size() && insts[i].inst == Inst_LoadLocal && insts[i + 1].inst == Inst_LoadConst &&
        insts[i + 2].inst == Inst_BinaryAdd && insts[i + 3].inst == Inst_StoreLocal &&
        insts[i].offset == insts[i + 3].offset && insts[i].offset <= 0xFFFF && insts[i + 1].offset <= 0xFFFF &&
        !branchTargets[i + 1] && !branchTargets[i + 2] && !branchTargets[i + 3]) {
      const auto localIndex = insts[i].offset;
      const auto constIndex = insts[i + 1].offset;
      Inst fusedInst = Inst_IncLocal;
      if (localIndex >= 0 && constIndex >= 0 && static_cast<size_t>(localIndex) < code->varTypes.size() &&
          static_cast<size_t>(constIndex) < code->constants.size()) {
        const auto varType = code->varTypes[localIndex];
        const auto constType = code->constants[constIndex].type;
        if (varType == ConstType_int && constType == ConstType_int) {
          fusedInst = Inst_IncLocalInt;
        } else if (varType == ConstType_float && (constType == ConstType_float || constType == ConstType_int)) {
          fusedInst = Inst_IncLocalFloat;
        }
      }
      rewritten.emplace_back(InstCall{.inst = fusedInst,
                                      .offset = (localIndex << 16) | constIndex,
                                      .lineno = insts[i + 3].lineno,
                                      .colStart = insts[i + 3].colStart,
                                      .colLen = insts[i + 3].colLen});
      MarkConsumedBoundaries(&boundaryMap, i, 4, newStart, rewritten.size());
      i += 4;
      changed = true;
      continue;
    }
    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }
  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// BinaryConstFusionPass
//
// Matches:  LoadConst(c) + Binary{Add,Sub,Mul,Div}
// Generates: BinaryAddConst | BinarySubConst | BinaryMulConst | BinaryDivConst
// Offset: c (const pool index)
// Effect: Fuses const-load + binary-op into single instruction that reads
// const from pool and operates on stack-top. Must run AFTER IncLocalFusion
// and ArithAugLocalFusion so those 4-inst patterns (which include LoadConst)
// get priority.
//
// Branch-target discipline: only the binary-op index (i+1) is guarded, and
// that guard is the ternary-join miscompile fix. Re-entry at the window start
// (the LoadConst) is re-entrant equivalent: the original pair pushes the const
// then pops two and pushes `below OP const`; the fused instruction pops the
// arrived-at top and pushes `top OP const` - identical results. Re-entry at
// the binary-op index is NOT: the original pops `below OP arrived-at-top`,
// while the fused form computes `arrived-at-top OP const` and strands the left
// operand on the stack. `36 - (c ? 2 : 3)` is the proven shape (the true
// branch's Jump targets the BinarySub).
PassResult BinaryConstFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();
    if (i + 1 < insts.size() && insts[i].inst == Inst_LoadConst && IsBinaryArithmeticInst(insts[i + 1].inst) &&
        !branchTargets[i + 1]) {
      auto fused = insts[i + 1];
      fused.inst = BinaryConstInstFor(insts[i + 1].inst);
      fused.offset = insts[i].offset;
      rewritten.emplace_back(fused);
      MarkConsumedBoundaries(&boundaryMap, i, 2, newStart, rewritten.size());
      i += 2;
      changed = true;
      continue;
    }
    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }
  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// CompareJumpFusionPass
//
// Pattern 1 (priority): LoadLocal(a) + LoadConst(c) + Compare(op) + JumpFalse(target)
//   Generates: CompareLocalConstJumpFalse
//   Offset: (op<<56)|(a<<40)|(c<<24)|target
//
// Pattern 2 (fallback): Compare(op) + JumpFalse|JumpTrue(target)
//   Generates: CompareJumpFalse | CompareJumpTrue
//   Offset: (op<<32)|target
//
// Effect: Eliminates the intermediate bool Slot push/pop between Compare and
// Jump. Pattern 1 must be checked before Pattern 2 so the 4-inst local-const
// form gets priority. Must run AFTER CompareLocalLocalFusionPass so that
// LoadLocal+LoadLocal+Compare+JumpFalse is fused to the more specific
// CompareLocalLocalJumpFalse first.
//
// Branch-target discipline: Pattern 1 guards the non-start consumed indices
// (i+1..i+3), matching the 4-inst arithmetic windows - a re-entry into the
// middle of the window would either have been stack-misaligned in the original
// stream (LoadConst) or re-run a suffix the fused form recomputes anyway.
// The window start stays unguarded: loop conditions re-evaluate exactly there.
// Pattern 2 (Compare + Jump) needs no guard: the fused form re-computes the
// pure compare before jumping, which is equivalent at both consumed indices.
PassResult CompareJumpFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();
    if (i + 3 < insts.size() && insts[i].inst == Inst_LoadLocal && insts[i + 1].inst == Inst_LoadConst &&
        insts[i + 2].inst == Inst_Compare && insts[i + 3].inst == Inst_JumpFalse && insts[i].offset <= 0xFFFF &&
        insts[i + 1].offset <= 0xFFFF && insts[i + 3].offset <= 0xFFFFFF && !branchTargets[i + 1] &&
        !branchTargets[i + 2] && !branchTargets[i + 3]) {
      auto fused = insts[i + 3];
      fused.inst = Inst_CompareLocalConstJumpFalse;
      fused.offset =
        (insts[i + 2].offset << 56) | (insts[i].offset << 40) | (insts[i + 1].offset << 24) | insts[i + 3].offset;
      rewritten.emplace_back(fused);
      MarkConsumedBoundaries(&boundaryMap, i, 4, newStart, rewritten.size());
      i += 4;
      changed = true;
      continue;
    }
    if (i + 1 < insts.size() && insts[i].inst == Inst_Compare &&
        (insts[i + 1].inst == Inst_JumpFalse || insts[i + 1].inst == Inst_JumpTrue)) {
      auto fused = insts[i + 1];
      fused.inst = insts[i + 1].inst == Inst_JumpFalse ? Inst_CompareJumpFalse : Inst_CompareJumpTrue;
      fused.offset = (insts[i].offset << 32) | insts[i + 1].offset;
      rewritten.emplace_back(fused);
      MarkConsumedBoundaries(&boundaryMap, i, 2, newStart, rewritten.size());
      i += 2;
      changed = true;
      continue;
    }
    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }
  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// ReturnFusionPass
//
// Pattern 1: LoadLocal(a) + ReturnVal
//   Generates: LoadLocalReturn
//   Offset: a (local var index)
//
// Pattern 2: BinaryAdd + ReturnVal
//   Generates: BinaryAddReturn
//   Offset: 0
//
// Effect: Fuses the value-producing instruction with return, eliminating one
// dispatch cycle. LoadLocalReturn is inlined via do_hot fast path.
//
// Branch-target discipline: the ReturnVal (window end, index i+1) is guarded.
// The window start stays unguarded: a jump landing on the LoadLocal/BinaryAdd
// re-executes the value production either way. Re-entry at the ReturnVal with
// the fusion applied would rerun the value production instead of returning the
// arrived-at value - e.g. the end-of-true-branch Jump of a ternary in return
// position would fall into the false branch's load.
PassResult ReturnFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();
    if (i + 1 < insts.size() && insts[i + 1].inst == Inst_ReturnVal && insts[i + 1].offset == 0 &&
        !branchTargets[i + 1]) {
      if (insts[i].inst == Inst_LoadLocal) {
        auto fused = insts[i + 1];
        fused.inst = Inst_LoadLocalReturn;
        fused.offset = insts[i].offset;
        fused.lineno = insts[i].lineno;
        fused.colStart = insts[i].colStart;
        fused.colLen = insts[i].colLen;
        rewritten.emplace_back(fused);
        MarkConsumedBoundaries(&boundaryMap, i, 2, newStart, rewritten.size());
        i += 2;
        changed = true;
        continue;
      }
      if (insts[i].inst == Inst_BinaryAdd) {
        auto fused = insts[i + 1];
        fused.inst = Inst_BinaryAddReturn;
        rewritten.emplace_back(fused);
        MarkConsumedBoundaries(&boundaryMap, i, 2, newStart, rewritten.size());
        i += 2;
        changed = true;
        continue;
      }
    }
    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }
  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

}  // namespace pass
}  // namespace compiler
}  // namespace lang

namespace lang {
namespace compiler {
namespace pass {

// ArithLocalFusionPass
//
// Matches:  LoadLocal(a) + LoadLocal(b) + Binary{Add,Sub,Mul,Div} + StoreLocal(a)
//   Constraint: a == StoreLocal target (self-update: a = a OP b)
// Generates: ArithAddLocal | ArithSubLocal | ArithMulLocal | ArithDivLocal
// Offset: (a << 16) | b
// Effect: Eliminates 2 LoadLocal pushes + 1 Binary + 1 StoreLocal -> single
// in-place arithmetic. ArithAddLocal is inlined via do_hot fast path.
// Note: Type-generic (works for int and float). Type-specialized variants
// (IncLocalInt, DecLocalInt, etc.) are handled by IncLocalFusionPass and
// ArithAugLocalFusionPass for the const-operand case.
//
// Branch-target discipline: same as IncLocalFusionPass - the non-start
// consumed indices (i+1..i+3) are guarded, the window start stays open for
// loop back-edges (re-entry at the LoadLocal recomputes `a = a OP b` either
// way).
PassResult ArithLocalFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();
    // Pattern: LoadLocal a + LoadLocal b + Binary{Add,Sub,Mul,Div} + StoreLocal a
    if (i + 3 < insts.size() && insts[i].inst == Inst_LoadLocal && insts[i + 1].inst == Inst_LoadLocal &&
        IsBinaryArithmeticInst(insts[i + 2].inst) && insts[i + 3].inst == Inst_StoreLocal &&
        insts[i].offset == insts[i + 3].offset && insts[i].offset <= 0xFFFF && insts[i + 1].offset <= 0xFFFF &&
        !branchTargets[i + 1] && !branchTargets[i + 2] && !branchTargets[i + 3]) {
      Inst fusedInst;
      switch (insts[i + 2].inst) {
        case Inst_BinaryAdd:
          fusedInst = Inst_ArithAddLocal;
          break;
        case Inst_BinarySub:
          fusedInst = Inst_ArithSubLocal;
          break;
        case Inst_BinaryMul:
          fusedInst = Inst_ArithMulLocal;
          break;
        case Inst_BinaryDiv:
          fusedInst = Inst_ArithDivLocal;
          break;
        default:
          fusedInst = Inst_End;
          break;
      }
      rewritten.emplace_back(InstCall{.inst = fusedInst,
                                      .offset = (insts[i].offset << 16) | insts[i + 1].offset,
                                      .lineno = insts[i + 3].lineno,
                                      .colStart = insts[i + 3].colStart,
                                      .colLen = insts[i + 3].colLen});
      MarkConsumedBoundaries(&boundaryMap, i, 4, newStart, rewritten.size());
      i += 4;
      changed = true;
      continue;
    }
    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }
  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// ArithAugLocalFusionPass
//
// Matches:  LoadLocal(a) + LoadConst(c) + Binary{Sub,Mul,Div} + StoreLocal(a)
//   Constraint: a == StoreLocal target; BinaryAdd excluded (handled by
//   IncLocalFusionPass).
// Generates:
//   - DecLocalInt / DecLocalFloat   for BinarySub  (a = a - c)
//   - MulLocalInt / MulLocalFloat   for BinaryMul  (a = a * c)
//   - DivLocalInt / DivLocalFloat   for BinaryDiv  (a = a / c)
//   Int variant chosen when varType[a]==int && const[c]==int.
// Offset: (a << 16) | c
// Effect: Type-specialized self-update with const operand. Must run BEFORE
// BinaryConstFusionPass, which would otherwise consume LoadConst+Binary{Sub,
// Mul,Div} and destroy the 4-inst pattern.
//
// Branch-target discipline: same as IncLocalFusionPass - non-start consumed
// indices (i+1..i+3) guarded, window start open for loop back-edges.
PassResult ArithAugLocalFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();
    // Pattern: LoadLocal a + LoadConst c + Binary{Sub,Mul,Div} + StoreLocal a
    if (i + 3 < insts.size() && insts[i].inst == Inst_LoadLocal && insts[i + 1].inst == Inst_LoadConst &&
        IsBinaryArithmeticInst(insts[i + 2].inst) && insts[i + 2].inst != Inst_BinaryAdd &&
        insts[i + 3].inst == Inst_StoreLocal && insts[i].offset == insts[i + 3].offset && insts[i].offset <= 0xFFFF &&
        insts[i + 1].offset <= 0xFFFF && !branchTargets[i + 1] && !branchTargets[i + 2] && !branchTargets[i + 3]) {
      const auto localIndex = insts[i].offset;
      const auto constIndex = insts[i + 1].offset;
      bool varIsInt =
        (static_cast<size_t>(localIndex) < code->varTypes.size() && code->varTypes[localIndex] == ConstType_int);
      bool constIsInt =
        (static_cast<size_t>(constIndex) < code->constants.size() && code->constants[constIndex].type == ConstType_int);
      // If the variable's type is unknown (no type annotation), do NOT fuse.
      // The Float variant (DecLocalFloat etc.) calls GetFloat() on an int Slot,
      // which reads the NaN-boxed raw bits as a double -> NaN. Then NaN - x = NaN,
      // Slot::Float(NaN) stores the same bit pattern -> kTagInt tag is preserved
      // -> the operation is a silent no-op. Skip and let BinaryConstFusionPass
      // handle it with runtime type dispatch.
      bool varIsFloat =
        (static_cast<size_t>(localIndex) < code->varTypes.size() && code->varTypes[localIndex] == ConstType_float);
      if (!varIsInt && !varIsFloat) {
        rewritten.emplace_back(insts[i]);
        MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
        ++i;
        continue;
      }
      bool bothInt = varIsInt && constIsInt;
      Inst fusedInst;
      switch (insts[i + 2].inst) {
        case Inst_BinarySub:
          fusedInst = bothInt ? Inst_DecLocalInt : Inst_DecLocalFloat;
          break;
        case Inst_BinaryMul:
          fusedInst = bothInt ? Inst_MulLocalInt : Inst_MulLocalFloat;
          break;
        case Inst_BinaryDiv:
          fusedInst = bothInt ? Inst_DivLocalInt : Inst_DivLocalFloat;
          break;
        default:
          fusedInst = Inst_End;
          break;
      }
      rewritten.emplace_back(InstCall{.inst = fusedInst,
                                      .offset = (localIndex << 16) | constIndex,
                                      .lineno = insts[i + 3].lineno,
                                      .colStart = insts[i + 3].colStart,
                                      .colLen = insts[i + 3].colLen});
      MarkConsumedBoundaries(&boundaryMap, i, 4, newStart, rewritten.size());
      i += 4;
      changed = true;
      continue;
    }
    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }
  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// CompareLocalLocalFusionPass
//
// Matches:  LoadLocal(a) + LoadLocal(b) + Compare(op) + JumpFalse(target)
// Generates: CompareLocalLocalJumpFalse
// Offset: (op<<56)|(a<<40)|(b<<24)|target
// Effect: Fuses 4 instructions into 1; reads both operands directly from
// LocalVars, eliminating 2 stack pushes + bool Slot creation + Compare dispatch
// + JumpFalse dispatch. Inlined via do_hot fast path in RunCoroSlice.
// Must run BEFORE CompareJumpFusionPass, whose fallback pattern
// (Compare + JumpFalse) would otherwise consume the Compare+JumpFalse suffix
// and destroy this 4-inst pattern.
//
// Branch-target discipline: same as CompareJumpFusionPass Pattern 1 - the
// non-start consumed indices (i+1..i+3) are guarded, the window start stays
// open for loop-condition re-entry.
PassResult CompareLocalLocalFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();
    if (i + 3 < insts.size() && insts[i].inst == Inst_LoadLocal && insts[i + 1].inst == Inst_LoadLocal &&
        insts[i + 2].inst == Inst_Compare && insts[i + 3].inst == Inst_JumpFalse && insts[i].offset <= 0xFFFF &&
        insts[i + 1].offset <= 0xFFFF && insts[i + 3].offset <= 0xFFFFFF && !branchTargets[i + 1] &&
        !branchTargets[i + 2] && !branchTargets[i + 3]) {
      auto fused = insts[i + 3];
      fused.inst = Inst_CompareLocalLocalJumpFalse;
      fused.offset =
        (insts[i + 2].offset << 56) | (insts[i].offset << 40) | (insts[i + 1].offset << 24) | insts[i + 3].offset;
      rewritten.emplace_back(fused);
      MarkConsumedBoundaries(&boundaryMap, i, 4, newStart, rewritten.size());
      i += 4;
      changed = true;
      continue;
    }
    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }
  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// TailCallOptimizationPass
//
// Matches:  CallDirect(self) + ReturnVal
//   Constraint: CallDirect target codeIndex == current codeIndex (self-call)
// Generates: TailCallSelf
// Offset: argc
// Effect: Reuses current call frame instead of pushing a new one, turning
// recursion into iteration. Eliminates frame allocation + ReturnVal dispatch.
//
// Branch-target discipline: the ReturnVal (window end, index i+1) is guarded -
// re-entry there must return the arrived-at value, while the fused form would
// re-invoke the self call.
PassResult TailCallOptimizationPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  // Generator codes are excluded: TailCallSelf runs the body inline on the
  // reused frame, but a generator self-call must build a fresh generator
  // object and return it as the generator's return value.
  if (code->isGenerator) {
    return {.changed = false, .preservedAnalyses = PreservedAnalyses::All()};
  }
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();
    if (i + 1 < insts.size() && insts[i].inst == Inst_CallDirect && insts[i + 1].inst == Inst_ReturnVal &&
        !branchTargets[i + 1]) {
      const auto packed = static_cast<uint64_t>(insts[i].offset);
      const auto targetCodeIndex = static_cast<size_t>(packed >> 32);
      if (targetCodeIndex == codeIndex) {
        const auto argc = static_cast<size_t>(packed & 0xFFFFFFFFULL);
        InstCall tailCall;
        tailCall.inst = Inst_TailCallSelf;
        tailCall.offset = static_cast<ssize_t>(argc);
        tailCall.lineno = insts[i].lineno;
        tailCall.colStart = insts[i].colStart;
        tailCall.colLen = insts[i].colLen;
        rewritten.emplace_back(tailCall);
        MarkConsumedBoundaries(&boundaryMap, i, 2, newStart, rewritten.size());
        i += 2;
        changed = true;
        continue;
      }
    }
    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }
  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// StoreLocalFastPass
//
// Matches:  StoreLocal (in CodeFunction bodies only)
// Generates: StoreLocalFast
// Offset: unchanged (local var index)
// Effect: StoreLocalFast skips the moduleObject global-fallback check that
// StoreLocal performs (is the local actually a global?). Safe for function
// bodies where all locals are genuine locals, not globals. Inlined via
// do_hot fast path.
PassResult StoreLocalFastPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  if (code->type != CodeFunction) {
    return {.changed = false, .preservedAnalyses = PreservedAnalyses::All()};
  }
  bool changed = false;
  auto &insts = code->insts;
  for (auto &inst : insts) {
    if (inst.inst == Inst_StoreLocal) {
      inst.inst = Inst_StoreLocalFast;
      changed = true;
    }
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// AttrImmFusionPass
//
// Matches:  LoadAttr(symIdx) | StoreAttr(symIdx)
//   Constraint: code->symIdxToFlatAttrIndex must have a flat index for symIdx
//   Exclusion: _-prefixed attr names keep the generic handlers (private-
//     access check + its diagnostics run there on every access)
// Generates: LoadAttrImm | StoreAttrImm
// Offset: flatAttrIndex (direct array index, no hash lookup at runtime)
// Effect: Replaces hash-table attribute lookup with direct indexed access.
// Must run BEFORE LoadLocalAttrImmFusionPass and LoadAttrReturnFusionPass,
// which depend on LoadAttrImm being present to match their patterns.
PassResult AttrImmFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)codeIndex;
  bool changed = false;
  // Property accessor names must stay on the generic handlers in every scope
  // except the accessor's own body (the compiler emits the direct Imm form
  // there itself). The parent class accessor sets veto the rewrite here
  // even without the registration filter.
  const Code *parentClass = nullptr;
  if (code->parentClassCodeIndex > 0 && code->parentClassCodeIndex < context->codes->size() &&
      (*context->codes)[code->parentClassCodeIndex].type == CodeClass) {
    parentClass = &(*context->codes)[code->parentClassCodeIndex];
  }
  auto &insts = code->insts;
  for (auto &inst : insts) {
    if (inst.inst == Inst_LoadAttr || inst.inst == Inst_StoreAttr) {
      // Private members stay on the generic handlers, which run the
      // private-access check on every access; the direct-index fast path
      // has no name left to check (the offset became the flat index).
      if (static_cast<size_t>(inst.offset) < code->symbols.size() &&
          !code->symbols[static_cast<size_t>(inst.offset)].empty() &&
          code->symbols[static_cast<size_t>(inst.offset)][0] == '_') {
        continue;
      }
      if (static_cast<size_t>(inst.offset) < code->symbols.size() && parentClass != nullptr &&
          (parentClass->classGetterNames.count(code->symbols[static_cast<size_t>(inst.offset)]) > 0 ||
           parentClass->classSetterNames.count(code->symbols[static_cast<size_t>(inst.offset)]) > 0)) {
        continue;
      }
      auto *flatVal = code->symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(inst.offset));
      if (flatVal != nullptr) {
        size_t flatIdx = *flatVal;
        inst.inst = (inst.inst == Inst_LoadAttr) ? Inst_LoadAttrImm : Inst_StoreAttrImm;
        inst.offset = static_cast<ssize_t>(flatIdx);
        changed = true;
      }
    }
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// TypeSpecializeBinaryPass
//
// Matches:  Binary{Add,Sub,Mul,Mod} | Binary{Add,Sub,Mul,Div}Const
//   Condition: both operands known to be int (via virtual type stack tracking)
// Generates: BinaryAddInt | BinarySubInt | BinaryMulInt | BinaryModInt
//   | BinaryMulConstInt | BinaryDivConstInt
// Effect: Type-specialized variants skip runtime type dispatch (type guard +
// fallback to generic BinaryAdd). Uses a conservative virtual type stack:
//   - LoadLocal(L) -> push int if varTypes[L]==int
//   - LoadConst(C) -> push int if constants[C]==int
//   - Binary{Add,Sub,Mul,Mod} -> if both int, specialize, push int result
//   - Any branch/call/unknown -> clear stack (lose all type info)
// Note: This is a peephole pass (in-place rewrite, no boundary remap needed).
PassResult TypeSpecializeBinaryPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto &varTypes = code->varTypes;
  const auto &constants = code->constants;

  // Virtual type stack: true = slot is definitely int, false = unknown.
  // Clear on any instruction we can't track or on branch targets.
  std::vector<bool> typeStack;
  typeStack.reserve(16);

  auto clearStack = [&]() { typeStack.clear(); };
  auto pushInt = [&](bool isInt) { typeStack.push_back(isInt); };
  auto popOne = [&]() {
    if (!typeStack.empty()) {
      typeStack.pop_back();
    }
  };

  for (size_t i = 0; i < insts.size(); ++i) {
    auto &inst = insts[i];
    switch (inst.inst) {
      case Inst_LoadLocal: {
        size_t idx = static_cast<size_t>(inst.offset);
        bool isInt = (idx < varTypes.size() && varTypes[idx] == ConstType_int);
        pushInt(isInt);
        break;
      }
      case Inst_LoadConst: {
        size_t idx = static_cast<size_t>(inst.offset);
        bool isInt = (idx < constants.size() && constants[idx].type == ConstType_int);
        pushInt(isInt);
        break;
      }
      case Inst_DupTop: {
        pushInt(!typeStack.empty() && typeStack.back());
        break;
      }

      case Inst_BinaryAdd:
      case Inst_BinarySub:
      case Inst_BinaryMul:
      case Inst_BinaryMod: {
        bool lhsInt = false, rhsInt = false;
        if (typeStack.size() >= 2) {
          rhsInt = typeStack[typeStack.size() - 1];
          lhsInt = typeStack[typeStack.size() - 2];
        }
        popOne();
        popOne();
        if (lhsInt && rhsInt) {
          switch (inst.inst) {
            case Inst_BinaryAdd:
              inst.inst = Inst_BinaryAddInt;
              break;
            case Inst_BinarySub:
              inst.inst = Inst_BinarySubInt;
              break;
            case Inst_BinaryMul:
              inst.inst = Inst_BinaryMulInt;
              break;
            case Inst_BinaryMod:
              inst.inst = Inst_BinaryModInt;
              break;
            default:
              break;
          }
          changed = true;
        }
        pushInt(lhsInt && rhsInt);
        break;
      }

      case Inst_BinaryMulConst:
      case Inst_BinaryDivConst:
      case Inst_BinaryAddConst:
      case Inst_BinarySubConst: {
        bool lhsInt = (!typeStack.empty() && typeStack.back());
        size_t constIdx = static_cast<size_t>(inst.offset);
        bool constInt = (constIdx < constants.size() && constants[constIdx].type == ConstType_int);
        popOne();
        if (lhsInt && constInt) {
          if (inst.inst == Inst_BinaryMulConst) {
            inst.inst = Inst_BinaryMulConstInt;
            changed = true;
          } else if (inst.inst == Inst_BinaryDivConst) {
            inst.inst = Inst_BinaryDivConstInt;
            changed = true;
          }
        }
        bool resultInt = (lhsInt && constInt);
        if (inst.inst == Inst_BinaryDivConstInt) {
          resultInt = false;
        }
        pushInt(resultInt);
        break;
      }

      case Inst_BinaryAddInt:
      case Inst_BinarySubInt:
      case Inst_BinaryMulInt:
      case Inst_BinaryModInt: {
        popOne();
        popOne();
        pushInt(true);
        break;
      }
      case Inst_BinaryMulConstInt: {
        popOne();
        pushInt(true);
        break;
      }
      case Inst_BinaryDivConstInt: {
        popOne();
        pushInt(false);
        break;
      }

      case Inst_ArithAddLocal:
      case Inst_ArithSubLocal:
      case Inst_ArithMulLocal:
      case Inst_ArithDivLocal:
      case Inst_IncLocal:
      case Inst_IncLocalInt:
      case Inst_IncLocalFloat:
      case Inst_DecLocalInt:
      case Inst_DecLocalFloat:
      case Inst_MulLocalInt:
      case Inst_MulLocalFloat:
      case Inst_DivLocalInt:
      case Inst_DivLocalFloat:
        break;

      case Inst_StoreLocal:
      case Inst_StoreLocalFast:
      case Inst_PopTop:
        popOne();
        break;

      case Inst_Jump:
      case Inst_JumpTrue:
      case Inst_JumpFalse:
      case Inst_CompareJumpTrue:
      case Inst_CompareJumpFalse:
      case Inst_CompareLocalConstJumpFalse:
      case Inst_CompareLocalLocalJumpFalse:
      case Inst_ReturnVal:
      case Inst_TailCallSelf:
      case Inst_BinaryAddReturn:
      case Inst_LoadLocalReturn:
        clearStack();
        break;

      case Inst_Compare:
        popOne();
        popOne();
        pushInt(false);
        break;

      default:
        clearStack();
        break;
    }
  }

  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// ------ CallMethodImmFusionPass ------
// Fuses LoadLocal + CallMethodImm into LoadLocalCallMethodImm.
// The LoadLocal pushes the `this` object; CallMethodImm pops it.
// Fusing reads `this` directly from LocalVars, eliminating 1 EmplaceBack
// (with GcRef for refcounted types) + 1 PopBack + 1 dispatch cycle.
//
// Two patterns:
// 1. Simple (argsSize==0): LoadLocal(X) immediately before CallMethodImm(Y, 0)
// 2. Complex (argsSize>0): LoadLocal(X) followed by arg-pushing instructions,
//    then CallMethodImm(Y, N). Uses stack-effect backtracking to find LoadLocal.
static int StackEffectOf(Inst inst) {
  switch (inst) {
    case Inst_CloseSlotUpvalue:
    case Inst_ClearSlot: {
      return 0;
    }
    case Inst_LoadLocal:
    case Inst_LoadConst:
    case Inst_LoadName:
    case Inst_LoadGlobal:
    case Inst_LoadUpvalue:
    case Inst_LoadIntrin:
    case Inst_LoadOps:
    case Inst_DupTop: {
      return +1;
    }
    case Inst_StoreLocal:
    case Inst_StoreLocalFast:
    case Inst_StoreGlobal:
    case Inst_StoreUpvalue:
    case Inst_PopTop: {
      return -1;
    }
    case Inst_BinaryAdd:
    case Inst_BinarySub:
    case Inst_BinaryMul:
    case Inst_BinaryDiv:
    case Inst_BinaryMod:
    case Inst_BinaryBitwiseAnd:
    case Inst_BinaryBitwiseOr:
    case Inst_BinaryBitwiseXor:
    case Inst_BinaryShiftLeft:
    case Inst_BinaryShiftRight:
    case Inst_BinaryAddInt:
    case Inst_BinarySubInt:
    case Inst_BinaryMulInt:
    case Inst_BinaryModInt:
    case Inst_Compare:
    case Inst_LoadSubscript: {
      return -1;
    }
    case Inst_BinaryAddConst:
    case Inst_BinarySubConst:
    case Inst_BinaryMulConst:
    case Inst_BinaryDivConst:
    case Inst_BinaryMulConstInt:
    case Inst_BinaryDivConstInt:
    case Inst_UnaryMinus:
    case Inst_UnaryNot:
    case Inst_UnaryTilde:
    case Inst_LoadAttr:
    case Inst_LoadAttrImm:
    case Inst_TypeCheck: {
      return 0;
    }
    case Inst_StoreAttr:
    case Inst_StoreAttrImm:
    case Inst_StoreSubscript: {
      return -2;
    }
    default: {
      return 999;  // Unknown -- abort backtracking
    }
  }
}

// CallMethodImmFusionPass
//
// Matches:  LoadLocal(obj) + [arg-push...] + CallMethodImm(method, argc)
//   Uses stack-effect backtracking from CallMethodImm to find the LoadLocal
//   that pushed `this`. Only fuses if `this` comes directly from LoadLocal
//   (not modified by any intermediate instruction).
// Generates: LoadLocalCallMethodImm
// Offset: (argc<<40)|(localOffset<<24)|methodConstIdx
// Effect: Reads `this` directly from LocalVars, eliminating 1 stack push
// (with GcRef for refcounted types) + 1 PopBack + 1 dispatch cycle.
PassResult CallMethodImmFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());

  // Two-pass approach:
  // Pass 1: identify fusion candidates (pre-scan, no rewriting).
  //   {j, i}: LoadLocal at j, CallMethodImm at i; j through i are consumed.
  // Pass 2: build rewritten, skipping LoadLocal(j) and CallMethodImm(i)
  //   for each fusion, and inserting LoadLocalCallMethodImm in place of CallMethodImm.

  struct Fusion {
    size_t j;  // original index of LoadLocal(obj)
    size_t i;  // original index of CallMethodImm(Y, N)
    size_t argsSize;
    size_t localOffset;
    size_t methodNameIdx;
  };
  std::vector<Fusion> fusions;

  for (size_t i = 0; i < insts.size(); ++i) {
    if (insts[i].inst != Inst_CallMethodImm) {
      continue;
    }

    auto argsSize = static_cast<size_t>(insts[i].offset) >> 24;
    auto methodNameIdx = static_cast<size_t>(insts[i].offset) & 0xFFFFFF;

    int depth = static_cast<int>(argsSize) + 1;
    size_t j = i;
    while (j > 0 && depth > 0) {
      --j;
      int effect = StackEffectOf(insts[j].inst);
      if (effect >= 999) {
        depth = -1;  // Unknown instruction -- abort
        break;
      }
      // If depth is 1 before this instruction, it operates on the `this` value.
      // Only LoadLocal is allowed (it pushes the original `this`).
      // Any other instruction modifies/consumes `this`, making fusion invalid.
      if (depth == 1 && insts[j].inst != Inst_LoadLocal) {
        depth = -1;
        break;
      }
      depth -= effect;
    }
    if (depth != 0 || j >= i || insts[j].inst != Inst_LoadLocal) {
      continue;
    }
    // Branch-target discipline: a jump that lands anywhere after the
    // LoadLocal (an argument load or the call itself) reaches the call
    // without the receiver push, and the fused instruction would then read
    // `this` from the local on that path. `(c ? a : b).M(x)` is the proven
    // shape: the true branch's Jump targets the argument load, so both
    // branches called on b. A jump to the LoadLocal itself runs the whole
    // window and stays valid.
    bool reentersWindow = false;
    for (size_t k = j + 1; k <= i; ++k) {
      if (branchTargets[k] != 0) {
        reentersWindow = true;
        break;
      }
    }
    if (reentersWindow) {
      continue;
    }
    auto localOffset = static_cast<size_t>(insts[j].offset);
    if (localOffset <= 0xFFFF) {
      fusions.push_back({j, i, argsSize, localOffset, methodNameIdx});
    }
  }

  if (fusions.empty()) {
    return {.changed = false, .preservedAnalyses = PreservedAnalyses::All()};
  }

  // Pass 2: build rewritten.
  size_t fusionIdx = 0;
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();

    // Check if this position is the LoadLocal of a fusion
    if (fusionIdx < fusions.size() && i == fusions[fusionIdx].j) {
      const auto &f = fusions[fusionIdx];

      // Copy arg-pushing instructions (j+1 .. i-1)
      for (size_t k = f.j + 1; k < f.i; ++k) {
        rewritten.emplace_back(insts[k]);
        MarkConsumedBoundaries(&boundaryMap, k, 1, rewritten.size() - 1, rewritten.size());
      }

      // Emit fused instruction
      InstCall fused = insts[f.i];
      fused.inst = Inst_LoadLocalCallMethodImm;
      fused.offset = (static_cast<ssize_t>(f.argsSize) << 40) | (static_cast<ssize_t>(f.localOffset) << 24) |
                     static_cast<ssize_t>(f.methodNameIdx);
      rewritten.emplace_back(fused);
      MarkConsumedBoundaries(&boundaryMap, f.j, f.i - f.j + 1, newStart, rewritten.size());

      i = f.i + 1;
      ++fusionIdx;
      changed = true;
      continue;
    }

    // Check if this position is inside a fusion range (skip args already copied)
    if (fusionIdx > 0 && i > fusions[fusionIdx - 1].j && i < fusions[fusionIdx - 1].i) {
      // Already copied in the fusion loop above -- skip
      MarkConsumedBoundaries(&boundaryMap, i, 1, rewritten.size(), rewritten.size());
      ++i;
      continue;
    }

    // Check if this position is the CallMethodImm of a fusion (already fused)
    if (fusionIdx > 0 && i == fusions[fusionIdx - 1].i) {
      MarkConsumedBoundaries(&boundaryMap, i, 1, rewritten.size(), rewritten.size());
      ++i;
      continue;
    }

    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }

  boundaryMap[insts.size()] = rewritten.size();
  RemapInstructionTargets(&rewritten, boundaryMap);
  insts.swap(rewritten);
  return {.changed = changed, .preservedAnalyses = PreservedAnalyses::All()};
}

// ------ LoadLocalAttrImmFusionPass ------
// Fuses adjacent LoadLocal + LoadAttrImm into LoadLocalAttrImm.
// Reads object from LocalVars directly, loads flat attr, eliminating one
// stack push (with GcRef) + one dispatch cycle.

// LoadLocalAttrImmFusionPass
//
// Matches:  LoadLocal(obj) + LoadAttrImm(flatIdx)   (adjacent, no gap)
// Generates: LoadLocalAttrImm
// Offset: (localOffset<<24)|flatIdx
// Effect: Reads object from LocalVars directly and loads flat attr, eliminating
// 1 stack push (with GcRef) + 1 dispatch cycle. Requires AttrImmFusionPass to
// have already converted LoadAttr -> LoadAttrImm.
//
// Branch-target discipline: the LoadAttrImm (window end, index i+1) is
// guarded - re-entry there would have been stack-misaligned in the original
// stream (the object push was skipped), and the fused form re-runs the load
// from the local instead.
PassResult LoadLocalAttrImmFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());

  for (size_t i = 0; i < insts.size(); ++i) {
    const auto newStart = rewritten.size();

    if (i + 1 < insts.size() && insts[i].inst == Inst_LoadLocal && insts[i + 1].inst == Inst_LoadAttrImm &&
        !branchTargets[i + 1]) {
      auto localOffset = static_cast<size_t>(insts[i].offset);
      auto flatIndex = static_cast<size_t>(insts[i + 1].offset);
      if (localOffset <= 0xFFFFFF && flatIndex <= 0xFFFFFF) {
        InstCall fused = insts[i + 1];
        fused.inst = Inst_LoadLocalAttrImm;
        fused.offset = (static_cast<ssize_t>(localOffset) << 24) | static_cast<ssize_t>(flatIndex);
        rewritten.emplace_back(fused);
        MarkConsumedBoundaries(&boundaryMap, i, 2, newStart, rewritten.size());
        ++i;  // Skip both instructions
        changed = true;
        continue;
      }
    }

    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
  }

  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = changed ? PreservedAnalyses::None() : PreservedAnalyses::All()};
}

// ------ LoadLocalStoreAttrImmFusionPass ------
// Fuses pattern: LoadLocal(object) + [arg loads] + StoreAttrImm(flatIdx) into
// LoadLocalStoreAttrImm. Uses stack-effect backtracking (similar to
// CallMethodImmFusionPass) to find the object LoadLocal through arg loads.
// offset = (localOffset << 24) | flatAttrIndex.
// Stores top-of-stack value into object[flatAttrIndex].
// Reads object from LocalVars, value from stack top.
// Equivalent net stack effect: -1 (arg consumed).

// LoadLocalStoreAttrImmFusionPass
//
// Matches:  LoadLocal(obj) + [value-push...] + StoreAttrImm(flatIdx)
//   Uses stack-effect backtracking from StoreAttrImm to find the LoadLocal
//   that pushed `obj`. Stack layout at StoreAttrImm: [value, obj] (obj on top).
//   Only fuses if obj comes directly from LoadLocal and no LoadAttr/Imm
//   appears between (conservative: avoids aliasing concerns).
// Generates: LoadLocalStoreAttrImm
// Offset: (localOffset<<24)|flatIdx
// Effect: Reads object from LocalVars directly, stores stack-top value into
// obj[flatIdx], eliminating 1 stack push + 1 pop + 1 dispatch cycle.
PassResult LoadLocalStoreAttrImmFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);

  struct Fusion {
    size_t j;  // original index of LoadLocal(obj)
    size_t i;  // original index of StoreAttrImm
    size_t localOffset;
    size_t flatIndex;
  };
  std::vector<Fusion> fusions;

  for (size_t i = 0; i < insts.size(); ++i) {
    if (insts[i].inst != Inst_StoreAttrImm) {
      continue;
    }

    auto flatIndex = static_cast<size_t>(insts[i].offset);

    // Backtrack to find LoadLocal(obj). Stack: [value, obj] with obj on top.
    // StoreAttrImm pops obj first (top), then value (second).
    // depth=2: looking for obj pusher (LoadLocal for `this`)
    // depth=1: looking for value pusher
    int depth = 2;  // StoreAttrImm pops 2 (obj, then value)
    size_t objLoadIdx = static_cast<size_t>(-1);
    size_t j = i;
    while (j > 0 && depth > 0) {
      --j;
      int effect = StackEffectOf(insts[j].inst);
      if (effect >= 999) {
        depth = -1;
        break;
      }
      if (depth == 2 && insts[j].inst != Inst_LoadLocal) {
        // At depth==2, we're looking for the obj load. Most things are OK (LoadLocal, LoadConst, etc.)
        // Conservative: don't fuse if there's a LoadAttr/Imm between j and i
        if (insts[j].inst == Inst_LoadAttr || insts[j].inst == Inst_LoadAttrImm) {
          depth = -1;
          break;
        }
      }
      if (depth == 2 && insts[j].inst == Inst_LoadLocal) {
        objLoadIdx = j;
      }
      if (depth == 1) {
        // At depth==1, this is the value pusher. Only LoadLocal is allowed here.
        if (insts[j].inst != Inst_LoadLocal) {
          depth = -1;
          break;
        }
      }
      depth -= effect;
    }
    if (depth == 0 && objLoadIdx != static_cast<size_t>(-1) && objLoadIdx < i) {
      auto localOffset = static_cast<size_t>(insts[objLoadIdx].offset);
      if (localOffset <= 0xFFFF && flatIndex <= 0xFFFFFF) {
        fusions.push_back({objLoadIdx, i, localOffset, flatIndex});
      }
    }
  }

  if (fusions.empty()) {
    return {.changed = false, .preservedAnalyses = PreservedAnalyses::All()};
  }

  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());

  size_t fusionIdx = 0;
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();

    if (fusionIdx < fusions.size() && i == fusions[fusionIdx].j) {
      const auto &f = fusions[fusionIdx];

      // Copy value-pushing instructions (j+1 .. i-1)
      for (size_t k = f.j + 1; k < f.i; ++k) {
        rewritten.emplace_back(insts[k]);
        MarkConsumedBoundaries(&boundaryMap, k, 1, rewritten.size() - 1, rewritten.size());
      }

      // Emit fused instruction
      InstCall fused = insts[f.i];
      fused.inst = Inst_LoadLocalStoreAttrImm;
      fused.offset = (static_cast<ssize_t>(f.localOffset) << 24) | static_cast<ssize_t>(f.flatIndex);
      rewritten.emplace_back(fused);
      MarkConsumedBoundaries(&boundaryMap, f.j, f.i - f.j + 1, newStart, rewritten.size());

      i = f.i + 1;
      ++fusionIdx;
      changed = true;
      continue;
    }

    // Skip instructions inside fusion range (value loads already copied)
    if (fusionIdx > 0 && i > fusions[fusionIdx - 1].j && i < fusions[fusionIdx - 1].i) {
      MarkConsumedBoundaries(&boundaryMap, i, 1, rewritten.size(), rewritten.size());
      ++i;
      continue;
    }

    // Skip the fused StoreAttrImm
    if (fusionIdx > 0 && i == fusions[fusionIdx - 1].i) {
      MarkConsumedBoundaries(&boundaryMap, i, 1, rewritten.size(), rewritten.size());
      ++i;
      continue;
    }

    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }

  boundaryMap[insts.size()] = rewritten.size();
  RemapInstructionTargets(&rewritten, boundaryMap);
  insts.swap(rewritten);
  return {.changed = changed, .preservedAnalyses = PreservedAnalyses::All()};
}

// ------ LoadAttrReturnFusionPass ------
// Fuses LoadAttrImm + ReturnVal into LoadAttrReturn.
// Loads flat attr from top-of-stack object and returns it directly.
// offset = flatAttrIndex.

// LoadAttrReturnFusionPass
//
// Matches:  LoadAttrImm(flatIdx) + ReturnVal   (adjacent)
// Generates: LoadAttrReturn
// Offset: flatIdx
// Effect: Loads flat attr from top-of-stack object and returns it directly,
// eliminating 1 dispatch cycle. Requires AttrImmFusionPass to have already
// converted LoadAttr -> LoadAttrImm. Must run AFTER ReturnFusionPass (which
// only matches LoadLocal+ReturnVal and BinaryAdd+ReturnVal, so it won't
// consume LoadAttrImm+ReturnVal).
//
// Branch-target discipline: the ReturnVal (window end, index i+1) is guarded -
// see ReturnFusionPass.
PassResult LoadAttrReturnFusionPass::RunOnCode(PassContext *context, size_t codeIndex, Code *code) {
  (void)context;
  (void)codeIndex;
  bool changed = false;
  auto &insts = code->insts;
  const auto branchTargets = CollectBranchTargets(insts);
  std::vector<size_t> boundaryMap(insts.size() + 1, 0);
  std::vector<InstCall> rewritten;
  rewritten.reserve(insts.size());

  // Mark instructions to remove (LoadAttr/Imm that are fused into Return)
  std::vector<size_t> fusionPairs;  // indices of LoadAttr/Imm to fuse

  for (size_t i = 0; i + 1 < insts.size(); ++i) {
    if (insts[i].inst == Inst_LoadAttrImm && insts[i + 1].inst == Inst_ReturnVal && !branchTargets[i + 1]) {
      fusionPairs.push_back(i);
    }
  }

  size_t pairIdx = 0;
  for (size_t i = 0; i < insts.size();) {
    const auto newStart = rewritten.size();

    // Check if this position is the start of a fusion
    if (pairIdx < fusionPairs.size() && i == fusionPairs[pairIdx]) {
      InstCall fused = insts[i + 1];  // ReturnVal as base
      fused.inst = Inst_LoadAttrReturn;
      fused.offset = insts[i].offset;  // Same offset as LoadAttr/Imm
      rewritten.emplace_back(fused);
      MarkConsumedBoundaries(&boundaryMap, i, 2, newStart, rewritten.size());
      i += 2;
      ++pairIdx;
      changed = true;
      continue;
    }

    // Check if this position is the ReturnVal of a fusion (already handled above)
    if (pairIdx > 0 && i == fusionPairs[pairIdx - 1] + 1) {
      MarkConsumedBoundaries(&boundaryMap, i, 1, rewritten.size(), rewritten.size());
      ++i;
      continue;
    }

    rewritten.emplace_back(insts[i]);
    MarkConsumedBoundaries(&boundaryMap, i, 1, newStart, rewritten.size());
    ++i;
  }

  boundaryMap[insts.size()] = rewritten.size();
  if (changed) {
    RemapInstructionTargets(&rewritten, boundaryMap);
    insts.swap(rewritten);
  }
  return {.changed = changed, .preservedAnalyses = PreservedAnalyses::All()};
}

}  // namespace pass
}  // namespace compiler
}  // namespace lang
