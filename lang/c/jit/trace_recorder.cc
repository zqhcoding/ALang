#include "jit/trace_recorder.h"
#include "jit/jit_stats.h"
#include "vm/vm.h"
#include "lexer/operator.h"
#include "common/logger.h"
#include <algorithm>

namespace lang {
namespace jit {

using namespace lang::compiler;

static IrOpcode CompareOpToIrCmpInt(ssize_t compareOp) {
  switch (compareOp) {
    case OpId_Equal:
      return IR_CMP_EQ_INT;
    case OpId_NotEqual:
      return IR_CMP_NE_INT;
    case OpId_GreaterThan:
      return IR_CMP_GT_INT;
    case OpId_LessThan:
      return IR_CMP_LT_INT;
    case OpId_GreaterEqual:
      return IR_CMP_GE_INT;
    case OpId_LessEqual:
      return IR_CMP_LE_INT;
    default:
      return IR_NOP;
  }
}

static IrOpcode CompareOpToIrCmpFloat(ssize_t compareOp) {
  switch (compareOp) {
    case OpId_Equal:
      return IR_CMP_EQ_FLOAT;
    case OpId_NotEqual:
      return IR_CMP_NE_FLOAT;
    case OpId_GreaterThan:
      return IR_CMP_GT_FLOAT;
    case OpId_LessThan:
      return IR_CMP_LT_FLOAT;
    case OpId_GreaterEqual:
      return IR_CMP_GE_FLOAT;
    case OpId_LessEqual:
      return IR_CMP_LE_FLOAT;
    default:
      return IR_NOP;
  }
}

static JitSlotType SlotTypeToJitSlotType(lang::vm::SlotType slotType) {
  switch (slotType) {
    case lang::vm::SlotBool:
      return JitSlotBool;
    case lang::vm::SlotInt:
      return JitSlotInt;
    case lang::vm::SlotFloat:
      return JitSlotFloat;
    case lang::vm::SlotString:
      return JitSlotString;
    case lang::vm::SlotObject:
      return JitSlotObject;
    // Class slots (constructor callables): the NewObject lowering consumes
    // the reference; a class-typed global load carries its own tag guard so
    // a later rebinding deopts instead of constructing from garbage.
    case lang::vm::SlotClass:
      return JitSlotClass;
    default:
      return JitSlotInvalid;
  }
}

static IrOpcode InvertIrCmpInt(IrOpcode cmpOp) {
  switch (cmpOp) {
    case IR_CMP_LT_INT:
      return IR_CMP_GE_INT;
    case IR_CMP_LE_INT:
      return IR_CMP_GT_INT;
    case IR_CMP_EQ_INT:
      return IR_CMP_NE_INT;
    case IR_CMP_NE_INT:
      return IR_CMP_EQ_INT;
    case IR_CMP_GT_INT:
      return IR_CMP_LE_INT;
    case IR_CMP_GE_INT:
      return IR_CMP_LT_INT;
    default:
      return cmpOp;
  }
}

static IrOpcode InvertIrCmpFloat(IrOpcode cmpOp) {
  switch (cmpOp) {
    case IR_CMP_LT_FLOAT:
      return IR_CMP_GE_FLOAT;
    case IR_CMP_LE_FLOAT:
      return IR_CMP_GT_FLOAT;
    case IR_CMP_EQ_FLOAT:
      return IR_CMP_NE_FLOAT;
    case IR_CMP_NE_FLOAT:
      return IR_CMP_EQ_FLOAT;
    case IR_CMP_GT_FLOAT:
      return IR_CMP_LE_FLOAT;
    case IR_CMP_GE_FLOAT:
      return IR_CMP_LT_FLOAT;
    default:
      return cmpOp;
  }
}

static bool EvalIntCompare(int64_t lhs, int64_t rhs, ssize_t compareOp) {
  switch (compareOp) {
    case OpId_Equal:
      return lhs == rhs;
    case OpId_NotEqual:
      return lhs != rhs;
    case OpId_GreaterThan:
      return lhs > rhs;
    case OpId_LessThan:
      return lhs < rhs;
    case OpId_GreaterEqual:
      return lhs >= rhs;
    case OpId_LessEqual:
      return lhs <= rhs;
    default:
      return false;
  }
}

static bool EvalFloatCompare(double lhs, double rhs, ssize_t compareOp) {
  switch (compareOp) {
    case OpId_Equal:
      return lhs == rhs;
    case OpId_NotEqual:
      return lhs != rhs;
    case OpId_GreaterThan:
      return lhs > rhs;
    case OpId_LessThan:
      return lhs < rhs;
    case OpId_GreaterEqual:
      return lhs >= rhs;
    case OpId_LessEqual:
      return lhs <= rhs;
    default:
      return false;
  }
}

void TraceRecorder::Start(size_t codeIndex, size_t pc) {
  recording_ = true;
  startCodeIndex_ = codeIndex;
  startPc_ = pc;
  currentPc_ = pc;
  if (JitStatsEnabled()) {
    JitStats &stats = JitStatsInstance();
    stats.recordStarts.fetch_add(1, std::memory_order_relaxed);
    stats.LoopBump((static_cast<uint64_t>(codeIndex) << 32) | static_cast<uint64_t>(pc), 0);
  }
  nodes_.clear();
  localRefMap_.clear();
  constRefMap_.clear();
  stackRefMap_.clear();
  subscriptOperandRefs_.clear();
  consumedOperandReused_ = false;
  sideExits_.clear();
  // Exit id 0 is reserved as the "no exit" sentinel: the compilers test
  // `exitId != 0` to decide whether an overflow/type guard exists, so the
  // first real side exit must never be id 0 (previously a STORE_LOCAL whose
  // auto-assigned overflow exit was the trace's first exit silently lost its
  // Int47 range check).
  nextSideExitId_ = 1;
  traceLength_ = 0;
  // Callee-skip baseline: recording starts at the loop head, in the frame
  // that will execute the whole traced loop. Any instruction observed while
  // E().frameDepth_ differs from this depth belongs to a called method.
  entryFrameDepth_ = vm_.E().frameDepth_;
  skipInstrCount_ = 0;
  // Bind the recording to the coroutine that owns the loop (null in main
  // code). RecordInstruction aborts when any other coroutine executes on
  // this recorder, so a slice boundary or coro switch can never feed
  // foreign instructions into an open trace.
  boundCoro_ = vm_.E().currentCoro_;
  abortBanWorthy_ = true;
  // Per-instruction stream for SafeResumePc: the loop head's virtual stack
  // depth is the reference every safe resume pc must match.
  recInsts_.clear();
  entryStackDepth_ = stackRefMap_.size();
  expectedNextPc_ = 0;
  hasExpectedNext_ = false;
}

void TraceRecorder::Abort(const char *reason) {
  // Silent aborts made JIT coverage regressions undebuggable (the M-4
  // investigation needed lldb breakpoints to find where recording gave up).
  // Every abort is now visible with the loop key and the recording position.
  LOG_D << "jit: trace recording aborted (" << (reason != nullptr ? reason : "unspecified")
        << "): loop head code=" << startCodeIndex_ << " pc=" << startPc_ << ", recording stopped at pc=" << currentPc_
        << ", interpreter pc=" << (vm_.E().frame_ != nullptr ? vm_.E().frame_->pc : 0)
        << ", trace length=" << traceLength_;
  if (JitStatsEnabled()) {
    JitStats &stats = JitStatsInstance();
    uint64_t loopKey = (static_cast<uint64_t>(startCodeIndex_) << 32) | static_cast<uint64_t>(startPc_);
    stats.recordAborts.fetch_add(1, std::memory_order_relaxed);
    if (abortBanWorthy_) {
      stats.recordAbortsBan.fetch_add(1, std::memory_order_relaxed);
    }
    stats.LoopBump(loopKey, 1);
    if (abortBanWorthy_) {
      stats.LoopBump(loopKey, 2);
    }
    stats.ReasonBump(reason);
  }
  recording_ = false;
  nodes_.clear();
  localRefMap_.clear();
  constRefMap_.clear();
  stackRefMap_.clear();
  subscriptOperandRefs_.clear();
  consumedOperandReused_ = false;
  recInsts_.clear();
  sideExits_.clear();
  nextSideExitId_ = 1;
  traceLength_ = 0;
  entryFrameDepth_ = 0;
  skipInstrCount_ = 0;
  boundCoro_ = nullptr;
  hasExpectedNext_ = false;
}

Trace TraceRecorder::Finish() {
  recording_ = false;
  Trace trace;
  trace.key = (static_cast<uint64_t>(startCodeIndex_) << 32) | static_cast<uint64_t>(startPc_);
  trace.codeIndex = startCodeIndex_;
  trace.loopStartPc = static_cast<uint32_t>(startPc_);
  trace.loopEndPc = static_cast<uint32_t>(currentPc_);
  trace.nodes = std::move(nodes_);
  trace.exits = std::move(sideExits_);
  trace.nativeCode = nullptr;
  trace.nativeCodeSize = 0;
  trace.nativeEntryOffset = 0;
  trace.isCompiled = false;
  trace.traceId = 0;
  nodes_.clear();
  localRefMap_.clear();
  constRefMap_.clear();
  stackRefMap_.clear();
  recInsts_.clear();
  sideExits_.clear();
  nextSideExitId_ = 1;
  traceLength_ = 0;
  entryFrameDepth_ = 0;
  skipInstrCount_ = 0;
  boundCoro_ = nullptr;
  return trace;
}

bool TraceRecorder::InEntryFrame() const {
  return recording_ && entryFrameDepth_ != 0 && vm_.E().frameDepth_ == entryFrameDepth_;
}

IrNode &TraceRecorder::AddNode(IrOpcode opcode, IrType resultType, IrRef a, IrRef b, ssize_t constIntVal,
                               double constFloatVal, uint32_t localIndex, ssize_t runtimeFuncId, uint32_t guardId,
                               uint32_t exitId, size_t jumpTarget, JitSlotType expectedSlotType, size_t srcPc,
                               size_t srcCodeIndex) {
  if (recording_ && ((a.id != 0 && subscriptOperandRefs_.count(a.id) != 0) ||
                     (b.id != 0 && subscriptOperandRefs_.count(b.id) != 0))) {
    consumedOperandReused_ = true;
  }
  IrNode node;
  node.opcode = opcode;
  node.resultType = resultType;
  node.operandA = a;
  node.operandB = b;
  node.constIntVal = constIntVal;
  node.constFloatVal = constFloatVal;
  node.localIndex = localIndex;
  node.runtimeFuncId = runtimeFuncId;
  node.guardId = guardId;
  node.exitId = exitId;
  // Int47 store guard: the JIT keeps IR_INT values as full int64 in registers
  // but packs them back into the inline Int47 Slot encoding on STORE_LOCAL.
  // Assign an overflow side exit so the compiler can emit a range check and
  // deopt to the interpreter (which heap-boxes via Slot::Int) when the value
  // exceeds [-2^47, 2^47-1].
  if (opcode == IR_STORE_LOCAL && a.type == IR_INT && exitId == 0) {
    node.exitId = NewSideExit(srcCodeIndex, srcPc).exitId;
  }
  node.jumpTarget = static_cast<uint32_t>(jumpTarget);
  node.expectedSlotType = expectedSlotType;
  node.srcPc = static_cast<uint32_t>(srcPc);
  node.srcCodeIndex = srcCodeIndex;
  nodes_.push_back(node);
  return nodes_.back();
}

IrRef TraceRecorder::NewRef(IrType type) {
  uint32_t id = static_cast<uint32_t>(nodes_.size());
  return IrRef(id, type);
}

SideExit &TraceRecorder::NewSideExit(size_t codeIndex, size_t pc) {
  SideExit exit;
  exit.exitId = nextSideExitId_++;
  exit.codeIndex = codeIndex;
  exit.pc = static_cast<uint32_t>(pc);
  exit.tracePc = static_cast<uint32_t>(startPc_);
  sideExits_.push_back(exit);
  return sideExits_.back();
}

bool TraceRecorder::IsBackJump(ssize_t offset) const { return static_cast<size_t>(offset) < currentPc_; }

void TraceRecorder::NoteArgRefs(const std::vector<IrRef> &argRefs) {
  // arg refs are attached after AddNode returns, so the operandA/B reuse
  // check in AddNode cannot see them. Any argument naming a consumed
  // subscript operand sets the same flag AddNode uses; RecordInstruction
  // then aborts the trace (load_subscript.consumed_operand) and the loop
  // stays interpreted - the arm64 lowering overwrites those registers, so
  // the callee would observe a list-data pointer where the caller passed
  // the entity or the index.
  for (const IrRef &arg : argRefs) {
    if (arg.id != 0 && subscriptOperandRefs_.count(arg.id) != 0) {
      consumedOperandReused_ = true;
    }
  }
}

IrRef TraceRecorder::GetOrCreateLocalRef(uint32_t varIndex, JitSlotType expectedType) {
  auto it = localRefMap_.find(varIndex);
  if (it != localRefMap_.end()) {
    return it->second;
  }
  EmitGuardType(varIndex, expectedType);
  IrType irType;
  if (expectedType == JitSlotInt) {
    irType = IR_INT;
  } else if (expectedType == JitSlotObject) {
    irType = IR_PTR;
  } else if (expectedType == JitSlotFloat) {
    irType = IR_FLOAT;
  } else if (expectedType == JitSlotBool) {
    irType = IR_BOOL;
  } else if (expectedType == JitSlotString) {
    irType = IR_STRING_SLOT;
  } else {
    irType = IR_VOID;
  }
  IrRef resultRef = NewRef(irType);
  AddNode(IR_LOAD_LOCAL, irType, IrRef(), IrRef(), 0, 0.0, varIndex, 0, 0, 0, 0, expectedType, currentPc_,
          startCodeIndex_);
  localRefMap_[varIndex] = resultRef;
  return resultRef;
}

IrRef TraceRecorder::GetOrCreateConstRef(uint32_t constIndex, const compiler::Code &code) {
  auto it = constRefMap_.find(constIndex);
  if (it != constRefMap_.end()) {
    return it->second;
  }
  const auto &cons = code.constants[constIndex];
  IrRef resultRef;
  if (cons.type == ConstType_int) {
    resultRef = NewRef(IR_INT);
    AddNode(IR_LOAD_CONST_INT, IR_INT, IrRef(), IrRef(), cons.value.int_, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid,
            currentPc_, startCodeIndex_);
  } else if (cons.type == ConstType_float) {
    resultRef = NewRef(IR_FLOAT);
    AddNode(IR_LOAD_CONST_FLOAT, IR_FLOAT, IrRef(), IrRef(), 0, cons.value.float_, 0, 0, 0, 0, 0, JitSlotInvalid,
            currentPc_, startCodeIndex_);
  } else {
    Abort("const_pool");
    return IrRef();
  }
  constRefMap_[constIndex] = resultRef;
  return resultRef;
}

size_t TraceRecorder::SafeResumePc() {
  // A guard that fires mid-trace must resume the interpreter at a bytecode pc
  // where (a) the bytecode model's operand-stack depth equals the loop-head
  // depth — the interpreter's operand stack is frozen there for the whole
  // compiled run, so any deeper resume pops values that were never pushed —
  // and (b) nothing between the resume pc and the guard re-executes a
  // statement the compiled trace already committed (a replayed store or
  // fallback call silently corrupts state — observed: an accumulator applied
  // twice per deopt). Walk the per-instruction stream backward from the
  // guarded instruction: the first entry whose depth matches the loop head
  // and whose recording window (its own nodes through the guard) contains no
  // committing op is the safe resume. Any commit deeper in the walk blocks
  // it entirely -> fall back to the loop head (the pre-existing, replay-prone
  // convention kept for shapes where nothing better exists).
  const size_t guarded = recInsts_.size();
  for (size_t k = guarded; k-- > 0;) {
    const RecInst &e = recInsts_[k];
    const size_t end = (k + 1 < guarded) ? recInsts_[k + 1].nodeBefore : nodes_.size();
    for (size_t n = e.nodeBefore; n < end && n < nodes_.size(); ++n) {
      switch (nodes_[n].opcode) {
        case IR_STORE_LOCAL:
        case IR_STORE_ATTR:
        case IR_CALL_METHOD_RUNTIME:
        case IR_CALL_RUNTIME:
          // This entry (or the guard's own instruction) committed state:
          // resuming here or anywhere earlier replays the commit.
          return startPc_;
        default:
          break;
      }
    }
    if (e.depthBefore == entryStackDepth_) {
      return e.pc;
    }
  }
  return startPc_;
}

IrRef TraceRecorder::EmitGuardType(uint32_t varIndex, JitSlotType expectedType) {
  // One guard, two resume points. The compiler decides per trace whether the
  // check runs once at entry (prologue) or on every iteration before the
  // reload. The entry-fired check resumes at the loop head: nothing of the
  // loop has executed yet, so nothing is skipped or replayed. The body-fired
  // check resumes at the safe mid-body pc: the compiled run committed the
  // prefix between the loop head and this point, and resuming there neither
  // replays nor loses it.
  uint32_t entryExitId = NewSideExit(startCodeIndex_, startPc_).exitId;
  uint32_t bodyExitId = NewSideExit(startCodeIndex_, SafeResumePc()).exitId;
  IrRef guardRef = NewRef(IR_BOOL);
  IrNode &node = AddNode(IR_GUARD_TYPE, IR_BOOL, IrRef(), IrRef(), 0, 0.0, varIndex, 0, 0, bodyExitId, 0, expectedType,
                         currentPc_, startCodeIndex_);
  node.entryExitId = entryExitId;
  return guardRef;
}

IrRef TraceRecorder::EmitGuardCmpInt(IrRef a, IrRef b, IrOpcode cmpOp, size_t exitPc, uint32_t kindHint) {
  SideExit &exit = NewSideExit(startCodeIndex_, exitPc);
  // The loop's own exit condition (exit past the loop = recordedTrue fused
  // compare) is a healthy exit; a resume at the loop head is the recorded
  // direction flipping. Both share EmitGuardCmpInt - classify by target
  // unless the caller pins the kind (mid-body resume points like the int()
  // range checks are kNormal churn suspects either way).
  exit.kind = kindHint != 0 ? kindHint : (exitPc == startPc_ ? SideExit::kFlipResume : SideExit::kLoopEnd);
  IrRef guardRef = NewRef(IR_BOOL);
  AddNode(IR_GUARD_CMP, IR_BOOL, a, b, 0, 0.0, 0, 0, static_cast<uint32_t>(cmpOp), exit.exitId, 0, JitSlotInvalid,
          currentPc_, startCodeIndex_);
  return guardRef;
}

IrRef TraceRecorder::EmitGuardCmpFloat(IrRef a, IrRef b, IrOpcode cmpOp, size_t exitPc, uint32_t kindHint) {
  SideExit &exit = NewSideExit(startCodeIndex_, exitPc);
  exit.kind = kindHint != 0 ? kindHint : (exitPc == startPc_ ? SideExit::kFlipResume : SideExit::kLoopEnd);
  IrRef guardRef = NewRef(IR_BOOL);
  AddNode(IR_GUARD_CMP, IR_BOOL, a, b, 0, 0.0, 0, 0, static_cast<uint32_t>(cmpOp), exit.exitId, 0, JitSlotInvalid,
          currentPc_, startCodeIndex_);
  return guardRef;
}

IrRef TraceRecorder::EmitGuardNoOverflow(IrRef result, IrRef a, IrRef b) {
  SideExit &exit = NewSideExit(startCodeIndex_, currentPc_ > 0 ? currentPc_ - 1 : 0);
  IrRef guardRef = NewRef(IR_BOOL);
  AddNode(IR_GUARD_NO_OVERFLOW, IR_BOOL, a, b, 0, 0.0, 0, 0, 0, exit.exitId, 0, JitSlotInvalid, currentPc_,
          startCodeIndex_);
  return guardRef;
}

IrRef TraceRecorder::RecordSlotStackTop(JitSlotType expectedType) { return IrRef(); }

// Materialize a signed constant as an IR_INT reference (bypasses the constant
// pool — used for guard comparands like the division-by-zero check).
IrRef TraceRecorder::EmitLoadConstIntRef(int64_t value) {
  IrRef resultRef = NewRef(IR_INT);
  AddNode(IR_LOAD_CONST_INT, IR_INT, IrRef(), IrRef(), value, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
          startCodeIndex_);
  return resultRef;
}

// Materialize a double constant as an IR_FLOAT reference (guard comparand
// for the int() conversion range check).
IrRef TraceRecorder::EmitLoadConstFloatRef(double value) {
  IrRef resultRef = NewRef(IR_FLOAT);
  AddNode(IR_LOAD_CONST_FLOAT, IR_FLOAT, IrRef(), IrRef(), 0, value, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
          startCodeIndex_);
  return resultRef;
}

bool TraceRecorder::RecordArithLocal(ssize_t offset, IrOpcode intOp, IrOpcode floatOp) {
  const auto aIdx = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 16);
  const auto bIdx = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  if (aIdx >= vm_.E().frame_->vars.size() || bIdx >= vm_.E().frame_->vars.size()) {
    Abort("arith_local");
    return false;
  }
  const auto &aSlot = vm_.E().frame_->vars[aIdx];
  const auto &bSlot = vm_.E().frame_->vars[bIdx];
  if (aSlot.Type() == lang::vm::SlotInvalid || bSlot.Type() == lang::vm::SlotInvalid) {
    Abort("arith_local.2");
    return false;
  }
  JitSlotType aJitType = SlotTypeToJitSlotType(aSlot.Type());
  JitSlotType bJitType = SlotTypeToJitSlotType(bSlot.Type());
  if ((aJitType != JitSlotInt && aJitType != JitSlotFloat) || (bJitType != JitSlotInt && bJitType != JitSlotFloat)) {
    Abort("arith_local.3");
    return false;
  }
  IrRef aRef = GetOrCreateLocalRef(aIdx, aJitType);
  if (!recording_) {
    return false;
  }
  IrRef bRef = GetOrCreateLocalRef(bIdx, bJitType);
  if (!recording_) {
    return false;
  }

  IrOpcode arithOp;
  IrType resultType;
  IrRef effectiveA = aRef;
  IrRef effectiveB = bRef;

  if (aRef.type == IR_INT && bRef.type == IR_INT) {
    if (intOp == IR_DIV_INT) {
      // '/' is true division: guard the divisor against zero (the interpreter
      // re-executes the division and raises ZeroDivisionError) and record the
      // float division. The old shape recorded IR_DIV_INT with an IR_INT
      // result and stored an int into the local — silently wrong values.
      // SafeResumePc: the arith_local form reads operands from frame vars, so
      // resuming at the division's own pc needs no operand-stack traffic and
      // replays nothing; the loop-head fallback would re-run this iteration's
      // committed stores and calls.
      EmitGuardCmpInt(bRef, EmitLoadConstIntRef(0), IR_CMP_NE_INT, SafeResumePc());
      IrRef aFloat = NewRef(IR_FLOAT);
      AddNode(IR_INT_TO_FLOAT, IR_FLOAT, aRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      IrRef bFloat = NewRef(IR_FLOAT);
      AddNode(IR_INT_TO_FLOAT, IR_FLOAT, bRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      effectiveA = aFloat;
      effectiveB = bFloat;
      arithOp = IR_DIV_FLOAT;
      resultType = IR_FLOAT;
    } else {
      arithOp = intOp;
      resultType = IR_INT;
    }
  } else if (aRef.type == IR_FLOAT && bRef.type == IR_FLOAT) {
    arithOp = floatOp;
    resultType = IR_FLOAT;
  } else if (aRef.type == IR_FLOAT && bRef.type == IR_INT) {
    IrRef intToFloat = NewRef(IR_FLOAT);
    AddNode(IR_INT_TO_FLOAT, IR_FLOAT, bRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
            startCodeIndex_);
    effectiveB = intToFloat;
    arithOp = floatOp;
    resultType = IR_FLOAT;
  } else if (aRef.type == IR_INT && bRef.type == IR_FLOAT) {
    IrRef intToFloat = NewRef(IR_FLOAT);
    AddNode(IR_INT_TO_FLOAT, IR_FLOAT, aRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
            startCodeIndex_);
    effectiveA = intToFloat;
    arithOp = floatOp;
    resultType = IR_FLOAT;
  } else {
    Abort("arith_local.4");
    return false;
  }

  IrRef resultRef = NewRef(resultType);
  AddNode(arithOp, resultType, effectiveA, effectiveB, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
          startCodeIndex_);
  AddNode(IR_STORE_LOCAL, IR_VOID, resultRef, IrRef(), 0, 0.0, aIdx, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
          startCodeIndex_);
  localRefMap_.erase(aIdx);
  return true;
}

bool TraceRecorder::RecordStoreAttrImm(ssize_t offset) {
  size_t flatIdx = static_cast<size_t>(offset);
  if (vm_.CurrentStack().Size() < 2) {
    Abort("store_attr_imm");
    return false;
  }
  // Stack: [value, obj] with obj on top (compiler pushes value first, then obj)
  const auto &objSlot = vm_.CurrentStack().Back();
  const auto &valueSlot = *(vm_.CurrentStack().rbegin() + 1);
  if (objSlot.Type() != lang::vm::SlotObject || objSlot.GetObject() == nullptr) {
    Abort("store_attr_imm.2");
    return false;
  }
  auto *obj = objSlot.GetObject();
  // Inherited method with a different flat layout (multiple inheritance):
  // the interpreter remaps the index; a traced constant index would be wrong.
  if (vm_.RemapAttrFlatIdx(flatIdx, obj, vm_.E().frame_->code) != flatIdx) {
    Abort("store_attr_imm.3");
    return false;
  }
  if (obj->flatAttrs.empty() || flatIdx >= obj->flatAttrs.size()) {
    Abort("store_attr_imm.4");
    return false;
  }
  JitSlotType valJitType = SlotTypeToJitSlotType(valueSlot.Type());
  if (valJitType != JitSlotInt && valJitType != JitSlotFloat) {
    Abort("store_attr_imm.5");
    return false;
  }
  if (stackRefMap_.size() < 2) {
    Abort("store_attr_imm.6");
    return false;
  }
  // Pop obj (top) first, then value (second)
  IrRef objRef = PopStack();
  IrRef valRef = PopStack();
  // A raw IR_VOID value (a fallback call's result) cannot feed a traced attr
  // store: CompileStoreAttr has no raw-store path for attrs. Deopt-free
  // soundness — the loop stays interpreted for this shape.
  if (valRef.type != IR_INT && valRef.type != IR_FLOAT) {
    Abort("store_attr_imm.7");
    return false;
  }
  // Helper-status failure exit: the redo stub re-arms the operands and the
  // interpreter re-executes the store instruction itself, so the resume pc
  // is the store's own pc and the model stack depth there (entry + 2) must
  // match what the redo stub pushes. Deeper shapes (the store nested inside
  // a larger expression) stay untraced.
  if (stackRefMap_.size() != entryStackDepth_) {
    Abort("store_attr_imm.8");
    return false;
  }
  SideExit &statusExit = NewSideExit(startCodeIndex_, currentPc_ > 0 ? currentPc_ - 1 : 0);
  // runtimeFuncId carries the recorded receiver's class code index: the
  // store helper validates it so a re-entered trace with a different-class
  // receiver (divergent multiple-inheritance layout) redoes the store
  // interpreted with the layout remap instead of writing a wrong attr slot.
  AddNode(IR_STORE_ATTR, IR_VOID, objRef, valRef, static_cast<ssize_t>(flatIdx), 0.0, 0,
          static_cast<ssize_t>(obj->classCodeIndex), 0, statusExit.exitId, 0, JitSlotInvalid, currentPc_,
          startCodeIndex_);
  ++traceLength_;
  return true;
}

bool TraceRecorder::TryInlineMethod(const compiler::Code &calleeCode, size_t calleeCodeIndex, IrRef objRef,
                                    const std::vector<IrRef> &argRefs, const lang::vm::Slot &objSlot) {
  if (calleeCode.insts.empty() || calleeCode.insts.size() > 15) {
    return false;
  }
  // Ref-validity gate: every ref the inlined body will read or store through
  // must point at a real, already-emitted node. A ref beyond nodes_ (e.g. the
  // placeholder id race this class of bugs came from) or a non-object
  // producer for the receiver would make the compiled trace store through a
  // garbage register. Reject -> rollback -> the runtime-call fallback runs
  // the callee safely in the interpreter.
  auto IsValidReceiverRef = [this](const IrRef &ref) {
    if (ref.id == 0 || ref.id >= nodes_.size()) {
      return false;
    }
    const IrNode &def = nodes_[ref.id];
    if (def.opcode == IR_LOAD_LOCAL) {
      // The register must hold an object pointer at runtime, not a raw int
      // or float local.
      return def.expectedSlotType == JitSlotObject;
    }
    // Freshly allocated objects are pointer producers.
    if (def.opcode == IR_NEW_OBJECT) {
      return ref.type == IR_PTR;
    }
    // Method-call results are typed IR_INT by the fallback and would need a
    // sign-extend that corrupts a pointer — do not inline stores through them.
    return false;
  };
  if (!IsValidReceiverRef(objRef)) {
    return false;
  }
  for (const IrRef &ar : argRefs) {
    if (ar.id == 0 || ar.id >= nodes_.size()) {
      return false;
    }
    const IrNode &def = nodes_[ar.id];
    // Arguments feed arithmetic and stores inside the body: only value
    // producers (constants, loads, pure arithmetic) are sound. A call result
    // would need its own type guard; leave those to the runtime fallback.
    if (def.opcode == IR_CALL_METHOD_RUNTIME) {
      return false;
    }
  }
  for (const auto &inst : calleeCode.insts) {
    switch (inst.inst) {
      case Inst_LoadLocal:
      case Inst_LoadConst:
      case Inst_LoadAttr:
      case Inst_LoadAttrImm:
      case Inst_LoadLocalAttrImm:
      case Inst_StoreAttr:
      case Inst_StoreAttrImm:
      case Inst_LoadLocalStoreAttrImm:
      case Inst_ReturnVal:
      case Inst_LoadAttrReturn:
      case Inst_LoadLocalReturn:
      case Inst_BinaryAddReturn:
      case Inst_BinaryAdd:
      case Inst_BinarySub:
      case Inst_BinaryMul:
      case Inst_BinaryDiv:
      case Inst_BinaryAddInt:
      case Inst_BinarySubInt:
      case Inst_BinaryMulInt:
      case Inst_BinaryAddConst:
      case Inst_BinarySubConst:
      case Inst_BinaryMulConst:
      case Inst_BinaryDivConst:
      case Inst_BinaryMulConstInt:
      case Inst_BinaryDivConstInt:
        break;
      default:
        return false;
    }
  }
  std::unordered_map<uint32_t, IrRef> calleeLocals;
  calleeLocals[0] = objRef;
  for (size_t i = 0; i < argRefs.size(); ++i) {
    calleeLocals[static_cast<uint32_t>(i + 1)] = argRefs[i];
  }
  std::vector<IrRef> calleeStack;
  auto *objPtr = objSlot.GetObject();
  for (size_t pc = 0; pc < calleeCode.insts.size(); ++pc) {
    if (traceLength_ >= maxTraceLength_) {
      return false;
    }
    const auto &inst = calleeCode.insts[pc];
    ssize_t offset = inst.offset;
    switch (inst.inst) {
      case Inst_LoadLocal: {
        uint32_t varIdx = static_cast<uint32_t>(offset);
        auto it = calleeLocals.find(varIdx);
        if (it == calleeLocals.end()) {
          return false;
        }
        calleeStack.push_back(it->second);
        ++traceLength_;
        break;
      }
      case Inst_LoadConst: {
        if (offset < 0 || static_cast<size_t>(offset) >= calleeCode.constants.size()) {
          return false;
        }
        const auto &cons = calleeCode.constants[offset];
        if (cons.type == ConstType_int) {
          IrRef r = NewRef(IR_INT);
          AddNode(IR_LOAD_CONST_INT, IR_INT, IrRef(), IrRef(), cons.value.int_, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid,
                  currentPc_, startCodeIndex_);
          calleeStack.push_back(r);
        } else if (cons.type == ConstType_float) {
          IrRef r = NewRef(IR_FLOAT);
          AddNode(IR_LOAD_CONST_FLOAT, IR_FLOAT, IrRef(), IrRef(), 0, cons.value.float_, 0, 0, 0, 0, 0, JitSlotInvalid,
                  currentPc_, startCodeIndex_);
          calleeStack.push_back(r);
        } else {
          return false;
        }
        ++traceLength_;
        break;
      }
      case Inst_LoadAttr:
      case Inst_LoadAttrImm:
      case Inst_LoadAttrReturn: {
        size_t flatIdx;
        if (inst.inst == Inst_LoadAttr) {
          auto *flatVal = calleeCode.symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
          if (flatVal == nullptr) {
            return false;
          }
          flatIdx = *flatVal;
        } else {
          flatIdx = static_cast<size_t>(offset);
        }
        if (calleeStack.empty()) {
          return false;
        }
        IrRef obj = calleeStack.back();
        calleeStack.pop_back();
        // Only allow attribute access on self (objRef) — nested attr chains
        // (self.foo.bar) would check the wrong object's flatAttrs for type.
        if (obj.id != objRef.id) {
          return false;
        }
        if (objPtr == nullptr || flatIdx >= objPtr->flatAttrs.size()) {
          return false;
        }
        // Layout differs from the callee's own class (multiple inheritance):
        // fall back to a runtime call, the interpreter applies the remap.
        if (vm_.RemapAttrFlatIdx(flatIdx, objPtr, calleeCodeIndex) != flatIdx) {
          return false;
        }
        const auto &attrSlot = objPtr->flatAttrs[flatIdx];
        JitSlotType attrJitType = SlotTypeToJitSlotType(attrSlot.Type());
        if (attrJitType != JitSlotInt && attrJitType != JitSlotFloat) {
          return false;
        }
        IrType resultType = (attrJitType == JitSlotInt) ? IR_INT : IR_FLOAT;
        IrRef resultRef = NewRef(resultType);
        // Float attr loads carry a real side exit: the load helper rejects
        // non-double slots (e.g. the attr became a heap-boxed int64 since
        // recording) and the compiler's status check deopts through it.
        // Resume pc mirrors the type-guard convention (currentPc_ - 1):
        // re-execute the load itself so the pushed value is produced.
        // Int and float attr loads both carry a real side exit: the load
        // helper validates the slot type (int/inline-int64-box vs double) and
        // the compiled check turns a non-zero status into a deopt.
        uint32_t attrExitId = NewSideExit(startCodeIndex_, SafeResumePc()).exitId;
        AddNode(IR_LOAD_ATTR, resultType, obj, IrRef(), static_cast<ssize_t>(flatIdx), 0.0, 0,
                static_cast<ssize_t>(objPtr->classCodeIndex), 0, attrExitId, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        if (inst.inst == Inst_LoadAttrReturn) {
          PushStack(resultRef);
          ++traceLength_;
          return true;
        }
        calleeStack.push_back(resultRef);
        ++traceLength_;
        break;
      }
      case Inst_LoadLocalAttrImm: {
        uint32_t localOffset = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 24);
        uint32_t flatIdx = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFFFULL);
        auto it = calleeLocals.find(localOffset);
        if (it == calleeLocals.end()) {
          return false;
        }
        IrRef obj = it->second;
        if (obj.id != objRef.id) {
          return false;
        }
        if (objPtr == nullptr || flatIdx >= objPtr->flatAttrs.size()) {
          return false;
        }
        // Layout differs from the callee's own class (multiple inheritance):
        // fall back to a runtime call, the interpreter applies the remap.
        if (vm_.RemapAttrFlatIdx(flatIdx, objPtr, calleeCodeIndex) != flatIdx) {
          return false;
        }
        const auto &attrSlot = objPtr->flatAttrs[flatIdx];
        JitSlotType attrJitType = SlotTypeToJitSlotType(attrSlot.Type());
        if (attrJitType != JitSlotInt && attrJitType != JitSlotFloat) {
          return false;
        }
        IrType resultType = (attrJitType == JitSlotInt) ? IR_INT : IR_FLOAT;
        IrRef resultRef = NewRef(resultType);
        // Float attr loads carry a real side exit: the load helper rejects
        // non-double slots (e.g. the attr became a heap-boxed int64 since
        // recording) and the compiler's status check deopts through it.
        // Resume pc mirrors the type-guard convention (currentPc_ - 1):
        // re-execute the load itself so the pushed value is produced.
        // Int and float attr loads both carry a real side exit: the load
        // helper validates the slot type (int/inline-int64-box vs double) and
        // the compiled check turns a non-zero status into a deopt.
        uint32_t attrExitId = NewSideExit(startCodeIndex_, SafeResumePc()).exitId;
        AddNode(IR_LOAD_ATTR, resultType, obj, IrRef(), static_cast<ssize_t>(flatIdx), 0.0, 0,
                static_cast<ssize_t>(objPtr->classCodeIndex), 0, attrExitId, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        calleeStack.push_back(resultRef);
        ++traceLength_;
        break;
      }
      case Inst_LoadLocalStoreAttrImm: {
        uint32_t localOffset = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 24);
        uint32_t flatIdx = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFFFULL);
        auto it = calleeLocals.find(localOffset);
        if (it == calleeLocals.end()) {
          return false;
        }
        IrRef obj = it->second;
        if (obj.id != objRef.id) {
          return false;
        }
        if (objPtr == nullptr || flatIdx >= objPtr->flatAttrs.size()) {
          return false;
        }
        // Layout differs from the callee's own class (multiple inheritance):
        // fall back to a runtime call, the interpreter applies the remap.
        if (vm_.RemapAttrFlatIdx(flatIdx, objPtr, calleeCodeIndex) != flatIdx) {
          return false;
        }
        if (calleeStack.empty()) {
          return false;
        }
        IrRef val = calleeStack.back();
        calleeStack.pop_back();
        if (val.type != IR_INT && val.type != IR_FLOAT) {
          return false;
        }
        AddNode(IR_STORE_ATTR, IR_VOID, obj, val, static_cast<ssize_t>(flatIdx), 0.0, 0,
                static_cast<ssize_t>(objPtr->classCodeIndex), 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
        ++traceLength_;
        break;
      }
      case Inst_StoreAttr:
      case Inst_StoreAttrImm: {
        size_t flatIdx;
        if (inst.inst == Inst_StoreAttr) {
          auto *flatVal = calleeCode.symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
          if (flatVal == nullptr) {
            return false;
          }
          flatIdx = *flatVal;
        } else {
          flatIdx = static_cast<size_t>(offset);
        }
        if (calleeStack.size() < 2) {
          return false;
        }
        // Stack: [value, obj] with obj on top (compiler pushes value first, then obj)
        IrRef obj = calleeStack.back();
        calleeStack.pop_back();
        IrRef val = calleeStack.back();
        calleeStack.pop_back();
        // Only allow attribute store on self (same reasoning as LoadAttr)
        if (obj.id != objRef.id) {
          return false;
        }
        // Layout differs from the callee's own class (multiple inheritance):
        // fall back to a runtime call, the interpreter applies the remap.
        if (vm_.RemapAttrFlatIdx(flatIdx, objPtr, calleeCodeIndex) != flatIdx) {
          return false;
        }
        // Value must be int or float (mirrors RecordStoreAttrImm check)
        if (val.type != IR_INT && val.type != IR_FLOAT) {
          return false;
        }
        AddNode(IR_STORE_ATTR, IR_VOID, obj, val, static_cast<ssize_t>(flatIdx), 0.0, 0,
                static_cast<ssize_t>(objPtr->classCodeIndex), 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
        ++traceLength_;
        break;
      }
      case Inst_BinaryAddReturn:
      case Inst_BinaryAdd:
      case Inst_BinarySub:
      case Inst_BinaryMul:
      case Inst_BinaryDiv:
      case Inst_BinaryAddInt:
      case Inst_BinarySubInt:
      case Inst_BinaryMulInt: {
        if (calleeStack.size() < 2) {
          return false;
        }
        IrRef rhs = calleeStack.back();
        calleeStack.pop_back();
        IrRef lhs = calleeStack.back();
        calleeStack.pop_back();
        IrOpcode intOp, floatOp;
        if (inst.inst == Inst_BinaryAdd || inst.inst == Inst_BinaryAddInt || inst.inst == Inst_BinaryAddReturn) {
          intOp = IR_ADD_INT;
          floatOp = IR_ADD_FLOAT;
        } else if (inst.inst == Inst_BinarySub || inst.inst == Inst_BinarySubInt) {
          intOp = IR_SUB_INT;
          floatOp = IR_SUB_FLOAT;
        } else if (inst.inst == Inst_BinaryMul || inst.inst == Inst_BinaryMulInt) {
          intOp = IR_MUL_INT;
          floatOp = IR_MUL_FLOAT;
        } else {
          intOp = IR_DIV_INT;
          floatOp = IR_DIV_FLOAT;
        }
        IrRef effectiveLhs = lhs;
        IrRef effectiveRhs = rhs;
        IrType resultType;
        IrOpcode op;
        if (lhs.type == IR_INT && rhs.type == IR_INT) {
          if (intOp == IR_DIV_INT) {
            // '/' is true division: guard the divisor against zero and convert
            // both operands to float. The old IR_DIV_INT-with-IR_FLOAT-result
            // shape aborted at compile time (register-class mismatch).
            // SafeResumePc: a commit-free inlined callee resumes at the call's
            // own pc (the interpreter re-runs the callee, which raises); a
            // callee with a pre-guard commit blocks the walk and falls back to
            // the loop head, the pre-existing replay-prone convention.
            EmitGuardCmpInt(rhs, EmitLoadConstIntRef(0), IR_CMP_NE_INT, SafeResumePc());
            IrRef lhsFloat = NewRef(IR_FLOAT);
            AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhs, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                    startCodeIndex_);
            IrRef rhsFloat = NewRef(IR_FLOAT);
            AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhs, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                    startCodeIndex_);
            effectiveLhs = lhsFloat;
            effectiveRhs = rhsFloat;
            op = IR_DIV_FLOAT;
            resultType = IR_FLOAT;
          } else {
            op = intOp;
            resultType = IR_INT;
          }
        } else if (lhs.type == IR_FLOAT && rhs.type == IR_FLOAT) {
          op = floatOp;
          resultType = IR_FLOAT;
        } else if (lhs.type == IR_FLOAT && rhs.type == IR_INT) {
          IrRef conv = NewRef(IR_FLOAT);
          AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhs, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                  startCodeIndex_);
          effectiveRhs = conv;
          op = floatOp;
          resultType = IR_FLOAT;
        } else if (lhs.type == IR_INT && rhs.type == IR_FLOAT) {
          IrRef conv = NewRef(IR_FLOAT);
          AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhs, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                  startCodeIndex_);
          effectiveLhs = conv;
          op = floatOp;
          resultType = IR_FLOAT;
        } else {
          return false;
        }
        IrRef resultRef = NewRef(resultType);
        AddNode(op, resultType, effectiveLhs, effectiveRhs, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        if (inst.inst == Inst_BinaryAddReturn) {
          // Fused add+return: the sum IS the callee's result.
          PushStack(resultRef);
          ++traceLength_;
          return true;
        }
        calleeStack.push_back(resultRef);
        ++traceLength_;
        break;
      }
      case Inst_LoadLocalReturn: {
        uint32_t varIdx = static_cast<uint32_t>(offset);
        auto it = calleeLocals.find(varIdx);
        if (it == calleeLocals.end()) {
          return false;
        }
        PushStack(it->second);
        ++traceLength_;
        return true;
      }
      case Inst_ReturnVal: {
        if (calleeStack.empty()) {
          // Void method (no return value): push a placeholder ref for the
          // caller's PopTop. The placeholder is a REAL node (a raw void-slot
          // constant, kTagMisc|kSubVoid), not a bare NewRef: a nodeless ref id
          // would be reused by the next node recorded, and if the void result
          // is ever consumed (e.g. `x = obj.VoidMethod()`) the IR would
          // reference whichever node later claimed that id — a garbage
          // register at runtime. The node carries the FULL raw void-slot bits
          // so a consumed result stores exactly what the interpreter stores
          // (Slot::Void()) — the old const-int-0 placeholder made x an int 0
          // under the JIT and void under the interpreter.
          IrRef voidRef = NewRef(IR_VOID);
          AddNode(IR_LOAD_CONST_VOID, IR_VOID, IrRef(), IrRef(), static_cast<int64_t>(lang::vm::Slot::Void().data_),
                  0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
          PushStack(voidRef);
          ++traceLength_;
          return true;
        }
        IrRef resultRef = calleeStack.back();
        PushStack(resultRef);
        ++traceLength_;
        return true;
      }
      case Inst_BinaryAddConst:
      case Inst_BinarySubConst:
      case Inst_BinaryMulConst:
      case Inst_BinaryDivConst:
      case Inst_BinaryMulConstInt:
      case Inst_BinaryDivConstInt: {
        uint32_t constIndex = static_cast<uint32_t>(offset);
        if (constIndex >= calleeCode.constants.size()) {
          return false;
        }
        if (calleeStack.empty()) {
          return false;
        }
        IrRef lhs = calleeStack.back();
        calleeStack.pop_back();
        const auto &cons = calleeCode.constants[constIndex];
        // Resolve the constant to an SSA ref
        IrRef rhs;
        if (cons.type == ConstType_int) {
          rhs = NewRef(IR_INT);
          AddNode(IR_LOAD_CONST_INT, IR_INT, IrRef(), IrRef(), cons.value.int_, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid,
                  currentPc_, startCodeIndex_);
        } else if (cons.type == ConstType_float) {
          rhs = NewRef(IR_FLOAT);
          AddNode(IR_LOAD_CONST_FLOAT, IR_FLOAT, IrRef(), IrRef(), 0, cons.value.float_, 0, 0, 0, 0, 0, JitSlotInvalid,
                  currentPc_, startCodeIndex_);
        } else {
          return false;
        }
        IrOpcode intOp, floatOp;
        if (inst.inst == Inst_BinaryAddConst) {
          intOp = IR_ADD_INT;
          floatOp = IR_ADD_FLOAT;
        } else if (inst.inst == Inst_BinarySubConst) {
          intOp = IR_SUB_INT;
          floatOp = IR_SUB_FLOAT;
        } else if (inst.inst == Inst_BinaryMulConst || inst.inst == Inst_BinaryMulConstInt) {
          intOp = IR_MUL_INT;
          floatOp = IR_MUL_FLOAT;
        } else {
          intOp = IR_DIV_INT;
          floatOp = IR_DIV_FLOAT;
        }
        IrRef effectiveLhs = lhs;
        IrRef effectiveRhs = rhs;
        IrType resultType;
        IrOpcode op;
        if (lhs.type == IR_INT && rhs.type == IR_INT) {
          if (intOp == IR_DIV_INT) {
            // '/' is true division: convert both operands to float. Recording
            // IR_DIV_INT with an IR_FLOAT result type (the old shape) aborts in
            // the compiler — the result register class and the consumer's
            // register class disagree.
            IrRef lhsFloat = NewRef(IR_FLOAT);
            AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhs, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                    startCodeIndex_);
            IrRef rhsFloat = NewRef(IR_FLOAT);
            AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhs, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                    startCodeIndex_);
            effectiveLhs = lhsFloat;
            effectiveRhs = rhsFloat;
            op = IR_DIV_FLOAT;
            resultType = IR_FLOAT;
          } else {
            op = intOp;
            resultType = IR_INT;
          }
        } else if (lhs.type == IR_FLOAT && rhs.type == IR_FLOAT) {
          op = floatOp;
          resultType = IR_FLOAT;
        } else if (lhs.type == IR_FLOAT && rhs.type == IR_INT) {
          IrRef conv = NewRef(IR_FLOAT);
          AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhs, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                  startCodeIndex_);
          effectiveRhs = conv;
          op = floatOp;
          resultType = IR_FLOAT;
        } else if (lhs.type == IR_INT && rhs.type == IR_FLOAT) {
          IrRef conv = NewRef(IR_FLOAT);
          AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhs, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                  startCodeIndex_);
          effectiveLhs = conv;
          op = floatOp;
          resultType = IR_FLOAT;
        } else {
          return false;
        }
        IrRef resultRef = NewRef(resultType);
        AddNode(op, resultType, effectiveLhs, effectiveRhs, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        calleeStack.push_back(resultRef);
        ++traceLength_;
        break;
      }
      default:
        return false;
    }
  }
  return false;
}

bool TraceRecorder::RecordInstruction(const InstCall &inst, ssize_t offset) {
  if (!recording_) {
    return false;
  }
  const bool ok = RecordInstructionImpl(inst, offset);
  if (ok && consumedOperandReused_) {
    Abort("load_subscript.consumed_operand");
    return false;
  }
  return ok;
}

bool TraceRecorder::RecordInstructionImpl(const InstCall &inst, ssize_t offset) {
  if (!recording_) {
    return false;
  }

  if (vm_.E().currentCoro_ != boundCoro_) {
    // A different coroutine is executing on this recorder (the bound one
    // yielded mid-recording and the worker popped another one, or the bound
    // one migrated to another worker). The open trace can no longer observe
    // a contiguous instruction stream of its own loop - abort it. This is
    // environmental, not a loop-shape problem: allow the loop to re-record.
    abortBanWorthy_ = false;
    Abort("record_prologue");
    return false;
  }

  if (traceLength_ >= maxTraceLength_) {
    Abort("record_prologue.2");
    return false;
  }

  // Callee-skip (frame-depth based): instructions observed while the
  // interpreter runs a called method's frame (E().frameDepth_ > entry) belong to
  // the callee and are skipped without recording. This replaces the old
  // opcode-pattern skip counter, which desynced whenever a callee lacked a
  // Return-type terminator the counter expected (void methods), pushed no
  // frame at all (native callees it still counted), or pushed a frame it did
  // not count (CallDirect / tail-call reuse) — swallowing caller bytecode or
  // resuming mid-callee and mis-tracking the virtual stack.
  if (vm_.E().frameDepth_ != entryFrameDepth_ || vm_.E().frame_->code != startCodeIndex_) {
    if (vm_.E().frameDepth_ < entryFrameDepth_ || ++skipInstrCount_ > kMaxSkipInstrs) {
      // The entry frame returned mid-trace (its loop can no longer close) or
      // a runaway skip was detected — recording can no longer produce a
      // sound trace.
      Abort("record_prologue.3");
      return false;
    }
    return true;
  }
  skipInstrCount_ = 0;

  currentPc_ = vm_.E().frame_->pc;

  // PC-continuity check: the bound coroutine must never have executed
  // instructions elsewhere between two recorded instructions. A slice
  // boundary can migrate the coroutine to another worker (stress does this
  // constantly) and back mid-loop; the instructions it ran there were not
  // recorded, so the resumed pc is NOT where the recorded stream continues.
  // Closing over such a gap splices statements out of the compiled loop -
  // observed as a trace whose body lost its increment (the worker spun in
  // the loop condition forever, with the GUARD_CMP closure gate satisfied).
  // Two continuations are legal: the recorder's expected next pc (the
  // fall-through, or a taken-branch target the recorder itself followed)
  // and the same pc again (a yielding instruction rewinds and re-dispatches;
  // pure instructions are idempotent and calls abort the recording). Any
  // other pc is environmental: abort without banning the loop head.
  if (!recInsts_.empty()) {
    const size_t ownPc = currentPc_ - 1;
    const bool samePc = ownPc == recInsts_.back().pc;
    const bool atExpected = hasExpectedNext_ && ownPc == expectedNextPc_;
    if (!samePc && !atExpected) {
      abortBanWorthy_ = false;
      Abort("record_prologue.4");
      return false;
    }
  }

  // Per-instruction stream entry for SafeResumePc. currentPc_ is the
  // instruction's own bytecode pc plus one (the dispatch loop pre-increments
  // E().frame_->pc), so the recorded pc is currentPc_ - 1.
  recInsts_.push_back({currentPc_ - 1, stackRefMap_.size(), nodes_.size()});
  // Default continuation: the fall-through. Branching instruction cases
  // override this when the recording followed the branch.
  expectedNextPc_ = currentPc_;
  hasExpectedNext_ = true;

  const auto &code = vm_.codes_[vm_.E().frame_->code];

  switch (inst.inst) {
    case Inst_ClearSlot: {
      // Block-exit GC hint on the slot of an ended binding: no value flows, so the
      // trace records an IR_NOP (the trace compiler emits nothing for it --
      // a traced iteration may skip the clear; the slot is unreachable from
      // user code either way).
      AddNode(IR_NOP, IR_VOID, IrRef(), IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      ++traceLength_;
      return true;
    }
    case Inst_LoadConst: {
      ssize_t constIndex = offset;
      if (constIndex < 0 || static_cast<size_t>(constIndex) >= code.constants.size()) {
        Abort("load_const");
        return false;
      }
      const auto &cons = code.constants[constIndex];
      IrRef resultRef;
      if (cons.type == ConstType_int) {
        resultRef = NewRef(IR_INT);
        AddNode(IR_LOAD_CONST_INT, IR_INT, IrRef(), IrRef(), cons.value.int_, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid,
                currentPc_, startCodeIndex_);
      } else if (cons.type == ConstType_float) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_LOAD_CONST_FLOAT, IR_FLOAT, IrRef(), IrRef(), 0, cons.value.float_, 0, 0, 0, 0, 0, JitSlotInvalid,
                currentPc_, startCodeIndex_);
      } else {
        Abort("load_const.2");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_LoadLocal: {
      uint32_t varIndex = static_cast<uint32_t>(offset);
      if (varIndex >= vm_.E().frame_->vars.size()) {
        Abort("load_local");
        return false;
      }
      const auto &slot = vm_.E().frame_->vars[varIndex];
      if (slot.Type() == lang::vm::SlotInvalid) {
        Abort("load_local.2");
        return false;
      }
      JitSlotType expectedType = SlotTypeToJitSlotType(slot.Type());
      if (expectedType != JitSlotInt && expectedType != JitSlotFloat && expectedType != JitSlotObject &&
          expectedType != JitSlotString) {
        Abort("load_local.3");
        return false;
      }
      IrRef resultRef = GetOrCreateLocalRef(varIndex, expectedType);
      if (!recording_) {
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_StoreLocal:
    case Inst_StoreLocalFast: {
      uint32_t varIndex = static_cast<uint32_t>(offset);
      if (stackRefMap_.empty()) {
        Abort("store_local_fast");
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort("store_local_fast.2");
        return false;
      }
      IrRef valueRef = PopStack();
      AddNode(IR_STORE_LOCAL, IR_VOID, valueRef, IrRef(), 0, 0.0, varIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      // Forward typed provenance: after a store the local's value IS the
      // stored ref (sound SSA - the store commits exactly that value). The
      // string-equality compare relies on this to see the interned-char
      // load as c's provenance across the assignment. IR_VOID (raw fallback
      // bits) stays erased: the value's runtime type is unknowable.
      if (valueRef.type != IR_VOID) {
        localRefMap_[varIndex] = valueRef;
      } else {
        localRefMap_.erase(varIndex);
      }
      ++traceLength_;
      return true;
    }

    case Inst_BinaryAdd:
    case Inst_BinaryAddInt: {
      if (stackRefMap_.size() < 2) {
        Abort("binary_add_int");
        return false;
      }
      IrRef rhsRef = PopStack();
      IrRef lhsRef = PopStack();

      IrRef resultRef;
      if (lhsRef.type == IR_INT && rhsRef.type == IR_INT) {
        resultRef = NewRef(IR_INT);
        AddNode(IR_ADD_INT, IR_INT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_FLOAT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_ADD_FLOAT, IR_FLOAT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_INT && rhsRef.type == IR_FLOAT) {
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_ADD_FLOAT, IR_FLOAT, lhsFloat, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_INT) {
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_ADD_FLOAT, IR_FLOAT, lhsRef, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else {
        Abort("binary_add_int.2");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_BinarySub:
    case Inst_BinarySubInt: {
      if (stackRefMap_.size() < 2) {
        Abort("binary_sub_int");
        return false;
      }
      IrRef rhsRef = PopStack();
      IrRef lhsRef = PopStack();

      IrRef resultRef;
      if (lhsRef.type == IR_INT && rhsRef.type == IR_INT) {
        resultRef = NewRef(IR_INT);
        AddNode(IR_SUB_INT, IR_INT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_FLOAT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_SUB_FLOAT, IR_FLOAT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_INT && rhsRef.type == IR_FLOAT) {
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_SUB_FLOAT, IR_FLOAT, lhsFloat, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_INT) {
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_SUB_FLOAT, IR_FLOAT, lhsRef, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else {
        Abort("binary_sub_int.2");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_BinaryMul:
    case Inst_BinaryMulInt: {
      if (stackRefMap_.size() < 2) {
        Abort("binary_mul_int");
        return false;
      }
      IrRef rhsRef = PopStack();
      IrRef lhsRef = PopStack();

      IrRef resultRef;
      if (lhsRef.type == IR_INT && rhsRef.type == IR_INT) {
        resultRef = NewRef(IR_INT);
        AddNode(IR_MUL_INT, IR_INT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_FLOAT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_MUL_FLOAT, IR_FLOAT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_INT && rhsRef.type == IR_FLOAT) {
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_MUL_FLOAT, IR_FLOAT, lhsFloat, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_INT) {
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_MUL_FLOAT, IR_FLOAT, lhsRef, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else {
        Abort("binary_mul_int.2");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_BinaryDiv: {
      if (stackRefMap_.size() < 2) {
        Abort("binary_div");
        return false;
      }
      IrRef rhsRef = PopStack();
      IrRef lhsRef = PopStack();

      IrRef resultRef;
      if (lhsRef.type == IR_INT && rhsRef.type == IR_INT) {
        // ALang '/' is true division: int/int yields a float. Guard the
        // divisor against zero (side exit -> the interpreter re-executes the
        // division and raises ZeroDivisionError; a compiled FDIV would
        // silently produce inf) and convert both operands to float.
        EmitGuardCmpInt(rhsRef, EmitLoadConstIntRef(0), IR_CMP_NE_INT, SafeResumePc());
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_DIV_FLOAT, IR_FLOAT, lhsFloat, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_FLOAT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_DIV_FLOAT, IR_FLOAT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_INT && rhsRef.type == IR_FLOAT) {
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_DIV_FLOAT, IR_FLOAT, lhsFloat, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_INT) {
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_DIV_FLOAT, IR_FLOAT, lhsRef, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else {
        Abort("binary_div.2");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_BinaryMod:
    case Inst_BinaryModInt: {
      if (stackRefMap_.size() < 2) {
        Abort("binary_mod_int");
        return false;
      }
      IrRef rhsRef = PopStack();
      IrRef lhsRef = PopStack();

      IrRef resultRef;
      if (lhsRef.type == IR_INT && rhsRef.type == IR_INT) {
        // Compiled sdiv/idiv has no zero trap on arm64 (returns garbage) and
        // raises SIGFPE on x86 — the interpreter must re-execute the modulo
        // to raise ZeroDivisionError. (INT64_MIN % -1 cannot occur here: the
        // JitSlotInt type guards keep every IR_INT value inside the inline
        // Int47 range.)
        EmitGuardCmpInt(rhsRef, EmitLoadConstIntRef(0), IR_CMP_NE_INT, SafeResumePc());
        resultRef = NewRef(IR_INT);
        AddNode(IR_MOD_INT, IR_INT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_FLOAT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_MOD_FLOAT, IR_FLOAT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_INT && rhsRef.type == IR_FLOAT) {
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_MOD_FLOAT, IR_FLOAT, lhsFloat, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_INT) {
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, rhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_MOD_FLOAT, IR_FLOAT, lhsRef, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else {
        Abort("binary_mod_int.2");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_BinaryAddConst: {
      uint32_t constIndex = static_cast<uint32_t>(offset);
      if (constIndex >= code.constants.size()) {
        Abort("binary_add_const");
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort("binary_add_const.2");
        return false;
      }
      IrRef lhsRef = PopStack();

      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      IrRef resultRef;
      if (lhsRef.type == IR_INT && constRef.type == IR_INT) {
        resultRef = NewRef(IR_INT);
        AddNode(IR_ADD_INT, IR_INT, lhsRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && constRef.type == IR_FLOAT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_ADD_FLOAT, IR_FLOAT, lhsRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_INT && constRef.type == IR_FLOAT) {
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_ADD_FLOAT, IR_FLOAT, lhsFloat, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && constRef.type == IR_INT) {
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, constRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_ADD_FLOAT, IR_FLOAT, lhsRef, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else {
        Abort("binary_add_const.3");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_BinarySubConst: {
      uint32_t constIndex = static_cast<uint32_t>(offset);
      if (constIndex >= code.constants.size()) {
        Abort("binary_sub_const");
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort("binary_sub_const.2");
        return false;
      }
      IrRef lhsRef = PopStack();

      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      IrRef resultRef;
      if (lhsRef.type == IR_INT && constRef.type == IR_INT) {
        resultRef = NewRef(IR_INT);
        AddNode(IR_SUB_INT, IR_INT, lhsRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && constRef.type == IR_FLOAT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_SUB_FLOAT, IR_FLOAT, lhsRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_INT && constRef.type == IR_FLOAT) {
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_SUB_FLOAT, IR_FLOAT, lhsFloat, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && constRef.type == IR_INT) {
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, constRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_SUB_FLOAT, IR_FLOAT, lhsRef, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else {
        Abort("binary_sub_const.3");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_BinaryMulConst:
    case Inst_BinaryMulConstInt: {
      uint32_t constIndex = static_cast<uint32_t>(offset);
      if (constIndex >= code.constants.size()) {
        Abort("binary_mul_const_int");
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort("binary_mul_const_int.2");
        return false;
      }
      IrRef lhsRef = PopStack();

      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      IrRef resultRef;
      if (lhsRef.type == IR_INT && constRef.type == IR_INT) {
        resultRef = NewRef(IR_INT);
        AddNode(IR_MUL_INT, IR_INT, lhsRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && constRef.type == IR_FLOAT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_MUL_FLOAT, IR_FLOAT, lhsRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_INT && constRef.type == IR_FLOAT) {
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_MUL_FLOAT, IR_FLOAT, lhsFloat, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && constRef.type == IR_INT) {
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, constRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_MUL_FLOAT, IR_FLOAT, lhsRef, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else {
        Abort("binary_mul_const_int.3");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_BinaryDivConst:
    case Inst_BinaryDivConstInt: {
      uint32_t constIndex = static_cast<uint32_t>(offset);
      if (constIndex >= code.constants.size()) {
        Abort("binary_div_const_int");
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort("binary_div_const_int.2");
        return false;
      }
      IrRef lhsRef = PopStack();

      const auto &cons = code.constants[constIndex];
      // A constant zero divisor throws on the first interpreted iteration and
      // never reaches recording — treat the loop as untraceable.
      if ((cons.type == ConstType_int && cons.value.int_ == 0) ||
          (cons.type == ConstType_float && cons.value.float_ == 0.0)) {
        Abort("binary_div_const_int.3");
        return false;
      }
      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      IrRef resultRef;
      if (lhsRef.type == IR_INT && constRef.type == IR_INT) {
        // '/' is true division: convert both operands to float (the const
        // divisor is checked against zero above, so no runtime guard is
        // needed).
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        IrRef constFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, constRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_DIV_FLOAT, IR_FLOAT, lhsFloat, constFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && constRef.type == IR_FLOAT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_DIV_FLOAT, IR_FLOAT, lhsRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_INT && constRef.type == IR_FLOAT) {
        IrRef lhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, lhsRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_DIV_FLOAT, IR_FLOAT, lhsFloat, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else if (lhsRef.type == IR_FLOAT && constRef.type == IR_INT) {
        IrRef rhsFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, constRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_DIV_FLOAT, IR_FLOAT, lhsRef, rhsFloat, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
      } else {
        Abort("binary_div_const_int.4");
        return false;
      }
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_CompareJumpFalse: {
      ssize_t compareOp = offset >> 32;
      if (stackRefMap_.size() < 2) {
        Abort("compare_jump_false");
        return false;
      }
      // Peek at the VM stack to evaluate the comparison at recording time.
      // The VM has not yet executed this instruction, so both operands are
      // still on the stack: rhs on top, lhs second from top.
      const auto &rhsSlot = vm_.CurrentStack().Back();
      const auto &lhsSlot = *(vm_.CurrentStack().rbegin() + 1);
      IrRef rhsRef = PopStack();
      IrRef lhsRef = PopStack();

      if (lhsRef.type == IR_INT && rhsRef.type == IR_INT) {
        IrOpcode cmpOp = CompareOpToIrCmpInt(compareOp);
        if (cmpOp == IR_NOP) {
          Abort("compare_jump_false.2");
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(offset & 0xFFFFFFFFLL);
        bool recordedTrue =
          lhsSlot.IsInt() && rhsSlot.IsInt() && EvalIntCompare(lhsSlot.GetInt(), rhsSlot.GetInt(), compareOp);
        // CompareJumpFalse jumps when the comparison is FALSE. If the
        // recording took the jump (recordedTrue == false), the trace
        // follows the jump path (body skipped). The guard must fire when
        // the condition flips to TRUE (body should execute): emit the
        // inverted cmpOp with exitPc = the fall-through instruction — the
        // runtime would NOT have jumped, so the interpreter must resume on
        // the then-path. NOTE: currentPc_ is the compare's own bytecode pc
        // plus one (the dispatch loop pre-increments E().frame_->pc), so
        // currentPc_ IS the fall-through. The fall-through's bytecode stack
        // depth equals the loop-head depth (the compare consumed its two
        // virtual operands), and nothing the compiled trace committed
        // before the compare is re-executed — resuming at startPc_ instead
        // would replay every committed statement between the loop head and
        // the compare (observed: a fallback call's counter increment
        // applied twice). If the recording fell through (recordedTrue ==
        // true), emit the original cmpOp with exitPc = jumpTarget (the
        // post-body target): the compiled trace has run the then-path, and
        // a flip means the runtime jumps — the jump target is where the
        // interpreter would be, with nothing replayed.
        if (recordedTrue) {
          EmitGuardCmpInt(lhsRef, rhsRef, cmpOp, jumpTarget);
        } else {
          EmitGuardCmpInt(lhsRef, rhsRef, InvertIrCmpInt(cmpOp), currentPc_);
        }
        // The recording followed one path of this branch: the next recorded
        // instruction must land on it (the jump target when the recording
        // took the jump, the fall-through otherwise - already the default).
        if (!recordedTrue) {
          expectedNextPc_ = jumpTarget;
          hasExpectedNext_ = true;
        }
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_FLOAT) {
        IrOpcode cmpOp = CompareOpToIrCmpFloat(compareOp);
        if (cmpOp == IR_NOP) {
          Abort("compare_jump_false.3");
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(offset & 0xFFFFFFFFLL);
        bool recordedTrue = lhsSlot.IsDouble() && rhsSlot.IsDouble() &&
                            EvalFloatCompare(lhsSlot.GetFloat(), rhsSlot.GetFloat(), compareOp);
        if (recordedTrue) {
          EmitGuardCmpFloat(lhsRef, rhsRef, cmpOp, jumpTarget);
        } else {
          EmitGuardCmpFloat(lhsRef, rhsRef, InvertIrCmpFloat(cmpOp), currentPc_);
        }
        if (!recordedTrue) {
          expectedNextPc_ = jumpTarget;
          hasExpectedNext_ = true;
        }
      } else {
        Abort("compare_jump_false.4");
        return false;
      }
      if (!recording_) {
        return false;
      }
      ++traceLength_;
      return true;
    }

    case Inst_CompareLocalConstJumpFalse: {
      const auto packed = static_cast<uint64_t>(offset);
      const auto compareOp = static_cast<ssize_t>(packed >> 56);
      const auto localIndex = static_cast<uint32_t>((packed >> 40) & 0xFFFFULL);
      const auto constIndex = static_cast<uint32_t>((packed >> 24) & 0xFFFFULL);

      if (localIndex >= vm_.E().frame_->vars.size()) {
        Abort("compare_local_const_jump_false");
        return false;
      }
      const auto &localSlot = vm_.E().frame_->vars[localIndex];
      if (localSlot.Type() == lang::vm::SlotInvalid) {
        Abort("compare_local_const_jump_false.2");
        return false;
      }
      JitSlotType localJitType = SlotTypeToJitSlotType(localSlot.Type());
      // String equality: recorded as a pointer compare. The constant is
      // interned record-side, so both compare sides are intern-pool members
      // and content equality is pointer equality. A local whose value
      // provably comes from this trace's own interned-char subscript is
      // always an intern member, so either compare polarity records; a
      // plain string local specializes only a recorded equality (see the
      // general path below). Ordering compares are content-lexicographic
      // in the interpreter - a pointer compare cannot represent them.
      if (localJitType == JitSlotString) {
        if (compareOp != OpId_Equal && compareOp != OpId_NotEqual) {
          Abort("compare_local_const_jump_false.3");
          return false;
        }
        const auto &consSlot = code.constants[constIndex];
        if (consSlot.type != ConstType_str) {
          Abort("compare_local_const_jump_false.3");
          return false;
        }
        lang::vm::GcString *consGs = vm_.InternStringData(ConstantString(consSlot));
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        // Provenance check: the ref must be this trace's interned-char load.
        auto localIt = localRefMap_.find(localIndex);
        bool provenanced = localIt != localRefMap_.end() && localIt->second.type == IR_PTR &&
                           nodes_[localIt->second.id].opcode == IR_LOAD_SUBSCRIPT_STRING;
        if (provenanced) {
          IrRef localRef = localIt->second;
          bool recordedTrue = localSlot.IsString() && (compareOp == OpId_Equal ? localSlot.GetString() == consGs
                                                                               : localSlot.GetString() != consGs);
          IrRef constRef = NewRef(IR_PTR);
          AddNode(IR_LOAD_CONST_PTR, IR_PTR, IrRef(), IrRef(), reinterpret_cast<ssize_t>(consGs), 0.0, 0, 0, 0, 0, 0,
                  JitSlotInvalid, currentPc_, startCodeIndex_);
          IrOpcode cmpOp = compareOp == OpId_Equal ? IR_CMP_EQ_INT : IR_CMP_NE_INT;
          if (recordedTrue) {
            EmitGuardCmpInt(localRef, constRef, cmpOp, jumpTarget);
          } else {
            EmitGuardCmpInt(localRef, constRef, InvertIrCmpInt(cmpOp), currentPc_);
          }
          // Same continuity contract as the numeric branches below.
          if (!recordedTrue) {
            expectedNextPc_ = jumpTarget;
            hasExpectedNext_ = true;
          }
          if (!recording_) {
            return false;
          }
          ++traceLength_;
          return true;
        }
        // Plain string local: the typed load emits the string dual-tag guard
        // and carries the full slot bits, and the constant bakes as full
        // slot bits under the recorded encoding, so a runtime mismatch
        // (different object, different tag encoding, or a non-string value
        // after a re-assignment) exits to the interpreter, which answers the
        // compare by content. A recorded mismatch cannot assume inequality
        // from a pointer difference - the local may hold a unique
        // (non-interned) copy of the same content - so only a recorded
        // equality specializes.
        if (compareOp != OpId_Equal || !localSlot.IsString() || localSlot.GetString() != consGs) {
          Abort("compare_local_const_jump_false.5");
          return false;
        }
        IrRef localRef = GetOrCreateLocalRef(localIndex, JitSlotString);
        if (!recording_) {
          return false;
        }
        uint64_t consSlotBits = localSlot.Tag() | reinterpret_cast<uint64_t>(consGs);
        IrRef constRef = NewRef(IR_PTR);
        AddNode(IR_LOAD_CONST_PTR, IR_PTR, IrRef(), IrRef(), static_cast<ssize_t>(consSlotBits), 0.0, 0, 0, 0, 0, 0,
                JitSlotInvalid, currentPc_, startCodeIndex_);
        EmitGuardCmpInt(localRef, constRef, IR_CMP_EQ_INT, jumpTarget);
        if (!recording_) {
          return false;
        }
        ++traceLength_;
        return true;
      }
      if (localJitType != JitSlotInt && localJitType != JitSlotFloat) {
        Abort("compare_local_const_jump_false.3");
        return false;
      }

      IrRef localRef = GetOrCreateLocalRef(localIndex, localJitType);
      if (!recording_) {
        return false;
      }
      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }

      if (localRef.type == IR_INT && constRef.type == IR_INT) {
        IrOpcode cmpOp = CompareOpToIrCmpInt(compareOp);
        if (cmpOp == IR_NOP) {
          Abort("compare_local_const_jump_false.4");
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        const auto &consVal = code.constants[constIndex];
        bool recordedTrue = localSlot.IsInt() && EvalIntCompare(localSlot.GetInt(), consVal.value.int_, compareOp);
        if (recordedTrue) {
          EmitGuardCmpInt(localRef, constRef, cmpOp, jumpTarget);
        } else {
          EmitGuardCmpInt(localRef, constRef, InvertIrCmpInt(cmpOp), currentPc_);
        }
        // The recording followed the jump when the compare was false at
        // record time: the next recorded instruction must land on the jump
        // target (mirrors the stack-operand Inst_CompareJumpFalse case).
        // Without this, the dispatched pc diverges from the recorded
        // expectation and the very next instruction fails the PC-continuity
        // check - deterministically when the hot-counter threshold is a
        // multiple of the loop's trip count (every attempt then starts on
        // the exit arrival).
        if (!recordedTrue) {
          expectedNextPc_ = jumpTarget;
          hasExpectedNext_ = true;
        }
      } else if (localRef.type == IR_FLOAT && constRef.type == IR_FLOAT) {
        IrOpcode cmpOp = CompareOpToIrCmpFloat(compareOp);
        if (cmpOp == IR_NOP) {
          Abort("compare_local_const_jump_false.5");
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        const auto &consVal = code.constants[constIndex];
        bool recordedTrue =
          localSlot.IsDouble() && EvalFloatCompare(localSlot.GetFloat(), consVal.value.float_, compareOp);
        if (recordedTrue) {
          EmitGuardCmpFloat(localRef, constRef, cmpOp, jumpTarget);
        } else {
          EmitGuardCmpFloat(localRef, constRef, InvertIrCmpFloat(cmpOp), currentPc_);
        }
        // Same continuity contract as the int branch above.
        if (!recordedTrue) {
          expectedNextPc_ = jumpTarget;
          hasExpectedNext_ = true;
        }
      } else {
        Abort("compare_local_const_jump_false.6");
        return false;
      }
      if (!recording_) {
        return false;
      }
      ++traceLength_;
      return true;
    }

    case Inst_CompareLocalLocalJumpFalse: {
      const auto packed = static_cast<uint64_t>(offset);
      const auto compareOp = static_cast<ssize_t>(packed >> 56);
      const auto aIdx = static_cast<uint32_t>((packed >> 40) & 0xFFFFULL);
      const auto bIdx = static_cast<uint32_t>((packed >> 24) & 0xFFFFULL);

      if (aIdx >= vm_.E().frame_->vars.size() || bIdx >= vm_.E().frame_->vars.size()) {
        Abort("compare_local_local_jump_false");
        return false;
      }
      const auto &aSlot = vm_.E().frame_->vars[aIdx];
      const auto &bSlot = vm_.E().frame_->vars[bIdx];
      if (aSlot.Type() == lang::vm::SlotInvalid || bSlot.Type() == lang::vm::SlotInvalid) {
        Abort("compare_local_local_jump_false.2");
        return false;
      }
      JitSlotType aJitType = SlotTypeToJitSlotType(aSlot.Type());
      JitSlotType bJitType = SlotTypeToJitSlotType(bSlot.Type());
      // String equality between two string locals: recorded as a raw-bits
      // compare. The typed loads emit the string dual-tag guards and carry
      // the full slot bits, so a runtime mismatch exits to the interpreter,
      // which answers the compare by content. Only a recorded equality with
      // a single encoding (identical tags, identical object) specializes:
      // a recorded mismatch may be a unique non-interned copy of equal
      // content, and a cross-encoding match (same object under the owned
      // and the interned tag) has differing raw bits.
      if (aJitType == JitSlotString && bJitType == JitSlotString) {
        if (compareOp != OpId_Equal || !aSlot.IsString() || !bSlot.IsString() ||
            aSlot.GetString() != bSlot.GetString() || aSlot.Tag() != bSlot.Tag()) {
          Abort("compare_local_local_jump_false.7");
          return false;
        }
        IrRef aRef = GetOrCreateLocalRef(aIdx, JitSlotString);
        if (!recording_) {
          return false;
        }
        IrRef bRef = GetOrCreateLocalRef(bIdx, JitSlotString);
        if (!recording_) {
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        EmitGuardCmpInt(aRef, bRef, IR_CMP_EQ_INT, jumpTarget);
        if (!recording_) {
          return false;
        }
        ++traceLength_;
        return true;
      }
      if ((aJitType != JitSlotInt && aJitType != JitSlotFloat) ||
          (bJitType != JitSlotInt && bJitType != JitSlotFloat)) {
        Abort("compare_local_local_jump_false.3");
        return false;
      }

      IrRef aRef = GetOrCreateLocalRef(aIdx, aJitType);
      if (!recording_) {
        return false;
      }
      IrRef bRef = GetOrCreateLocalRef(bIdx, bJitType);
      if (!recording_) {
        return false;
      }

      if (aRef.type == IR_INT && bRef.type == IR_INT) {
        IrOpcode cmpOp = CompareOpToIrCmpInt(compareOp);
        if (cmpOp == IR_NOP) {
          Abort("compare_local_local_jump_false.4");
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        bool recordedTrue = aSlot.IsInt() && bSlot.IsInt() && EvalIntCompare(aSlot.GetInt(), bSlot.GetInt(), compareOp);
        if (recordedTrue) {
          EmitGuardCmpInt(aRef, bRef, cmpOp, jumpTarget);
        } else {
          EmitGuardCmpInt(aRef, bRef, InvertIrCmpInt(cmpOp), currentPc_);
        }
        // Same continuity contract as the fused local-const compare.
        if (!recordedTrue) {
          expectedNextPc_ = jumpTarget;
          hasExpectedNext_ = true;
        }
      } else if (aRef.type == IR_FLOAT && bRef.type == IR_FLOAT) {
        IrOpcode cmpOp = CompareOpToIrCmpFloat(compareOp);
        if (cmpOp == IR_NOP) {
          Abort("compare_local_local_jump_false.5");
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        bool recordedTrue =
          aSlot.IsDouble() && bSlot.IsDouble() && EvalFloatCompare(aSlot.GetFloat(), bSlot.GetFloat(), compareOp);
        if (recordedTrue) {
          EmitGuardCmpFloat(aRef, bRef, cmpOp, jumpTarget);
        } else {
          EmitGuardCmpFloat(aRef, bRef, InvertIrCmpFloat(cmpOp), currentPc_);
        }
        // Same continuity contract as the int branch above.
        if (!recordedTrue) {
          expectedNextPc_ = jumpTarget;
          hasExpectedNext_ = true;
        }
      } else {
        Abort("compare_local_local_jump_false.6");
        return false;
      }
      if (!recording_) {
        return false;
      }
      ++traceLength_;
      return true;
    }

    case Inst_Jump: {
      // Forward jump inside the recorded body (if/else merge, loop-internal
      // control flow): the recording follows one path only, and the
      // not-followed directions already side-exit at their guards, so the
      // forward jump in the followed path is a pure linear continuation -
      // record no IR, just expect the dispatch to land on the target.
      if (offset > static_cast<ssize_t>(currentPc_)) {
        expectedNextPc_ = static_cast<size_t>(offset);
        hasExpectedNext_ = true;
        ++traceLength_;
        return true;
      }
      if (IsBackJump(offset) && static_cast<size_t>(offset) == startPc_) {
        // Sound-loop closure check: a loop trace must contain its loop's
        // exit condition (the fused compare-jump lowers to IR_GUARD_CMP).
        // A closure without one means the condition was never captured -
        // e.g. a still-cached compiled trace executed the loop natively
        // while this recording was open, then a side exit resumed the
        // interpreter mid-loop. Compiling such a trace emits a back-edge
        // with no exit and the compiled loop spins forever inside the
        // worker (the observed wedge). Reject the trace instead; the loop
        // stays interpreted and re-records from scratch. This capture
        // failure is environmental (the condition ran in a native trace),
        // not a permanent loop-shape problem: no ban, just a re-record.
        bool hasCmpGuard = false;
        for (const IrNode &n : nodes_) {
          if (n.opcode == IR_GUARD_CMP) {
            hasCmpGuard = true;
            break;
          }
        }
        if (!hasCmpGuard) {
          abortBanWorthy_ = false;
          Abort("jump");
          return false;
        }
        AddNode(IR_JUMP, IR_VOID, IrRef(), IrRef(), 0, 0.0, 0, 0, 0, 0, startPc_, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        ++traceLength_;
        return true;
      } else {
        // A backward jump landing BEFORE the loop head leaves this loop
        // entirely: the recording started on an iteration whose fused
        // compare took the loop-exit branch (the exit path leaves the loop
        // through an enclosing construct's jump). That is a start-position
        // artifact of which arrival triggered the threshold, not a broken
        // loop shape - reset the hot counter and let a body-entry arrival
        // record instead. An in-body backward jump (startPc_ < target <
        // current, a nested loop's own back-edge) stays a permanent shape
        // ban: the trace can never close across the nested loop.
        if (offset < static_cast<ssize_t>(startPc_)) {
          abortBanWorthy_ = false;
        }
        Abort("jump.2");
        return false;
      }
    }

    case Inst_IncLocal: {
      const auto localIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 16);
      const auto constIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
      if (localIndex >= vm_.E().frame_->vars.size()) {
        Abort("inc_local");
        return false;
      }
      const auto &localSlot = vm_.E().frame_->vars[localIndex];
      if (localSlot.Type() == lang::vm::SlotInvalid) {
        Abort("inc_local.2");
        return false;
      }
      JitSlotType localJitType = SlotTypeToJitSlotType(localSlot.Type());
      if (localJitType != JitSlotInt && localJitType != JitSlotFloat) {
        Abort("inc_local.3");
        return false;
      }
      if (localSlot.Type() == lang::vm::SlotObject) {
        Abort("inc_local.4");
        return false;
      }

      IrRef localRef = GetOrCreateLocalRef(localIndex, localJitType);
      if (!recording_) {
        return false;
      }
      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }

      IrOpcode arithOp;
      IrType resultType;
      IrRef effectiveLocal = localRef;
      IrRef effectiveConst = constRef;

      if (localRef.type == IR_INT && constRef.type == IR_INT) {
        arithOp = IR_ADD_INT;
        resultType = IR_INT;
      } else if (localRef.type == IR_FLOAT && constRef.type == IR_FLOAT) {
        arithOp = IR_ADD_FLOAT;
        resultType = IR_FLOAT;
      } else if (localRef.type == IR_FLOAT && constRef.type == IR_INT) {
        IrRef intToFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, constRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        effectiveConst = intToFloat;
        arithOp = IR_ADD_FLOAT;
        resultType = IR_FLOAT;
      } else if (localRef.type == IR_INT && constRef.type == IR_FLOAT) {
        IrRef intToFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, localRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        effectiveLocal = intToFloat;
        arithOp = IR_ADD_FLOAT;
        resultType = IR_FLOAT;
      } else {
        Abort("inc_local.5");
        return false;
      }

      IrRef addResult = NewRef(resultType);
      AddNode(arithOp, resultType, effectiveLocal, effectiveConst, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      AddNode(IR_STORE_LOCAL, IR_VOID, addResult, IrRef(), 0, 0.0, localIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      localRefMap_.erase(localIndex);
      ++traceLength_;
      return true;
    }

    case Inst_IncLocalInt: {
      const auto localIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 16);
      const auto constIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
      IrRef localRef = GetOrCreateLocalRef(localIndex, JitSlotInt);
      if (!recording_) {
        return false;
      }
      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      IrRef addResult = NewRef(IR_INT);
      AddNode(IR_ADD_INT, IR_INT, localRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      AddNode(IR_STORE_LOCAL, IR_VOID, addResult, IrRef(), 0, 0.0, localIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      localRefMap_.erase(localIndex);
      ++traceLength_;
      return true;
    }

    case Inst_IncLocalFloat: {
      const auto localIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 16);
      const auto constIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
      IrRef localRef = GetOrCreateLocalRef(localIndex, JitSlotFloat);
      if (!recording_) {
        return false;
      }
      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      if (constRef.type == IR_INT) {
        IrRef intToFloat = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, constRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        constRef = intToFloat;
      }
      IrRef addResult = NewRef(IR_FLOAT);
      AddNode(IR_ADD_FLOAT, IR_FLOAT, localRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      AddNode(IR_STORE_LOCAL, IR_VOID, addResult, IrRef(), 0, 0.0, localIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      localRefMap_.erase(localIndex);
      ++traceLength_;
      return true;
    }

    case Inst_DecLocalInt: {
      const auto localIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 16);
      const auto constIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
      IrRef localRef = GetOrCreateLocalRef(localIndex, JitSlotInt);
      if (!recording_) {
        return false;
      }
      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      IrRef subResult = NewRef(IR_INT);
      AddNode(IR_SUB_INT, IR_INT, localRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      AddNode(IR_STORE_LOCAL, IR_VOID, subResult, IrRef(), 0, 0.0, localIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      localRefMap_.erase(localIndex);
      ++traceLength_;
      return true;
    }

    case Inst_MulLocalInt: {
      const auto localIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 16);
      const auto constIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
      IrRef localRef = GetOrCreateLocalRef(localIndex, JitSlotInt);
      if (!recording_) {
        return false;
      }
      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      IrRef mulResult = NewRef(IR_INT);
      AddNode(IR_MUL_INT, IR_INT, localRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      AddNode(IR_STORE_LOCAL, IR_VOID, mulResult, IrRef(), 0, 0.0, localIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      localRefMap_.erase(localIndex);
      ++traceLength_;
      return true;
    }

    case Inst_DivLocalInt:
    case Inst_DivLocalFloat: {
      const auto localIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 16);
      const auto constIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
      if (localIndex >= vm_.E().frame_->vars.size() || constIndex >= code.constants.size()) {
        Abort("div_local_float");
        return false;
      }
      const auto &cons = code.constants[constIndex];
      // A constant zero divisor throws on the first interpreted iteration, so
      // a hot loop can never reach recording with one — treat it as untraceable.
      if ((cons.type == ConstType_int && cons.value.int_ == 0) ||
          (cons.type == ConstType_float && cons.value.float_ == 0.0)) {
        Abort("div_local_float.2");
        return false;
      }
      // '/' is true division: the result is always a float, so an int-annotated
      // local transitions to float after the first fused division. Derive the
      // type guard from the RUNTIME slot (re-recording after the transition is
      // handled by the entry-guard side exit + eviction), convert both operands
      // to float, and record IR_DIV_FLOAT. The old shape recorded IR_DIV_INT
      // with an IR_FLOAT result type: the compiler allocated the result in a GP
      // register while CompileStoreLocal's IR_FLOAT branch looked it up in the
      // XMM/D register map — a guaranteed abort() at compile time.
      const auto &lhsSlot = vm_.E().frame_->vars[localIndex];
      JitSlotType lhsJitType = SlotTypeToJitSlotType(lhsSlot.Type());
      if (lhsJitType != JitSlotInt && lhsJitType != JitSlotFloat) {
        Abort("div_local_float.3");
        return false;
      }
      IrRef localRef = GetOrCreateLocalRef(localIndex, lhsJitType);
      if (!recording_) {
        return false;
      }
      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      IrRef numerator = localRef;
      if (numerator.type == IR_INT) {
        IrRef conv = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, numerator, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        numerator = conv;
      }
      IrRef divisor = constRef;
      if (divisor.type == IR_INT) {
        IrRef conv = NewRef(IR_FLOAT);
        AddNode(IR_INT_TO_FLOAT, IR_FLOAT, divisor, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        divisor = conv;
      }
      IrRef divResult = NewRef(IR_FLOAT);
      AddNode(IR_DIV_FLOAT, IR_FLOAT, numerator, divisor, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      AddNode(IR_STORE_LOCAL, IR_VOID, divResult, IrRef(), 0, 0.0, localIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      localRefMap_.erase(localIndex);
      ++traceLength_;
      return true;
    }

    case Inst_LoadSubscript: {
      if (stackRefMap_.size() < 2) {
        Abort("load_subscript");
        return false;
      }
      const auto &indexSlot = vm_.CurrentStack().Back();
      const auto &entitySlot = *(vm_.CurrentStack().rbegin() + 1);
      // Tracked containers stay interpreted: the observation callbacks are
      // user code the trace cannot represent (mirror of the accessor rule).
      if (entitySlot.Type() == lang::vm::SlotObject &&
          vm_.ContainerTracked(reinterpret_cast<lang::vm::GcHeader *>(entitySlot.GetPtr()))) {
        Abort("load_subscript.tracked");
        return false;
      }
      // String entity: the ASCII fast path (VM::InternChar via the hot
      // handler) produces a borrowed intern-pool member - a permanent,
      // RC-free pointer that is ideal for compiled traces. The compiled
      // helper re-checks the ASCII shape and bounds at runtime and returns
      // null on any mismatch; the side exit resumes at a stack-neutral pc
      // so the interpreter re-runs the subscript with its full error
      // semantics (IndexError, UTF-8 codepoint indexing, negative wrap).
      if (entitySlot.IsString()) {
        if (indexSlot.Type() != lang::vm::SlotInt) {
          Abort("load_subscript.2");
          return false;
        }
        IrRef idxRef = PopStack();
        IrRef entityRef = PopStack();
        if (!recording_) {
          return false;
        }
        if ((entityRef.type != IR_STRING_SLOT && entityRef.type != IR_PTR) || idxRef.type != IR_INT) {
          Abort("load_subscript.3");
          return false;
        }
        SideExit &exit = NewSideExit(startCodeIndex_, SafeResumePc());
        IrRef resultRef = NewRef(IR_PTR);
        AddNode(IR_LOAD_SUBSCRIPT_STRING, IR_PTR, entityRef, idxRef, 0, 0.0, 0, 0, 0, exit.exitId, 0, JitSlotInvalid,
                currentPc_, startCodeIndex_);
        PushStack(resultRef);
        ++traceLength_;
        return true;
      }
      if (entitySlot.Type() != lang::vm::SlotObject || entitySlot.GetObject() == nullptr) {
        Abort("load_subscript.4");
        return false;
      }
      // Dict entity: int-key fast path. The compiled helper re-checks the
      // dict shape, key presence and the value's inline-int representation
      // at runtime (status != 0 -> side exit, interpreter re-runs with its
      // full KeyError/heterogeneous-value semantics).
      if (entitySlot.GetObject()->dictData != nullptr) {
        if (indexSlot.Type() != lang::vm::SlotInt) {
          // Non-int keys take the generic hash path - untraceable shape.
          Abort("load_subscript.5");
          return false;
        }
        IrRef idxRef = PopStack();
        IrRef entityRef = PopStack();
        if (!recording_) {
          return false;
        }
        if (entityRef.type != IR_PTR || idxRef.type != IR_INT) {
          Abort("load_subscript.6");
          return false;
        }
        SideExit &exit = NewSideExit(startCodeIndex_, SafeResumePc());
        IrRef resultRef = NewRef(IR_INT);
        AddNode(IR_LOAD_SUBSCRIPT_DICT, IR_INT, entityRef, idxRef, 0, 0.0, 0, 0, 0, exit.exitId, 0, JitSlotInvalid,
                currentPc_, startCodeIndex_);
        PushStack(resultRef);
        ++traceLength_;
        return true;
      }
      if (indexSlot.Type() != lang::vm::SlotInt) {
        Abort("load_subscript.3");
        return false;
      }
      using lang::vm::List;
      using lang::vm::Object;
      Object *listObj = entitySlot.GetObject();
      if (listObj->listData == nullptr) {
        Abort("load_subscript.4");
        return false;
      }
      List *arr = listObj->listData;
      ssize_t idx = indexSlot.GetInt();
      if (arr->intMode) {
        // Pure-int list: the elements live in intElements with the generic
        // vector empty, so the elements-based path below would always bail.
        // Record a dedicated load that reads the int storage directly. The
        // compiled sequence re-checks the listData shape, the intMode byte
        // and the bounds at runtime and side-exits on any mismatch (a flush
        // since recording - any non-int append - moved the elements into the
        // generic vector; the interpreter re-runs the load there with its
        // full semantics). The result is a raw int64: intElements hold
        // unboxed values.
        if (idx < 0 || static_cast<size_t>(idx) >= arr->intElements.size()) {
          Abort("load_subscript.5");
          return false;
        }
        IrRef idxRef = PopStack();
        IrRef entityRef = PopStack();
        if (!recording_) {
          return false;
        }
        if (entityRef.type != IR_PTR || idxRef.type != IR_INT) {
          Abort("load_subscript.7");
          return false;
        }
        // Same operand-reuse restriction as the elements-based loads below:
        // keep the recorded shape single-subscript per trace.
        if (subscriptOperandRefs_.count(entityRef.id) != 0 || subscriptOperandRefs_.count(idxRef.id) != 0) {
          Abort("load_subscript.shared_operand");
          return false;
        }
        SideExit &exit = NewSideExit(startCodeIndex_, SafeResumePc());
        IrRef resultRef = NewRef(IR_INT);
        AddNode(IR_LOAD_SUBSCRIPT_INTMODE, IR_INT, entityRef, idxRef, 0, 0.0, 0, 0, 0, exit.exitId, 0, JitSlotInvalid,
                currentPc_, startCodeIndex_);
        PushStack(resultRef);
        subscriptOperandRefs_.insert(entityRef.id);
        subscriptOperandRefs_.insert(idxRef.id);
        ++traceLength_;
        return true;
      }
      if (idx < 0 || static_cast<size_t>(idx) >= arr->elements.size()) {
        Abort("load_subscript.5");
        return false;
      }
      const auto &elemSlot = arr->elements[static_cast<size_t>(idx)];
      JitSlotType elemJitType = SlotTypeToJitSlotType(elemSlot.Type());
      if (elemJitType != JitSlotInt && elemJitType != JitSlotFloat) {
        Abort("load_subscript.6");
        return false;
      }
      IrRef idxRef = PopStack();
      IrRef entityRef = PopStack();
      if (!recording_) {
        return false;
      }
      // List-subscript loads record with the IR_PTR entity. The compiled
      // int/float paths re-check the list shape, bounds (element address
      // against the vector's end pointer) and element type (NaN-box tag
      // guards) at runtime and side-exit to the interpreter on any mismatch,
      // so type flips, shrinkage and reassigned lists all resume with the
      // interpreter's full semantics. The resume pc is the stack-neutral
      // SafeResumePc, matching the string/dict paths.
      if (entityRef.type != IR_PTR || idxRef.type != IR_INT) {
        Abort("load_subscript.7");
        return false;
      }
      // The compiled load chains consume the entity and index registers as
      // scratch (the entity register becomes listData, the index register
      // becomes the element address on the float path). A ref shared with an
      // earlier subscript node in the same trace therefore reads a clobbered
      // register: the second `lst[0] + lst[1]` load would dereference the
      // first load's begin pointer. Such shapes stay interpreted - aborting
      // the recording is sound (the interpreter keeps full semantics) and
      // the single-subscript hot-loop shape, the one that matters for
      // coverage, still compiles.
      if (subscriptOperandRefs_.count(entityRef.id) != 0 || subscriptOperandRefs_.count(idxRef.id) != 0) {
        Abort("load_subscript.shared_operand");
        return false;
      }
      SideExit &exit = NewSideExit(startCodeIndex_, SafeResumePc());
      IrRef resultRef;
      if (elemJitType == JitSlotInt) {
        resultRef = NewRef(IR_INT);
        AddNode(IR_LOAD_SUBSCRIPT_INT, IR_INT, entityRef, idxRef, 0, 0.0, 0, 0, 0, exit.exitId, 0, JitSlotInvalid,
                currentPc_, startCodeIndex_);
      } else {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_LOAD_SUBSCRIPT_FLOAT, IR_FLOAT, entityRef, idxRef, 0, 0.0, 0, 0, 0, exit.exitId, 0, JitSlotInvalid,
                currentPc_, startCodeIndex_);
      }
      PushStack(resultRef);
      // From here on these refs are consumed: any later IR node that reads
      // them sees a register the compiled load has overwritten.
      subscriptOperandRefs_.insert(entityRef.id);
      subscriptOperandRefs_.insert(idxRef.id);
      ++traceLength_;
      return true;
    }

    case Inst_LoadAttr: {
      if (vm_.CurrentStack().Empty()) {
        Abort("load_attr");
        return false;
      }
      const auto &objSlot = vm_.CurrentStack().Back();
      if (objSlot.Type() != lang::vm::SlotObject || objSlot.GetObject() == nullptr) {
        Abort("load_attr.2");
        return false;
      }
      auto *obj = objSlot.GetObject();
      if (obj->flatAttrs.empty()) {
        Abort("load_attr.3");
        return false;
      }
      // Check for compile-time-known flat attr index
      auto *flatVal = vm_.codes()[vm_.E().frame_->code].symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
      if (flatVal == nullptr) {
        Abort("load_attr.4");
        return false;
      }
      size_t flatIdx = *flatVal;
      if (flatIdx >= obj->flatAttrs.size()) {
        Abort("load_attr.5");
        return false;
      }
      // Inherited method with a different flat layout (multiple inheritance):
      // the interpreter remaps the index; a traced constant index would be wrong.
      // Note: the trace is only guaranteed correct for the class observed at
      // record time (no class guard on IR_LOAD_ATTR) — mixed-class replay is a
      // pre-existing JIT monomorphic-trace limitation, same as for all attr loads.
      if (vm_.RemapAttrFlatIdx(flatIdx, obj, vm_.E().frame_->code) != flatIdx) {
        Abort("load_attr.6");
        return false;
      }
      const auto &attrSlot = obj->flatAttrs[flatIdx];
      JitSlotType attrJitType = SlotTypeToJitSlotType(attrSlot.Type());
      if (attrJitType != JitSlotInt && attrJitType != JitSlotFloat) {
        Abort("load_attr.7");
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort("load_attr.8");
        return false;
      }
      IrRef objRef = PopStack();
      IrType resultType = (attrJitType == JitSlotInt) ? IR_INT : IR_FLOAT;
      IrRef resultRef = NewRef(resultType);
      // Float attr loads carry a real side exit for the helper's non-double
      // status (same rationale as the other Inst_LoadAttr sites above).
      // Int and float attr loads both carry a real side exit (see above).
      uint32_t attrExitId = NewSideExit(startCodeIndex_, SafeResumePc()).exitId;
      // runtimeFuncId carries the recorded receiver's class (see
      // RecordStoreAttrImm): the compiled helper re-checks it and side-exits
      // when a replay's receiver class diverges, so a multiple-inheritance
      // layout remap cannot redirect the read to a wrong attr slot.
      AddNode(IR_LOAD_ATTR, resultType, objRef, IrRef(), static_cast<ssize_t>(flatIdx), 0.0, 0,
              static_cast<ssize_t>(obj->classCodeIndex), 0, attrExitId, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_LoadAttrImm: {
      if (vm_.CurrentStack().Empty()) {
        Abort("load_attr_imm");
        return false;
      }
      const auto &objSlot = vm_.CurrentStack().Back();
      if (objSlot.Type() != lang::vm::SlotObject || objSlot.GetObject() == nullptr) {
        Abort("load_attr_imm.2");
        return false;
      }
      auto *obj = objSlot.GetObject();
      if (obj->flatAttrs.empty()) {
        Abort("load_attr_imm.3");
        return false;
      }
      // Flat index is the instruction offset directly (no hash lookup needed)
      size_t flatIdx = static_cast<size_t>(offset);
      if (flatIdx >= obj->flatAttrs.size()) {
        Abort("load_attr_imm.4");
        return false;
      }
      // Inherited method with a different flat layout (multiple inheritance):
      // the interpreter remaps the index; a traced constant index would be wrong.
      if (vm_.RemapAttrFlatIdx(flatIdx, obj, vm_.E().frame_->code) != flatIdx) {
        Abort("load_attr_imm.5");
        return false;
      }
      const auto &attrSlot = obj->flatAttrs[flatIdx];
      JitSlotType attrJitType = SlotTypeToJitSlotType(attrSlot.Type());
      if (attrJitType != JitSlotInt && attrJitType != JitSlotFloat) {
        Abort("load_attr_imm.6");
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort("load_attr_imm.7");
        return false;
      }
      IrRef objRef = PopStack();
      IrType resultType = (attrJitType == JitSlotInt) ? IR_INT : IR_FLOAT;
      IrRef resultRef = NewRef(resultType);
      // Float attr loads carry a real side exit for the helper's non-double
      // status (same rationale as the other Inst_LoadAttr sites above).
      // Int and float attr loads both carry a real side exit (see above).
      uint32_t attrExitId = NewSideExit(startCodeIndex_, SafeResumePc()).exitId;
      // runtimeFuncId carries the recorded receiver's class (see
      // RecordStoreAttrImm): the compiled helper re-checks it and side-exits
      // when a replay's receiver class diverges.
      AddNode(IR_LOAD_ATTR, resultType, objRef, IrRef(), static_cast<ssize_t>(flatIdx), 0.0, 0,
              static_cast<ssize_t>(obj->classCodeIndex), 0, attrExitId, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_StoreAttr: {
      // Resolve flat index from symIdxToFlatAttrIndex, then delegate to store logic
      auto *flatVal = vm_.codes()[vm_.E().frame_->code].symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
      if (flatVal == nullptr) {
        Abort("store_attr");
        return false;
      }
      offset = static_cast<ssize_t>(*flatVal);
      return RecordStoreAttrImm(offset);
    }
    case Inst_StoreAttrImm: {
      return RecordStoreAttrImm(offset);
    }

    case Inst_LoadLocalAttrImm: {
      uint32_t localOffset = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 24);
      uint32_t flatIdx = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFFFULL);
      if (localOffset >= vm_.E().frame_->vars.size()) {
        Abort("load_local_attr_imm");
        return false;
      }
      const auto &localSlot = vm_.E().frame_->vars[localOffset];
      if (localSlot.Type() != lang::vm::SlotObject || localSlot.GetObject() == nullptr) {
        Abort("load_local_attr_imm.2");
        return false;
      }
      auto *obj = localSlot.GetObject();
      // Inherited method with a different flat layout (multiple inheritance):
      // the interpreter remaps the index; a traced constant index would be wrong.
      if (vm_.RemapAttrFlatIdx(flatIdx, obj, vm_.E().frame_->code) != flatIdx) {
        Abort("load_local_attr_imm.3");
        return false;
      }
      if (obj->flatAttrs.empty() || flatIdx >= obj->flatAttrs.size()) {
        Abort("load_local_attr_imm.4");
        return false;
      }
      const auto &attrSlot = obj->flatAttrs[flatIdx];
      JitSlotType attrJitType = SlotTypeToJitSlotType(attrSlot.Type());
      if (attrJitType != JitSlotInt && attrJitType != JitSlotFloat) {
        Abort("load_local_attr_imm.5");
        return false;
      }
      IrRef objRef = GetOrCreateLocalRef(localOffset, JitSlotObject);
      if (!recording_) {
        return false;
      }
      IrType resultType = (attrJitType == JitSlotInt) ? IR_INT : IR_FLOAT;
      IrRef resultRef = NewRef(resultType);
      // Float attr loads carry a real side exit for the helper's non-double
      // status (same rationale as the other Inst_LoadAttr sites above).
      // Int and float attr loads both carry a real side exit (see above).
      uint32_t attrExitId = NewSideExit(startCodeIndex_, SafeResumePc()).exitId;
      // runtimeFuncId carries the recorded receiver's class (see
      // RecordStoreAttrImm): the compiled helper re-checks it and side-exits
      // when a replay's receiver class diverges.
      AddNode(IR_LOAD_ATTR, resultType, objRef, IrRef(), static_cast<ssize_t>(flatIdx), 0.0, 0,
              static_cast<ssize_t>(obj->classCodeIndex), 0, attrExitId, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_LoadLocalStoreAttrImm: {
      uint32_t localOffset = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 24);
      uint32_t flatIdx = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFFFULL);
      if (localOffset >= vm_.E().frame_->vars.size()) {
        Abort("load_local_store_attr_imm");
        return false;
      }
      const auto &localSlot = vm_.E().frame_->vars[localOffset];
      if (localSlot.Type() != lang::vm::SlotObject || localSlot.GetObject() == nullptr) {
        Abort("load_local_store_attr_imm.2");
        return false;
      }
      auto *obj = localSlot.GetObject();
      // Inherited method with a different flat layout (multiple inheritance):
      // the interpreter remaps the index; a traced constant index would be wrong.
      if (vm_.RemapAttrFlatIdx(flatIdx, obj, vm_.E().frame_->code) != flatIdx) {
        Abort("load_local_store_attr_imm.3");
        return false;
      }
      if (obj->flatAttrs.empty() || flatIdx >= obj->flatAttrs.size()) {
        Abort("load_local_store_attr_imm.4");
        return false;
      }
      const auto &attrSlot = obj->flatAttrs[flatIdx];
      JitSlotType attrJitType = SlotTypeToJitSlotType(attrSlot.Type());
      if (attrJitType != JitSlotInt && attrJitType != JitSlotFloat) {
        Abort("load_local_store_attr_imm.5");
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort("load_local_store_attr_imm.6");
        return false;
      }
      IrRef valRef = PopStack();
      if (valRef.type != IR_INT && valRef.type != IR_FLOAT) {
        Abort("load_local_store_attr_imm.7");
        return false;
      }
      IrRef objRef = GetOrCreateLocalRef(localOffset, JitSlotObject);
      if (!recording_) {
        return false;
      }
      // Helper-status failure exit (see RecordStoreAttrImm): the fused
      // load-local-store form reads its object from the local, so the redo
      // stub pushes only the value and the interpreter re-runs the
      // instruction from its own pc.
      if (stackRefMap_.size() != entryStackDepth_) {
        Abort("load_local_store_attr_imm.8");
        return false;
      }
      SideExit &statusExit = NewSideExit(startCodeIndex_, currentPc_ > 0 ? currentPc_ - 1 : 0);
      // jumpTarget marks the fused load-local-store form: the redo stub
      // pushes only the value (the instruction reads its object from the
      // local), while stack-operand stores push value+object. runtimeFuncId
      // carries the recorded receiver's class (see RecordStoreAttrImm).
      AddNode(IR_STORE_ATTR, IR_VOID, objRef, valRef, static_cast<ssize_t>(flatIdx), 0.0, 0,
              static_cast<ssize_t>(obj->classCodeIndex), 0, statusExit.exitId, 1, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      ++traceLength_;
      return true;
    }

    case Inst_StoreSubscript: {
      // Stack: [value, entity, key] with the key on top.
      if (stackRefMap_.size() < 3) {
        Abort("store_subscript");
        return false;
      }
      const auto &indexSlot = vm_.CurrentStack().Back();
      const auto &entitySlot = *(vm_.CurrentStack().rbegin() + 1);
      if (entitySlot.Type() != lang::vm::SlotObject || entitySlot.GetObject() == nullptr ||
          entitySlot.GetObject()->dictData == nullptr) {
        // List (or non-dict) subscript stores are not recordable - the
        // store path's list semantics (intMode, growth) stay interpreted.
        Abort("store_subscript.2");
        return false;
      }
      if (vm_.ContainerTracked(reinterpret_cast<lang::vm::GcHeader *>(entitySlot.GetPtr()))) {
        Abort("store_subscript.tracked");
        return false;
      }
      if (indexSlot.Type() != lang::vm::SlotInt) {
        Abort("store_subscript.3");
        return false;
      }
      IrRef keyRef = PopStack();
      IrRef entityRef = PopStack();
      IrRef valueRef = PopStack();
      if (!recording_) {
        return false;
      }
      if (entityRef.type != IR_PTR || keyRef.type != IR_INT || valueRef.type != IR_INT) {
        // Non-int values (or unknown IR_VOID fallback results) take the
        // interpreter's heterogeneous-value path.
        Abort("store_subscript.4");
        return false;
      }
      SideExit &exit = NewSideExit(startCodeIndex_, SafeResumePc());
      // Three-operand node: operandA = base, operandB = key, argRefs[0] =
      // value (the IrNode vector field carries extra refs, same as the call
      // node's argv).
      IrNode &node = AddNode(IR_STORE_SUBSCRIPT_DICT, IR_VOID, entityRef, keyRef, 0, 0.0, 0, 0, 0, exit.exitId, 0,
                             JitSlotInvalid, currentPc_, startCodeIndex_);
      node.argRefs.push_back(valueRef);
      ++traceLength_;
      return true;
    }

    case Inst_LoadLocalReturn: {
      ssize_t varIndex = offset;
      if (varIndex < 0 || static_cast<size_t>(varIndex) >= vm_.E().frame_->vars.size()) {
        Abort("load_local_return");
        return false;
      }
      const auto &localSlot = vm_.E().frame_->vars[varIndex];
      JitSlotType localJitType = SlotTypeToJitSlotType(localSlot.Type());
      if (localJitType != JitSlotInt && localJitType != JitSlotFloat) {
        Abort("load_local_return.2");
        return false;
      }
      IrType localType = (localJitType == JitSlotInt) ? IR_INT : IR_FLOAT;
      IrRef localRef = NewRef(localType);
      AddNode(IR_LOAD_LOCAL, localType, IrRef(), IrRef(), 0, 0.0, static_cast<uint32_t>(varIndex), 0, 0, 0, 0,
              JitSlotInvalid, currentPc_, startCodeIndex_);
      PushStack(localRef);
      ++traceLength_;
      Abort("load_local_return.3");
      return false;
    }

    case Inst_ArithAddLocal: {
      if (!RecordArithLocal(offset, IR_ADD_INT, IR_ADD_FLOAT)) {
        return false;
      }
      ++traceLength_;
      return true;
    }

    case Inst_ArithSubLocal: {
      if (!RecordArithLocal(offset, IR_SUB_INT, IR_SUB_FLOAT)) {
        return false;
      }
      ++traceLength_;
      return true;
    }

    case Inst_ArithMulLocal: {
      if (!RecordArithLocal(offset, IR_MUL_INT, IR_MUL_FLOAT)) {
        return false;
      }
      ++traceLength_;
      return true;
    }

    case Inst_ArithDivLocal: {
      if (!RecordArithLocal(offset, IR_DIV_INT, IR_DIV_FLOAT)) {
        return false;
      }
      ++traceLength_;
      return true;
    }

    case Inst_PopTop: {
      PopStack();
      ++traceLength_;
      return true;
    }

    case Inst_LoadGlobal: {
      const lang::vm::Slot *globalSlot = nullptr;
      if (offset < 0) {
        Abort("load_global");
        return false;
      }
      if (vm_.E().frame_->moduleObject != nullptr) {
        const auto &moduleCode = vm_.codes_[vm_.E().frame_->moduleObject->classCodeIndex];
        if (static_cast<size_t>(offset) < moduleCode.symbols.size()) {
          uint32_t nameId = vm_.SymInternId(vm_.E().frame_->moduleObject->classCodeIndex, offset);
          globalSlot = vm_.E().frame_->moduleObject->attrs.Find(nameId);
        }
      }
      if (globalSlot == nullptr && static_cast<size_t>(offset) < vm_.GlobalVars().size()) {
        globalSlot = &vm_.GlobalVars()[offset];
      }
      if (globalSlot == nullptr) {
        Abort("load_global.2");
        return false;
      }
      JitSlotType globalJitType = SlotTypeToJitSlotType(globalSlot->Type());
      IrType resultType;
      switch (globalJitType) {
        case JitSlotInt:
          resultType = IR_INT;
          break;
        case JitSlotFloat:
          resultType = IR_FLOAT;
          break;
        case JitSlotBool:
          resultType = IR_BOOL;
          break;
        case JitSlotObject:
          resultType = IR_PTR;
          break;
        case JitSlotClass:
          // Class constructor callable: the NewObject lowering consumes it.
          resultType = IR_PTR;
          break;
        default:
          Abort("load_global.3");
          return false;
      }
      IrRef resultRef = NewRef(resultType);
      // Every compiled global-load shape that decodes the raw slot needs a
      // side exit for its tag/encoding guard: inline ints (kTagInt), doubles
      // (top16 checks), objects (kTagObject before the pointer mask), bools
      // (exact true/false encodings) and class callables (kTagClass). A
      // global can rebind between trace invocations - an unchecked decode
      // misreads the new value's bits as the recorded type (object -> string
      // pointers dereferenced as Object*, unset/flipped bools collapsing to
      // false instead of the interpreter's NameError/truthiness). Resume pc
      // is the stack-neutral SafeResumePc: mid-expression loads must not
      // resume at their own pc (the receiver the model pushed is missing on
      // the frozen interpreter stack).
      uint32_t globalExitId = 0;
      if (resultType == IR_INT || resultType == IR_FLOAT || resultType == IR_BOOL || globalJitType == JitSlotObject ||
          globalJitType == JitSlotClass) {
        globalExitId = NewSideExit(startCodeIndex_, SafeResumePc()).exitId;
      }
      AddNode(IR_LOAD_GLOBAL, resultType, IrRef(), IrRef(), offset, 0.0, 0, 0, 0, globalExitId, 0, globalJitType,
              currentPc_, startCodeIndex_);
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_NewObject: {
      size_t argsSize = static_cast<size_t>(offset);
      // Pop initializer values from the virtual stack. The NewObject offset is
      // the number of attribute initializers the compiler pushed (class
      // defaults for Point(), or user-supplied values for Point(5, 3)).
      std::vector<IrRef> argRefs;
      argRefs.reserve(argsSize);
      for (size_t i = 0; i < argsSize; ++i) {
        if (stackRefMap_.empty()) {
          Abort("new_object");
          return false;
        }
        argRefs.push_back(PopStack());
      }
      // Reverse so argRefs[0] = initializer for flatAttrs[0] (the compiler
      // pushes initializers in symbol order, so PopStack yields them last
      // first - the runtime helper binds argv[i] to symbol i).
      std::reverse(argRefs.begin(), argRefs.end());
      // The runtime helper boxes each argv entry back into a raw Slot: every
      // initializer ref must be a boxable value (int/float/object/bool). A
      // void or unknown-type initializer (call result, string constant) would
      // need a representation the spiller does not implement - fall back to
      // the interpreter for those shapes.
      for (IrRef ref : argRefs) {
        if (ref.id >= nodes_.size()) {
          Abort("new_object.2");
          return false;
        }
        if (ref.type != IR_INT && ref.type != IR_FLOAT && ref.type != IR_PTR && ref.type != IR_BOOL &&
            ref.type != IR_STRING_SLOT) {
          Abort("new_object.3");
          return false;
        }
      }
      NoteArgRefs(argRefs);
      if (stackRefMap_.empty()) {
        Abort("new_object.4");
        return false;
      }
      IrRef classRef = PopStack();
      IrRef resultRef = NewRef(IR_PTR);
      // constIntVal = argsSize so JitNewObject knows the initializer count;
      // argRefs spill to the argv buffer passed as argValuesPtr. The runtime
      // helper binds argv[i] verbatim and only falls back to class constants
      // for void entries - matching the interpreter's initArgs binding.
      SideExit &exit = NewSideExit(startCodeIndex_, startPc_);
      AddNode(IR_NEW_OBJECT, IR_PTR, classRef, IrRef(), static_cast<ssize_t>(argsSize), 0.0, 0, 0, 0, exit.exitId, 0,
              JitSlotInvalid, currentPc_, startCodeIndex_)
        .argRefs = argRefs;
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_CallMethodImm: {
      size_t argsSize = static_cast<size_t>(offset) >> 24;
      size_t methodNameIdx = static_cast<size_t>(offset) & 0xFFFFFF;

      // Pop arg slots from virtual stack (collect refs before popping obj)
      // Args are pushed in order arg0, arg1, ... argN-1, so PopStack gives argN-1 first
      std::vector<IrRef> argRefs;
      argRefs.reserve(argsSize);
      for (size_t i = 0; i < argsSize; ++i) {
        if (stackRefMap_.empty()) {
          Abort("call_method_imm");
          return false;
        }
        argRefs.push_back(PopStack());
      }
      // Reverse so argRefs[0] = arg0, argRefs[1] = arg1, ...
      std::reverse(argRefs.begin(), argRefs.end());

      // Pop obj ref
      if (stackRefMap_.empty()) {
        Abort("call_method_imm.2");
        return false;
      }
      IrRef objRef = PopStack();

      // Get method name from constant pool
      auto &code = vm_.codes()[startCodeIndex_];
      const char *methodNameStr = code.constants[methodNameIdx].value.str;
      if (methodNameStr == nullptr) {
        Abort("call_method_imm.3");
        return false;
      }
      uint32_t internId = vm_.InternName(methodNameStr);

      // Try inlining: check if obj is a class instance with a known method
      auto &objSlot = *(vm_.CurrentStack().rbegin() + static_cast<ssize_t>(argsSize));
      bool canCallRuntime = false;
      if (objSlot.Type() == lang::vm::SlotObject) {
        auto *obj = objSlot.GetObject();
        if (obj != nullptr && obj->classCodeIndex != 0 && obj->classCodeIndex < vm_.codes().size()) {
          auto *methodCodeIdx = vm_.codes()[obj->classCodeIndex].methodTableFlat.Find(internId);
          if (methodCodeIdx != nullptr && *methodCodeIdx < vm_.codes().size()) {
            canCallRuntime = true;
            // Save state so we can roll back if inlining emits partial IR then fails
            size_t savedNodeCount = nodes_.size();
            size_t savedStackSz = stackRefMap_.size();
            size_t savedTraceLen = traceLength_;
            uint32_t savedExitId = nextSideExitId_;
            size_t savedExitCount = sideExits_.size();
            if (TryInlineMethod(vm_.codes()[*methodCodeIdx], *methodCodeIdx, objRef, argRefs, objSlot)) {
              return true;
            }
            // Rollback partial inlining state
            nodes_.resize(savedNodeCount);
            stackRefMap_.resize(savedStackSz);
            traceLength_ = savedTraceLen;
            nextSideExitId_ = savedExitId;
            sideExits_.resize(savedExitCount);
            // Fall through to runtime call fallback
          }
        }
      }
      if (!canCallRuntime) {
        Abort("call_method_imm.4");
        return false;
      }

      // Fallback: record runtime call. JitCallMethodRuntime reads the arg
      // values from a native stack array (argValuesPtr), so the arg refs are
      // carried through the IR and spilled by the compiler. On status != 0 the
      // compiled trace side-exits to the loop head (startPc_), where the
      // interpreter's operand stack sits at its loop-head depth; resuming
      // mid-body would mismatch the operand stack.
      for (const IrRef &arg : argRefs) {
        if (arg.type == IR_VOID) {
          Abort("call_method_imm.5");
          return false;
        }
      }
      NoteArgRefs(argRefs);
      SideExit &exit = NewSideExit(startCodeIndex_, startPc_);
      // The result's slot type is unknown until the callee runs (the call is
      // recorded before the interpreter executes it), so the result ref is
      // IR_VOID: RAW slot bits. Consumers decide soundness — a store writes
      // the raw slot (CompileStoreLocal's IR_VOID branch), arithmetic or
      // compares abort recording at their type checks, and the old
      // IR_INT-plus-tag-guard shape deopted through the call's own side exit
      // (resume at startPc_) on EVERY post-flip iteration, replaying the
      // committed loop-head window each time.
      IrRef resultRef = NewRef(IR_VOID);
      AddNode(IR_CALL_METHOD_RUNTIME, IR_VOID, objRef, IrRef(), static_cast<ssize_t>(internId), 0.0,
              static_cast<uint32_t>(argsSize), 0, 0, exit.exitId, 0, JitSlotInvalid, currentPc_, startCodeIndex_)
        .argRefs = argRefs;
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_LoadLocalCallMethodImm: {
      size_t argsSize = static_cast<size_t>(offset) >> 40;
      size_t localOffset = static_cast<size_t>(offset >> 24) & 0xFFFF;
      size_t methodNameIdx = static_cast<size_t>(offset) & 0xFFFFFF;

      if (localOffset >= vm_.E().frame_->vars.size()) {
        Abort("load_local_call_method_imm");
        return false;
      }
      auto &objSlot = vm_.E().frame_->vars[localOffset];
      if (objSlot.Type() != lang::vm::SlotObject || objSlot.GetObject() == nullptr) {
        Abort("load_local_call_method_imm.2");
        return false;
      }

      // Pop arg slots from virtual stack (collect refs before getting obj)
      std::vector<IrRef> argRefs;
      argRefs.reserve(argsSize);
      for (size_t i = 0; i < argsSize; ++i) {
        if (stackRefMap_.empty()) {
          Abort("load_local_call_method_imm.3");
          return false;
        }
        argRefs.push_back(PopStack());
      }
      std::reverse(argRefs.begin(), argRefs.end());

      // Get obj ref from local variable
      IrRef objRef = GetOrCreateLocalRef(static_cast<uint32_t>(localOffset), JitSlotObject);
      if (objRef.id == 0) {
        Abort("load_local_call_method_imm.4");
        return false;
      }

      // Get method name from constant pool
      auto &code = vm_.codes()[startCodeIndex_];
      const char *methodNameStr = code.constants[methodNameIdx].value.str;
      if (methodNameStr == nullptr) {
        Abort("load_local_call_method_imm.5");
        return false;
      }
      uint32_t internId = vm_.InternName(methodNameStr);

      // Try inlining: check if obj is a class instance with a known method
      bool canCallRuntime = false;
      if (objSlot.Type() == lang::vm::SlotObject) {
        auto *obj = objSlot.GetObject();
        if (obj != nullptr && obj->classCodeIndex != 0 && obj->classCodeIndex < vm_.codes().size()) {
          auto *methodCodeIdx = vm_.codes()[obj->classCodeIndex].methodTableFlat.Find(internId);
          if (methodCodeIdx != nullptr && *methodCodeIdx < vm_.codes().size()) {
            canCallRuntime = true;
            // Save state so we can roll back if inlining emits partial IR then fails
            size_t savedNodeCount = nodes_.size();
            size_t savedStackSz = stackRefMap_.size();
            size_t savedTraceLen = traceLength_;
            uint32_t savedExitId = nextSideExitId_;
            size_t savedExitCount = sideExits_.size();
            if (TryInlineMethod(vm_.codes()[*methodCodeIdx], *methodCodeIdx, objRef, argRefs, objSlot)) {
              return true;
            }
            nodes_.resize(savedNodeCount);
            stackRefMap_.resize(savedStackSz);
            traceLength_ = savedTraceLen;
            nextSideExitId_ = savedExitId;
            sideExits_.resize(savedExitCount);
            // Fall through to runtime call fallback
          }
        }
      }
      if (!canCallRuntime) {
        Abort("load_local_call_method_imm.6");
        return false;
      }

      // Fallback: record runtime call. JitCallMethodRuntime reads the arg
      // values from a native stack array (argValuesPtr), so the arg refs are
      // carried through the IR and spilled by the compiler. On status != 0 the
      // compiled trace side-exits to the loop head (startPc_), where the
      // interpreter's operand stack sits at its loop-head depth; resuming
      // mid-body would mismatch the operand stack.
      for (const IrRef &arg : argRefs) {
        if (arg.type == IR_VOID) {
          Abort("load_local_call_method_imm.7");
          return false;
        }
      }
      NoteArgRefs(argRefs);
      SideExit &exit = NewSideExit(startCodeIndex_, startPc_);
      // The result's slot type is unknown until the callee runs (the call is
      // recorded before the interpreter executes it), so the result ref is
      // IR_VOID: RAW slot bits. Consumers decide soundness — a store writes
      // the raw slot (CompileStoreLocal's IR_VOID branch), arithmetic or
      // compares abort recording at their type checks, and the old
      // IR_INT-plus-tag-guard shape deopted through the call's own side exit
      // (resume at startPc_) on EVERY post-flip iteration, replaying the
      // committed loop-head window each time.
      IrRef resultRef = NewRef(IR_VOID);
      AddNode(IR_CALL_METHOD_RUNTIME, IR_VOID, objRef, IrRef(), static_cast<ssize_t>(internId), 0.0,
              static_cast<uint32_t>(argsSize), 0, 0, exit.exitId, 0, JitSlotInvalid, currentPc_, startCodeIndex_)
        .argRefs = argRefs;
      PushStack(resultRef);
      ++traceLength_;
      return true;
    }

    case Inst_LoadIntrin: {
      // The intrinsic name slot: offset is the intrinsic's global-sym index,
      // which equals its IntrinsicType (VM::InstLoadIntrin switches on it
      // directly). Only the pure int() conversion is recordable - it is the
      // identity on IR_INT and a guarded truncation on IR_FLOAT (the loop
      // whitelist already rejects every other intrinsic by name, so reaching
      // here with another intrinsic means a whitelist/recorder drift).
      if (offset != static_cast<ssize_t>(lang::vm::intrinsic::IntrinsicType_int)) {
        Abort("load_intrin");
        return false;
      }
      // Marker node: carries the intrinsic type in constIntVal for the
      // CallIntrin case; LOAD_CONST_VOID is skipped by both compilers when
      // nothing consumes it (the marker is popped, never read numerically).
      IrRef markerRef = NewRef(IR_VOID);
      AddNode(IR_LOAD_CONST_VOID, IR_VOID, IrRef(), IrRef(), offset, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      PushStack(markerRef);
      ++traceLength_;
      return true;
    }

    case Inst_CallIntrin: {
      // offset is a plain arg count for kwargs-free calls (the only shape a
      // hot numeric loop produces): posCount == offset, no kwargs. The
      // intrinsic marker sits BELOW the args on the virtual stack (the
      // interpreter reads it at CurrentStack()[Size() - argsSize - 1]).
      if ((offset & kIntrinsicKwCallMark) != 0) {
        // Keyword-argument intrinsic calls are outside the loop whitelist;
        // their packed offset must never be read as an arg count here.
        Abort("call_intrin.kw");
        return false;
      }
      size_t argsSize = static_cast<size_t>(offset);
      if (stackRefMap_.size() < argsSize + 1) {
        Abort("call_intrin");
        return false;
      }
      std::vector<IrRef> argRefs;
      argRefs.reserve(argsSize);
      for (size_t k = 0; k < argsSize; k++) {
        argRefs.push_back(PopStack());
      }
      IrRef markerRef = PopStack();
      if (!recording_) {
        return false;
      }
      // Reverse to source order (the stack holds them top-down).
      std::reverse(argRefs.begin(), argRefs.end());
      const IrNode &markerNode = nodes_[markerRef.id];
      if (markerNode.opcode != IR_LOAD_CONST_VOID ||
          markerNode.constIntVal != static_cast<ssize_t>(lang::vm::intrinsic::IntrinsicType_int)) {
        // Non-int() intrinsics are side-effecting or shape-unknown - the
        // loop whitelist should have kept them out (LoadIntrin gate); a
        // drift here is a permanent shape problem.
        Abort("call_intrin.2");
        return false;
      }
      if (argsSize != 1) {
        Abort("call_intrin.3");
        return false;
      }
      IrRef argRef = argRefs[0];
      if (argRef.type == IR_INT) {
        // int(x) on an integer is the identity - reuse the value ref.
        PushStack(argRef);
      } else if (argRef.type == IR_FLOAT) {
        // int(f): truncate toward zero, but reject values outside the int64
        // range first (the interpreter throws OverflowError there; the raw
        // x86 conversion would be UB and arm64 would silently saturate).
        // The guards resume at a stack-neutral pc via SafeResumePc so the
        // interpreter re-executes the conversion and raises in place.
        size_t resumePc = SafeResumePc();
        IrRef lowRef = EmitLoadConstFloatRef(-9223372036854775808.0);
        EmitGuardCmpFloat(argRef, lowRef, IR_CMP_GE_FLOAT, resumePc, SideExit::kNormal);
        if (!recording_) {
          return false;
        }
        IrRef highRef = EmitLoadConstFloatRef(9223372036854775808.0);
        EmitGuardCmpFloat(argRef, highRef, IR_CMP_LT_FLOAT, resumePc, SideExit::kNormal);
        if (!recording_) {
          return false;
        }
        IrRef resultRef = NewRef(IR_INT);
        AddNode(IR_FLOAT_TO_INT, IR_INT, argRef, IrRef(), 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        PushStack(resultRef);
      } else {
        // Unknown-typed (IR_VOID fallback result) or non-numeric operands
        // cannot be typed soundly at record time.
        Abort("call_intrin.4");
        return false;
      }
      ++traceLength_;
      return true;
    }

    case Inst_ReturnVal: {
      Abort("return_val");
      return false;
    }

    default: {
      Abort("unsupported_inst");
      return false;
    }
  }
}

}  // namespace jit
}  // namespace lang
