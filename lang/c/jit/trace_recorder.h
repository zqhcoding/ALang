#ifndef __JIT_TRACE_RECORDER_H__
#define __JIT_TRACE_RECORDER_H__

#include "jit/ir.h"
#include "compiler/compiler.h"
#include <vector>
#include <unordered_map>
#include <unordered_set>

namespace lang {
namespace vm {
class VM;
struct Slot;
}  // namespace vm

namespace jit {

using lang::compiler::InstCall;

struct TraceRecorder {
  lang::vm::VM &vm_;

  bool recording_;
  size_t startCodeIndex_;
  size_t startPc_;
  // NOTE: this is the recording instruction's bytecode pc PLUS ONE — the
  // dispatch loop pre-increments E().frame_->pc (after ++E().ip_) before
  // RecordInstruction runs. currentPc_ - 1 is the instruction's own pc;
  // currentPc_ is its fall-through. Side-exit resume pcs are bytecode
  // instruction indices (see SafeResumePc) — misreading this off-by-one
  // silently skips the fall-through's first instruction.
  size_t currentPc_;

  std::vector<IrNode> nodes_;
  std::unordered_map<uint32_t, IrRef> localRefMap_;
  std::unordered_map<uint32_t, IrRef> constRefMap_;
  std::vector<IrRef> stackRefMap_;
  // IR ref ids already consumed as a subscript operand in this trace: the
  // compiled load chains treat the operand registers as scratch, so a
  // second subscript naming the same ref would read clobbered register
  // state (see the load_subscript recording note).
  std::unordered_set<uint32_t> subscriptOperandRefs_;
  // Set when a later IR node consumes one of the refs above. The compiled
  // subscript load treats those operand registers as scratch, so the trace
  // must be discarded (the interpreter keeps full semantics) instead of
  // letting the poisoned register value flow into the next consumer.
  bool consumedOperandReused_{false};

  // Per-instruction recording stream (entry-frame instructions only, one
  // entry per dispatched instruction): the bytecode pc of the instruction,
  // the virtual operand-stack depth BEFORE it executed, and the nodes_ index
  // at which its recording started. Powers SafeResumePc: a guard that fires
  // mid-trace must resume the interpreter at a pc whose bytecode stack depth
  // equals the loop-head depth (the interpreter's operand stack is frozen
  // there during compiled execution) without re-executing any statement the
  // compiled trace already committed.
  struct RecInst {
    size_t pc;
    size_t depthBefore;
    size_t nodeBefore;
  };
  std::vector<RecInst> recInsts_;
  size_t entryStackDepth_;

  std::vector<SideExit> sideExits_;
  uint32_t nextSideExitId_;

  size_t maxTraceLength_;
  size_t traceLength_;

  // Callee-skip state (frame-depth based). While the interpreter executes a
  // called method's bytecode, E().frameDepth_ is greater than the depth at which
  // recording started; every instruction observed in those frames is skipped
  // (return true, no IR). Recording resumes automatically when E().frameDepth_
  // returns to entryFrameDepth_ — no per-call bookkeeping and no reliance on
  // Return-type terminators, so void methods, native callees and frame-reuse
  // (tail-call) paths all desync-proof by construction.
  //
  // entryFrameDepth_ is 0 while not recording. skipInstrCount_ bounds the
  // total skipped instructions as a runaway guard (stuck coroutine switching
  // frames unexpectedly) — legitimate callee bodies stay far below it.
  size_t entryFrameDepth_;
  size_t skipInstrCount_;

  // PC-continuity tracking for mid-recording coro migration: after each
  // recorded instruction this is the pc the NEXT dispatched instruction must
  // land at (fall-through by default; the recorded taken-branch target for
  // branching instructions whose path the recorder followed). A dispatched
  // instruction landing elsewhere means the bound coroutine executed
  // instructions on another worker between the two recorded ones - the
  // recording must abort or the trace would splice statements out.
  size_t expectedNextPc_{0};
  bool hasExpectedNext_{false};

  // Coroutine the recording is bound to (E().currentCoro_ at Start; null for
  // main-code recording). Under the parallel runtime an open recording would
  // otherwise survive coro switches on the same worker and absorb other
  // coroutines' same-code instructions, closing franken-traces whose
  // back-edge no longer matches the recorded loop head.
  const void *boundCoro_;

  // Whether the most recent Abort() represents a permanently untraceable
  // loop shape (true - the VM bans the loop head) or an environmental
  // interruption such as a foreign coroutine switching in (false - the VM
  // only resets the hot counter so the loop can re-record later).
  bool abortBanWorthy_;

  static constexpr size_t kMaxTraceLength = 1024;
  static constexpr size_t kMaxSkipInstrs = 1 << 20;

  TraceRecorder(lang::vm::VM &vm)
      : vm_(vm),
        recording_(false),
        startCodeIndex_(0),
        startPc_(0),
        currentPc_(0),
        nextSideExitId_(1),
        maxTraceLength_(kMaxTraceLength),
        traceLength_(0),
        entryFrameDepth_(0),
        skipInstrCount_(0),
        boundCoro_(nullptr),
        abortBanWorthy_(true) {}

  void Start(size_t codeIndex, size_t pc);
  void Abort(const char *reason = "unspecified");
  size_t SafeResumePc();
  bool RecordInstruction(const InstCall &inst, ssize_t offset);
  bool RecordInstructionImpl(const InstCall &inst, ssize_t offset);
  Trace Finish();

  // True while the observed instruction belongs to the frame recording
  // started in (used by the VM's trace-finalize check so a callee-frame jump
  // whose offset numerically matches the loop head cannot finalize a trace).
  // Out-of-line: needs the complete VM type (E().frameDepth_).
  bool InEntryFrame() const;

  IrRef GetOrCreateLocalRef(uint32_t varIndex, JitSlotType expectedType);
  IrRef GetOrCreateConstRef(uint32_t constIndex, const compiler::Code &code);
  IrRef RecordSlotStackTop(JitSlotType expectedType);

  IrRef EmitGuardType(uint32_t varIndex, JitSlotType expectedType);
  IrRef EmitGuardCmpInt(IrRef a, IrRef b, IrOpcode cmpOp, size_t exitPc, uint32_t kindHint = 0);
  IrRef EmitGuardCmpFloat(IrRef a, IrRef b, IrOpcode cmpOp, size_t exitPc, uint32_t kindHint = 0);
  IrRef EmitGuardNoOverflow(IrRef result, IrRef a, IrRef b);
  IrRef EmitLoadConstIntRef(int64_t value);
  IrRef EmitLoadConstFloatRef(double value);

  bool RecordArithLocal(ssize_t offset, IrOpcode intOp, IrOpcode floatOp);
  bool RecordStoreAttrImm(ssize_t offset);

  // Inline simple method bodies (≤15 insts) into the current trace.
  // Maps callee's LocalVars (var 0=self, var 1..n=args) to caller's SSA refs.
  // On success, pushes the return value ref onto stackRefMap_.
  // On failure, leaves nodes_/stackRefMap_ untouched (caller may fall back).
  bool TryInlineMethod(const compiler::Code &calleeCode, size_t calleeCodeIndex, IrRef objRef,
                       const std::vector<IrRef> &argRefs, const lang::vm::Slot &objSlot);

  IrNode &AddNode(IrOpcode opcode, IrType resultType, IrRef a = IrRef(), IrRef b = IrRef(), ssize_t constIntVal = 0,
                  double constFloatVal = 0.0, uint32_t localIndex = 0, ssize_t runtimeFuncId = 0, uint32_t guardId = 0,
                  uint32_t exitId = 0, size_t jumpTarget = 0, JitSlotType expectedSlotType = JitSlotInvalid,
                  size_t srcPc = 0, size_t srcCodeIndex = 0);

  // Flag call/construction arguments that name a consumed subscript operand.
  // AddNode covers operandA/operandB; arg refs are attached after the node is
  // added, so the call sites run this check explicitly. The arm64 subscript
  // lowering consumes (overwrites) the entity/index registers - a callee
  // receiving such a ref would read a list-data pointer as its argument.
  void NoteArgRefs(const std::vector<IrRef> &argRefs);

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
