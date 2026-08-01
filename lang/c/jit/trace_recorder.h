#ifndef __JIT_TRACE_RECORDER_H__
#define __JIT_TRACE_RECORDER_H__

#include "jit/ir.h"
#include "compiler/compiler.h"
#include <vector>
#include <unordered_map>

namespace lang {
namespace vm {
class VM;
class Slot;
}  // namespace vm

namespace jit {

using lang::compiler::InstCall;

struct TraceRecorder {
  lang::vm::VM &vm_;

  bool recording_;
  size_t startCodeIndex_;
  size_t startPc_;
  size_t currentPc_;

  std::vector<IrNode> nodes_;
  std::unordered_map<uint32_t, IrRef> localRefMap_;
  std::unordered_map<uint32_t, IrRef> constRefMap_;
  std::vector<IrRef> stackRefMap_;

  std::vector<SideExit> sideExits_;
  uint32_t nextSideExitId_;

  size_t maxTraceLength_;
  size_t traceLength_;
  size_t inlineSkipDepth_;

  static constexpr size_t kMaxTraceLength = 1024;

  TraceRecorder(lang::vm::VM &vm)
      : vm_(vm),
        recording_(false),
        startCodeIndex_(0),
        startPc_(0),
        currentPc_(0),
        nextSideExitId_(0),
        maxTraceLength_(kMaxTraceLength),
        traceLength_(0),
        inlineSkipDepth_(0) {}

  void Start(size_t codeIndex, size_t pc);
  void Abort();
  bool RecordInstruction(const InstCall &inst, ssize_t offset);
  Trace Finish();

  IrRef GetOrCreateLocalRef(uint32_t varIndex, JitSlotType expectedType);
  IrRef GetOrCreateConstRef(uint32_t constIndex, const compiler::Code &code);
  IrRef RecordSlotStackTop(JitSlotType expectedType);

  IrRef EmitGuardType(uint32_t varIndex, JitSlotType expectedType);
  IrRef EmitGuardCmpInt(IrRef a, IrRef b, IrOpcode cmpOp, size_t exitPc);
  IrRef EmitGuardCmpFloat(IrRef a, IrRef b, IrOpcode cmpOp, size_t exitPc);
  IrRef EmitGuardNoOverflow(IrRef result, IrRef a, IrRef b);

  bool RecordArithLocal(ssize_t offset, IrOpcode intOp, IrOpcode floatOp);
  bool RecordStoreAttrImm(ssize_t offset);

  // Inline simple method bodies (≤15 insts) into the current trace.
  // Maps callee's LocalVars (var 0=self, var 1..n=args) to caller's SSA refs.
  // On success, pushes the return value ref onto stackRefMap_.
  // On failure, leaves nodes_/stackRefMap_ untouched (caller may fall back).
  bool TryInlineMethod(const compiler::Code &calleeCode, size_t calleeCodeIndex, IrRef objRef,
                       const std::vector<IrRef> &argRefs,
                       const lang::vm::Slot &objSlot);

  IrNode &AddNode(IrOpcode opcode, IrType resultType, IrRef a = IrRef(), IrRef b = IrRef(), ssize_t constIntVal = 0,
                  double constFloatVal = 0.0, uint32_t localIndex = 0, ssize_t runtimeFuncId = 0, uint32_t guardId = 0,
                  uint32_t exitId = 0, size_t jumpTarget = 0, JitSlotType expectedSlotType = JitSlotInvalid,
                  size_t srcPc = 0, size_t srcCodeIndex = 0);

  IrRef NewRef(IrType type);

  SideExit &NewSideExit(size_t codeIndex, size_t pc);

  bool IsBackJump(ssize_t offset) const;
  size_t GetNodeCount() const { return nodes_.size(); }

  void PushStack(IrRef ref) { stackRefMap_.push_back(ref); }
  IrRef PopStack() {
    IrRef ref = stackRefMap_.back();
    stackRefMap_.pop_back();
    return ref;
  }
  IrRef StackTop() const { return stackRefMap_.back(); }
};

}  // namespace jit
}  // namespace lang

#endif  // __JIT_TRACE_RECORDER_H__
