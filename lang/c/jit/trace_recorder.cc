#include "jit/trace_recorder.h"
#include "vm/vm.h"
#include "lexer/operator.h"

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
    default:
      return JitSlotInvalid;
  }
}

void TraceRecorder::Start(size_t codeIndex, size_t pc) {
  recording_ = true;
  startCodeIndex_ = codeIndex;
  startPc_ = pc;
  currentPc_ = pc;
  nodes_.clear();
  localRefMap_.clear();
  constRefMap_.clear();
  stackRefMap_.clear();
  sideExits_.clear();
  nextSideExitId_ = 0;
  traceLength_ = 0;
}

void TraceRecorder::Abort() {
  recording_ = false;
  nodes_.clear();
  localRefMap_.clear();
  constRefMap_.clear();
  stackRefMap_.clear();
  sideExits_.clear();
  nextSideExitId_ = 0;
  traceLength_ = 0;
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
  sideExits_.clear();
  nextSideExitId_ = 0;
  traceLength_ = 0;
  return trace;
}

IrNode &TraceRecorder::AddNode(IrOpcode opcode, IrType resultType, IrRef a, IrRef b, ssize_t constIntVal,
                               double constFloatVal, uint32_t localIndex, ssize_t runtimeFuncId, uint32_t guardId,
                               uint32_t exitId, size_t jumpTarget, JitSlotType expectedSlotType, size_t srcPc,
                               size_t srcCodeIndex) {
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
  sideExits_.push_back(exit);
  return sideExits_.back();
}

bool TraceRecorder::IsBackJump(ssize_t offset) const { return static_cast<size_t>(offset) < currentPc_; }

IrRef TraceRecorder::GetOrCreateLocalRef(uint32_t varIndex, JitSlotType expectedType) {
  auto it = localRefMap_.find(varIndex);
  if (it != localRefMap_.end()) {
    return it->second;
  }
  EmitGuardType(varIndex, expectedType);
  IrType irType;
  if (expectedType == JitSlotInt || expectedType == JitSlotObject) {
    irType = IR_INT;
  } else if (expectedType == JitSlotFloat) {
    irType = IR_FLOAT;
  } else if (expectedType == JitSlotBool) {
    irType = IR_BOOL;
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
    Abort();
    return IrRef();
  }
  constRefMap_[constIndex] = resultRef;
  return resultRef;
}

IrRef TraceRecorder::EmitGuardType(uint32_t varIndex, JitSlotType expectedType) {
  SideExit &exit = NewSideExit(startCodeIndex_, currentPc_ > 0 ? currentPc_ - 1 : 0);
  IrRef guardRef = NewRef(IR_BOOL);
  AddNode(IR_GUARD_TYPE, IR_BOOL, IrRef(), IrRef(), 0, 0.0, varIndex, 0, 0, exit.exitId, 0, expectedType, currentPc_,
          startCodeIndex_);
  return guardRef;
}

IrRef TraceRecorder::EmitGuardCmpInt(IrRef a, IrRef b, IrOpcode cmpOp, size_t exitPc) {
  SideExit &exit = NewSideExit(startCodeIndex_, exitPc);
  IrRef guardRef = NewRef(IR_BOOL);
  AddNode(IR_GUARD_CMP, IR_BOOL, a, b, 0, 0.0, 0, 0, static_cast<uint32_t>(cmpOp), exit.exitId, 0, JitSlotInvalid,
          currentPc_, startCodeIndex_);
  return guardRef;
}

IrRef TraceRecorder::EmitGuardCmpFloat(IrRef a, IrRef b, IrOpcode cmpOp, size_t exitPc) {
  SideExit &exit = NewSideExit(startCodeIndex_, exitPc);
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

bool TraceRecorder::RecordArithLocal(ssize_t offset, IrOpcode intOp, IrOpcode floatOp) {
  const auto aIdx = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 16);
  const auto bIdx = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  if (aIdx >= vm_.frame_->vars.size() || bIdx >= vm_.frame_->vars.size()) {
    Abort();
    return false;
  }
  const auto &aSlot = vm_.frame_->vars[aIdx];
  const auto &bSlot = vm_.frame_->vars[bIdx];
  if (aSlot.Type() == lang::vm::SlotInvalid || bSlot.Type() == lang::vm::SlotInvalid) {
    Abort();
    return false;
  }
  JitSlotType aJitType = SlotTypeToJitSlotType(aSlot.Type());
  JitSlotType bJitType = SlotTypeToJitSlotType(bSlot.Type());
  if ((aJitType != JitSlotInt && aJitType != JitSlotFloat) || (bJitType != JitSlotInt && bJitType != JitSlotFloat)) {
    Abort();
    return false;
  }
  IrRef aRef = GetOrCreateLocalRef(aIdx, aJitType);
  if (!recording_) return false;
  IrRef bRef = GetOrCreateLocalRef(bIdx, bJitType);
  if (!recording_) return false;

  IrOpcode arithOp;
  IrType resultType;
  IrRef effectiveA = aRef;
  IrRef effectiveB = bRef;

  if (aRef.type == IR_INT && bRef.type == IR_INT) {
    arithOp = intOp;
    resultType = IR_INT;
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
    Abort();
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
    Abort();
    return false;
  }
  const auto &objSlot = vm_.CurrentStack().Back();
  const auto &valueSlot = *(vm_.CurrentStack().rbegin() + 1);
  if (objSlot.Type() != lang::vm::SlotObject || objSlot.GetObject() == nullptr) {
    Abort();
    return false;
  }
  auto *obj = objSlot.GetObject();
  if (obj->flatAttrs.empty() || flatIdx >= obj->flatAttrs.size()) {
    Abort();
    return false;
  }
  JitSlotType valJitType = SlotTypeToJitSlotType(valueSlot.Type());
  if (valJitType != JitSlotInt && valJitType != JitSlotFloat) {
    Abort();
    return false;
  }
  if (stackRefMap_.size() < 2) {
    Abort();
    return false;
  }
  IrRef valRef = PopStack();
  IrRef objRef = PopStack();
  AddNode(IR_STORE_ATTR, IR_VOID, objRef, valRef, static_cast<ssize_t>(flatIdx), 0.0, 0, 0, 0, 0, 0, JitSlotInvalid,
          currentPc_, startCodeIndex_);
  traceLength_++;
  return true;
}

bool TraceRecorder::RecordInstruction(const InstCall &inst, ssize_t offset) {
  if (!recording_) {
    return false;
  }

  if (traceLength_ >= maxTraceLength_) {
    Abort();
    return false;
  }

  currentPc_ = vm_.frame_->pc;

  const auto &code = vm_.codes_[vm_.frame_->code];

  switch (inst.inst) {
    case Inst_LoadConst: {
      ssize_t constIndex = offset;
      if (constIndex < 0 || static_cast<size_t>(constIndex) >= code.constants.size()) {
        Abort();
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_LoadLocal: {
      uint32_t varIndex = static_cast<uint32_t>(offset);
      if (varIndex >= vm_.frame_->vars.size()) {
        Abort();
        return false;
      }
      const auto &slot = vm_.frame_->vars[varIndex];
      if (slot.Type() == lang::vm::SlotInvalid) {
        Abort();
        return false;
      }
      JitSlotType expectedType = SlotTypeToJitSlotType(slot.Type());
      if (expectedType != JitSlotInt && expectedType != JitSlotFloat && expectedType != JitSlotObject) {
        Abort();
        return false;
      }
      IrRef resultRef = GetOrCreateLocalRef(varIndex, expectedType);
      if (!recording_) {
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_StoreLocal:
    case Inst_StoreLocalFast: {
      uint32_t varIndex = static_cast<uint32_t>(offset);
      if (stackRefMap_.empty()) {
        Abort();
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort();
        return false;
      }
      IrRef valueRef = PopStack();
      AddNode(IR_STORE_LOCAL, IR_VOID, valueRef, IrRef(), 0, 0.0, varIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      localRefMap_.erase(varIndex);
      traceLength_++;
      return true;
    }

    case Inst_BinaryAdd: {
      if (stackRefMap_.size() < 2) {
        Abort();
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_BinarySub: {
      if (stackRefMap_.size() < 2) {
        Abort();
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_BinaryMul: {
      if (stackRefMap_.size() < 2) {
        Abort();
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_BinaryDiv: {
      if (stackRefMap_.size() < 2) {
        Abort();
        return false;
      }
      IrRef rhsRef = PopStack();
      IrRef lhsRef = PopStack();

      IrRef resultRef;
      if (lhsRef.type == IR_INT && rhsRef.type == IR_INT) {
        resultRef = NewRef(IR_INT);
        AddNode(IR_DIV_INT, IR_INT, lhsRef, rhsRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_BinaryMod: {
      if (stackRefMap_.size() < 2) {
        Abort();
        return false;
      }
      IrRef rhsRef = PopStack();
      IrRef lhsRef = PopStack();

      IrRef resultRef;
      if (lhsRef.type == IR_INT && rhsRef.type == IR_INT) {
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_BinaryAddConst: {
      uint32_t constIndex = static_cast<uint32_t>(offset);
      if (constIndex >= code.constants.size()) {
        Abort();
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort();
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_BinarySubConst: {
      uint32_t constIndex = static_cast<uint32_t>(offset);
      if (constIndex >= code.constants.size()) {
        Abort();
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort();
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_BinaryMulConst: {
      uint32_t constIndex = static_cast<uint32_t>(offset);
      if (constIndex >= code.constants.size()) {
        Abort();
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort();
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_BinaryDivConst: {
      uint32_t constIndex = static_cast<uint32_t>(offset);
      if (constIndex >= code.constants.size()) {
        Abort();
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort();
        return false;
      }
      IrRef lhsRef = PopStack();

      IrRef constRef = GetOrCreateConstRef(constIndex, code);
      if (!recording_) {
        return false;
      }
      IrRef resultRef;
      if (lhsRef.type == IR_INT && constRef.type == IR_INT) {
        resultRef = NewRef(IR_FLOAT);
        AddNode(IR_DIV_INT, IR_FLOAT, lhsRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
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
        Abort();
        return false;
      }
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_CompareJumpFalse: {
      ssize_t compareOp = offset >> 32;
      if (stackRefMap_.size() < 2) {
        Abort();
        return false;
      }
      IrRef rhsRef = PopStack();
      IrRef lhsRef = PopStack();

      if (lhsRef.type == IR_INT && rhsRef.type == IR_INT) {
        IrOpcode cmpOp = CompareOpToIrCmpInt(compareOp);
        if (cmpOp == IR_NOP) {
          Abort();
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(offset & 0xFFFFFFFFLL);
        EmitGuardCmpInt(lhsRef, rhsRef, cmpOp, jumpTarget);
      } else if (lhsRef.type == IR_FLOAT && rhsRef.type == IR_FLOAT) {
        IrOpcode cmpOp = CompareOpToIrCmpFloat(compareOp);
        if (cmpOp == IR_NOP) {
          Abort();
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(offset & 0xFFFFFFFFLL);
        EmitGuardCmpFloat(lhsRef, rhsRef, cmpOp, jumpTarget);
      } else {
        Abort();
        return false;
      }
      if (!recording_) {
        return false;
      }
      traceLength_++;
      return true;
    }

    case Inst_CompareLocalConstJumpFalse: {
      const auto packed = static_cast<uint64_t>(offset);
      const auto compareOp = static_cast<ssize_t>(packed >> 56);
      const auto localIndex = static_cast<uint32_t>((packed >> 40) & 0xFFFFULL);
      const auto constIndex = static_cast<uint32_t>((packed >> 24) & 0xFFFFULL);

      if (localIndex >= vm_.frame_->vars.size()) {
        Abort();
        return false;
      }
      const auto &localSlot = vm_.frame_->vars[localIndex];
      if (localSlot.Type() == lang::vm::SlotInvalid) {
        Abort();
        return false;
      }
      JitSlotType localJitType = SlotTypeToJitSlotType(localSlot.Type());
      if (localJitType != JitSlotInt && localJitType != JitSlotFloat) {
        Abort();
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
          Abort();
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        EmitGuardCmpInt(localRef, constRef, cmpOp, jumpTarget);
      } else if (localRef.type == IR_FLOAT && constRef.type == IR_FLOAT) {
        IrOpcode cmpOp = CompareOpToIrCmpFloat(compareOp);
        if (cmpOp == IR_NOP) {
          Abort();
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        EmitGuardCmpFloat(localRef, constRef, cmpOp, jumpTarget);
      } else {
        Abort();
        return false;
      }
      if (!recording_) {
        return false;
      }
      traceLength_++;
      return true;
    }

    case Inst_CompareLocalLocalJumpFalse: {
      const auto packed = static_cast<uint64_t>(offset);
      const auto compareOp = static_cast<ssize_t>(packed >> 56);
      const auto aIdx = static_cast<uint32_t>((packed >> 40) & 0xFFFFULL);
      const auto bIdx = static_cast<uint32_t>((packed >> 24) & 0xFFFFULL);

      if (aIdx >= vm_.frame_->vars.size() || bIdx >= vm_.frame_->vars.size()) {
        Abort();
        return false;
      }
      const auto &aSlot = vm_.frame_->vars[aIdx];
      const auto &bSlot = vm_.frame_->vars[bIdx];
      if (aSlot.Type() == lang::vm::SlotInvalid || bSlot.Type() == lang::vm::SlotInvalid) {
        Abort();
        return false;
      }
      JitSlotType aJitType = SlotTypeToJitSlotType(aSlot.Type());
      JitSlotType bJitType = SlotTypeToJitSlotType(bSlot.Type());
      if ((aJitType != JitSlotInt && aJitType != JitSlotFloat) ||
          (bJitType != JitSlotInt && bJitType != JitSlotFloat)) {
        Abort();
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
          Abort();
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        EmitGuardCmpInt(aRef, bRef, cmpOp, jumpTarget);
      } else if (aRef.type == IR_FLOAT && bRef.type == IR_FLOAT) {
        IrOpcode cmpOp = CompareOpToIrCmpFloat(compareOp);
        if (cmpOp == IR_NOP) {
          Abort();
          return false;
        }
        size_t jumpTarget = static_cast<size_t>(packed & 0xFFFFFFULL);
        EmitGuardCmpFloat(aRef, bRef, cmpOp, jumpTarget);
      } else {
        Abort();
        return false;
      }
      if (!recording_) {
        return false;
      }
      traceLength_++;
      return true;
    }

    case Inst_Jump: {
      if (IsBackJump(offset) && static_cast<size_t>(offset) == startPc_) {
        AddNode(IR_JUMP, IR_VOID, IrRef(), IrRef(), 0, 0.0, 0, 0, 0, 0, startPc_, JitSlotInvalid, currentPc_,
                startCodeIndex_);
        traceLength_++;
        return true;
      } else {
        Abort();
        return false;
      }
    }

    case Inst_IncLocal: {
      const auto localIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) >> 16);
      const auto constIndex = static_cast<uint32_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
      if (localIndex >= vm_.frame_->vars.size()) {
        Abort();
        return false;
      }
      const auto &localSlot = vm_.frame_->vars[localIndex];
      if (localSlot.Type() == lang::vm::SlotInvalid) {
        Abort();
        return false;
      }
      JitSlotType localJitType = SlotTypeToJitSlotType(localSlot.Type());
      if (localJitType != JitSlotInt && localJitType != JitSlotFloat) {
        Abort();
        return false;
      }
      if (localSlot.Type() == lang::vm::SlotObject) {
        Abort();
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
        Abort();
        return false;
      }

      IrRef addResult = NewRef(resultType);
      AddNode(arithOp, resultType, effectiveLocal, effectiveConst, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      AddNode(IR_STORE_LOCAL, IR_VOID, addResult, IrRef(), 0, 0.0, localIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      localRefMap_.erase(localIndex);
      traceLength_++;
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
      traceLength_++;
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
      traceLength_++;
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
      traceLength_++;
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
      traceLength_++;
      return true;
    }

    case Inst_DivLocalInt: {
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
      IrRef divResult = NewRef(IR_FLOAT);
      AddNode(IR_DIV_INT, IR_FLOAT, localRef, constRef, 0, 0.0, 0, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      AddNode(IR_STORE_LOCAL, IR_VOID, divResult, IrRef(), 0, 0.0, localIndex, 0, 0, 0, 0, JitSlotInvalid, currentPc_,
              startCodeIndex_);
      localRefMap_.erase(localIndex);
      traceLength_++;
      return true;
    }

    case Inst_LoadSubscript: {
      if (stackRefMap_.size() < 2) {
        Abort();
        return false;
      }
      const auto &indexSlot = vm_.CurrentStack().Back();
      const auto &entitySlot = *(vm_.CurrentStack().rbegin() + 1);
      if (entitySlot.Type() != lang::vm::SlotObject || entitySlot.GetObject() == nullptr) {
        Abort();
        return false;
      }
      if (indexSlot.Type() != lang::vm::SlotInt) {
        Abort();
        return false;
      }
      using lang::vm::Array;
      using lang::vm::Object;
      Object *arrayObj = entitySlot.GetObject();
      if (arrayObj->arrayData == nullptr) {
        Abort();
        return false;
      }
      Array *arr = arrayObj->arrayData;
      ssize_t idx = indexSlot.GetInt();
      if (idx < 0 || static_cast<size_t>(idx) >= arr->elements.size()) {
        Abort();
        return false;
      }
      const auto &elemSlot = arr->elements[static_cast<size_t>(idx)];
      JitSlotType elemJitType = SlotTypeToJitSlotType(elemSlot.Type());
      if (elemJitType != JitSlotInt && elemJitType != JitSlotFloat) {
        Abort();
        return false;
      }
      IrRef idxRef = PopStack();
      IrRef entityRef = PopStack();
      if (entityRef.type != IR_INT || idxRef.type != IR_INT) {
        Abort();
        return false;
      }
      SideExit &exit = NewSideExit(vm_.frame_->code, static_cast<size_t>(currentPc_));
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
      traceLength_++;
      return true;
    }

    case Inst_LoadAttr: {
      if (vm_.CurrentStack().Empty()) {
        Abort();
        return false;
      }
      const auto &objSlot = vm_.CurrentStack().Back();
      if (objSlot.Type() != lang::vm::SlotObject || objSlot.GetObject() == nullptr) {
        Abort();
        return false;
      }
      auto *obj = objSlot.GetObject();
      if (obj->flatAttrs.empty()) {
        Abort();
        return false;
      }
      // Check for compile-time-known flat attr index
      auto *flatVal = vm_.codes()[vm_.frame_->code].symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
      if (flatVal == nullptr) {
        Abort();
        return false;
      }
      size_t flatIdx = *flatVal;
      if (flatIdx >= obj->flatAttrs.size()) {
        Abort();
        return false;
      }
      const auto &attrSlot = obj->flatAttrs[flatIdx];
      JitSlotType attrJitType = SlotTypeToJitSlotType(attrSlot.Type());
      if (attrJitType != JitSlotInt && attrJitType != JitSlotFloat) {
        Abort();
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort();
        return false;
      }
      IrRef objRef = PopStack();
      IrType resultType = (attrJitType == JitSlotInt) ? IR_INT : IR_FLOAT;
      IrRef resultRef = NewRef(resultType);
      AddNode(IR_LOAD_ATTR, resultType, objRef, IrRef(), static_cast<ssize_t>(flatIdx), 0.0, 0, 0, 0, 0, 0,
              JitSlotInvalid, currentPc_, startCodeIndex_);
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_LoadAttrImm: {
      if (vm_.CurrentStack().Empty()) {
        Abort();
        return false;
      }
      const auto &objSlot = vm_.CurrentStack().Back();
      if (objSlot.Type() != lang::vm::SlotObject || objSlot.GetObject() == nullptr) {
        Abort();
        return false;
      }
      auto *obj = objSlot.GetObject();
      if (obj->flatAttrs.empty()) {
        Abort();
        return false;
      }
      // Flat index is the instruction offset directly (no hash lookup needed)
      size_t flatIdx = static_cast<size_t>(offset);
      if (flatIdx >= obj->flatAttrs.size()) {
        Abort();
        return false;
      }
      const auto &attrSlot = obj->flatAttrs[flatIdx];
      JitSlotType attrJitType = SlotTypeToJitSlotType(attrSlot.Type());
      if (attrJitType != JitSlotInt && attrJitType != JitSlotFloat) {
        Abort();
        return false;
      }
      if (stackRefMap_.empty()) {
        Abort();
        return false;
      }
      IrRef objRef = PopStack();
      IrType resultType = (attrJitType == JitSlotInt) ? IR_INT : IR_FLOAT;
      IrRef resultRef = NewRef(resultType);
      AddNode(IR_LOAD_ATTR, resultType, objRef, IrRef(), static_cast<ssize_t>(flatIdx), 0.0, 0, 0, 0, 0, 0,
              JitSlotInvalid, currentPc_, startCodeIndex_);
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_StoreAttr: {
      // Resolve flat index from symIdxToFlatAttrIndex, then delegate to store logic
      auto *flatVal = vm_.codes()[vm_.frame_->code].symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
      if (flatVal == nullptr) {
        Abort();
        return false;
      }
      offset = static_cast<ssize_t>(*flatVal);
      return RecordStoreAttrImm(offset);
    }
    case Inst_StoreAttrImm: {
      return RecordStoreAttrImm(offset);
    }

    case Inst_LoadLocalReturn: {
      ssize_t varIndex = offset;
      if (varIndex < 0 || static_cast<size_t>(varIndex) >= vm_.frame_->vars.size()) {
        Abort();
        return false;
      }
      const auto &localSlot = vm_.frame_->vars[varIndex];
      JitSlotType localJitType = SlotTypeToJitSlotType(localSlot.Type());
      if (localJitType != JitSlotInt && localJitType != JitSlotFloat) {
        Abort();
        return false;
      }
      IrType localType = (localJitType == JitSlotInt) ? IR_INT : IR_FLOAT;
      IrRef localRef = NewRef(localType);
      AddNode(IR_LOAD_LOCAL, localType, IrRef(), IrRef(), 0, 0.0, static_cast<uint32_t>(varIndex), 0, 0, 0, 0,
              JitSlotInvalid, currentPc_, startCodeIndex_);
      PushStack(localRef);
      traceLength_++;
      Abort();
      return false;
    }

    case Inst_ArithAddLocal: {
      if (!RecordArithLocal(offset, IR_ADD_INT, IR_ADD_FLOAT)) return false;
      traceLength_++;
      return true;
    }

    case Inst_ArithSubLocal: {
      if (!RecordArithLocal(offset, IR_SUB_INT, IR_SUB_FLOAT)) return false;
      traceLength_++;
      return true;
    }

    case Inst_ArithMulLocal: {
      if (!RecordArithLocal(offset, IR_MUL_INT, IR_MUL_FLOAT)) return false;
      traceLength_++;
      return true;
    }

    case Inst_ArithDivLocal: {
      if (!RecordArithLocal(offset, IR_DIV_INT, IR_DIV_FLOAT)) return false;
      traceLength_++;
      return true;
    }

    case Inst_PopTop: {
      PopStack();
      traceLength_++;
      return true;
    }

    case Inst_CallMethodImm: {
      size_t argsSize = static_cast<size_t>(offset) >> 24;
      size_t methodNameIdx = static_cast<size_t>(offset) & 0xFFFFFF;

      // Pop arg slots from virtual stack (if any)
      for (size_t i = 0; i < argsSize; i++) {
        if (stackRefMap_.empty()) {
          Abort();
          return false;
        }
        PopStack();
      }

      // Pop obj ref
      if (stackRefMap_.empty()) {
        Abort();
        return false;
      }
      IrRef objRef = PopStack();

      // Get method name InternId from constant pool
      auto &code = vm_.codes()[startCodeIndex_];
      const char *methodNameStr = code.constants[methodNameIdx].value.str;
      if (methodNameStr == nullptr) {
        Abort();
        return false;
      }
      uint32_t internId = vm_.InternName(methodNameStr);

      // Record the method call runtime node
      IrRef resultRef = NewRef(IR_INT);
      AddNode(IR_CALL_METHOD_RUNTIME, IR_INT, objRef, IrRef(), static_cast<ssize_t>(internId), 0.0,
              static_cast<uint32_t>(argsSize), 0, 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_LoadLocalCallMethodImm: {
      size_t argsSize = static_cast<size_t>(offset) >> 40;
      size_t localOffset = static_cast<size_t>(offset >> 24) & 0xFFFF;
      size_t methodNameIdx = static_cast<size_t>(offset) & 0xFFFFFF;

      // Pop arg slots from virtual stack (if any)
      for (size_t i = 0; i < argsSize; i++) {
        if (stackRefMap_.empty()) {
          Abort();
          return false;
        }
        PopStack();
      }

      // Get obj ref from local variable
      IrRef objRef = GetOrCreateLocalRef(static_cast<uint32_t>(localOffset), JitSlotObject);
      if (objRef.id == 0) {
        Abort();
        return false;
      }

      // Get method name InternId from constant pool
      auto &code = vm_.codes()[startCodeIndex_];
      const char *methodNameStr = code.constants[methodNameIdx].value.str;
      if (methodNameStr == nullptr) {
        Abort();
        return false;
      }
      uint32_t internId = vm_.InternName(methodNameStr);

      // Record the method call runtime node
      IrRef resultRef = NewRef(IR_INT);
      AddNode(IR_CALL_METHOD_RUNTIME, IR_INT, objRef, IrRef(), static_cast<ssize_t>(internId), 0.0,
              static_cast<uint32_t>(argsSize), 0, 0, 0, 0, JitSlotInvalid, currentPc_, startCodeIndex_);
      PushStack(resultRef);
      traceLength_++;
      return true;
    }

    case Inst_ReturnVal: {
      Abort();
      return false;
    }

    default: {
      Abort();
      return false;
    }
  }
}

}  // namespace jit
}  // namespace lang
