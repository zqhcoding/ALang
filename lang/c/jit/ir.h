#ifndef __JIT_IR_H__
#define __JIT_IR_H__

#include "common/platform.h"
#include <cstdint>
#include <vector>
#include <string>
#ifndef _WIN32
#include <sys/mman.h>
#else
#include <windows.h>
#endif

namespace lang {
namespace jit {

enum IrType {
  IR_VOID,
  IR_INT,
  IR_FLOAT,
  IR_PTR,
  IR_BOOL,
  IR_STRING_SLOT,  // Full Slot bits, including the owned or interned string tag.
};

enum IrOpcode {
  IR_NOP,

  IR_LOAD_CONST_INT,
  IR_LOAD_CONST_FLOAT,
  IR_LOAD_CONST_VOID,

  IR_LOAD_LOCAL,
  IR_STORE_LOCAL,

  IR_ADD_INT,
  IR_SUB_INT,
  IR_MUL_INT,
  IR_DIV_INT,
  IR_MOD_INT,

  IR_ADD_FLOAT,
  IR_SUB_FLOAT,
  IR_MUL_FLOAT,
  IR_DIV_FLOAT,
  IR_MOD_FLOAT,

  IR_INT_TO_FLOAT,
  IR_FLOAT_TO_INT,

  IR_NEG_INT,
  IR_NEG_FLOAT,

  IR_CMP_LT_INT,
  IR_CMP_LE_INT,
  IR_CMP_EQ_INT,
  IR_CMP_NE_INT,
  IR_CMP_GT_INT,
  IR_CMP_GE_INT,

  IR_CMP_LT_FLOAT,
  IR_CMP_LE_FLOAT,
  IR_CMP_EQ_FLOAT,
  IR_CMP_NE_FLOAT,
  IR_CMP_GT_FLOAT,
  IR_CMP_GE_FLOAT,

  IR_GUARD_TYPE,
  IR_GUARD_CMP,
  IR_GUARD_NO_OVERFLOW,

  IR_JUMP,
  IR_SIDE_EXIT,

  IR_CALL_RUNTIME,

  IR_LOAD_SUBSCRIPT_INT,
  IR_LOAD_SUBSCRIPT_INTMODE,
  IR_LOAD_SUBSCRIPT_FLOAT,
  IR_LOAD_SUBSCRIPT_STRING,
  IR_LOAD_SUBSCRIPT_DICT,
  IR_STORE_SUBSCRIPT_DICT,

  IR_LOAD_CONST_PTR,

  IR_LOAD_ATTR,
  IR_STORE_ATTR,

  IR_CALL_METHOD_RUNTIME,

  IR_LOAD_GLOBAL,
  IR_NEW_OBJECT,

  IR_OPCODE_END,
};

enum JitSlotType {
  JitSlotInvalid = 0,
  JitSlotBool = 1,
  JitSlotInt = 2,
  JitSlotFloat = 3,
  JitSlotString = 4,
  JitSlotObject = 5,
  // Class (constructor callable) slots: the NewObject lowering consumes the
  // reference and re-attaches the kTagClass encoding to the masked pointer;
  // a global typed JitSlotClass carries a tag guard so a rebinding deopts.
  JitSlotClass = 6,
};

struct IrRef {
  uint32_t id;
  IrType type;

  IrRef() : id(0), type(IR_VOID) {}
  IrRef(uint32_t id_, IrType type_) : id(id_), type(type_) {}
};

struct IrNode {
  IrOpcode opcode;
  IrType resultType;

  IrRef operandA;
  IrRef operandB;

  ssize_t constIntVal;
  double constFloatVal;

  uint32_t localIndex;

  ssize_t runtimeFuncId;

  uint32_t guardId;
  uint32_t exitId;

  // Type guards carry two resume points: exitId serves the body-emitted
  // check (fires mid-loop with the compiled prefix committed, resumes at the
  // safe mid-body pc), entryExitId serves the prologue-emitted check (fires
  // at trace entry before any loop bytecode ran, resumes at the loop head).
  // Zero for every other opcode.
  uint32_t entryExitId;

  uint32_t jumpTarget;

  JitSlotType expectedSlotType;

  // Argument value refs for IR_CALL_METHOD_RUNTIME. The recorder collects the
  // popped argument refs (argRefs[0] = arg0, ...) and the compilers spill them
  // to a native stack array passed to JitCallMethodRuntime as argValuesPtr.
  std::vector<IrRef> argRefs;

  uint32_t srcPc;
  size_t srcCodeIndex;

  IrNode()
      : opcode(IR_NOP),
        resultType(IR_VOID),
        operandA(),
        operandB(),
        constIntVal(0),
        constFloatVal(0.0),
        localIndex(0),
        runtimeFuncId(0),
        guardId(0),
        exitId(0),
        entryExitId(0),
        jumpTarget(0),
        expectedSlotType(JitSlotInvalid),
        argRefs(),
        srcPc(0),
        srcCodeIndex(0) {}

  const char *OpcodeName() const;
  const char *TypeName() const;
};

struct SideExit {
  uint32_t exitId;
  size_t codeIndex;
  uint32_t pc;
  // The owning trace's loopStartPc: the side-exit stub passes it to
  // JitSideExitHandler so eviction resets the trace's real cache key
  // (JitHotKey(codeIndex, loopStartPc)), not one derived from this exit's
  // own resume pc.
  uint32_t tracePc;
  // Fitness classification (read by VM::HandleJitSideExit from the cached
  // trace, no ABI change): kLoopEnd exits are the loop's own condition
  // failing after a full native run - healthy, the trace stays cached;
  // kFlipResume exits resume at the loop head because the recorded branch
  // direction flipped - rare flips are healthy (counted toward the churn
  // ratio), every-iteration flips evict; kNormal exits (type guards,
  // range checks, mid-body resume points) are persistent-shape suspects and
  // count toward the churn ratio too.
  static constexpr uint32_t kNormal = 0;
  static constexpr uint32_t kLoopEnd = 1;
  static constexpr uint32_t kFlipResume = 2;
  uint32_t kind{kNormal};
  std::vector<IrRef> liveVars;
};

struct Trace {
  uint64_t key;
  size_t codeIndex;
  uint32_t loopStartPc;
  uint32_t loopEndPc;

  std::vector<IrNode> nodes;
  std::vector<SideExit> exits;

  uint8_t *nativeCode;
  size_t nativeCodeSize;
  uint32_t nativeEntryOffset;

  bool isCompiled;
  uint32_t traceId;

  Trace()
      : key(0),
        codeIndex(0),
        loopStartPc(0),
        loopEndPc(0),
        nativeCode(nullptr),
        nativeCodeSize(0),
        nativeEntryOffset(0),
        isCompiled(false),
        traceId(0) {}

  ~Trace() {
    if (nativeCode != nullptr && nativeCodeSize > 0) {
#ifdef _WIN32
      VirtualFree(nativeCode, 0, MEM_RELEASE);
#else
      munmap(nativeCode, nativeCodeSize);
#endif
    }
    nativeCode = nullptr;
  }
};

}  // namespace jit
}  // namespace lang

#endif  // __JIT_IR_H__
