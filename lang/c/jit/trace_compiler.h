#ifndef __JIT_TRACE_COMPILER_H__
#define __JIT_TRACE_COMPILER_H__

#include "jit/ir.h"
#include "jit/x86_emitter.h"
#include <vector>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <unordered_set>

namespace lang {
namespace jit {

struct TraceCompiler {
  Trace &trace_;

  std::vector<uint8_t> nativeCode_;
  X86Emitter emitter_;

  std::unordered_map<uint32_t, X86Emitter::Reg> irRefToGpReg_;
  std::unordered_map<uint32_t, X86Emitter::XmmReg> irRefToXmmReg_;

  uint32_t nextGpReg_;
  uint32_t nextXmmReg_;
  std::vector<X86Emitter::Reg> freeGpRegs_;
  std::vector<X86Emitter::XmmReg> freeXmmRegs_;
  std::unordered_map<uint32_t, size_t> lastUseGp_;
  std::unordered_map<uint32_t, size_t> lastUseXmm_;
  // Ref ids whose register carries a JitNewObject construction pin (released
  // at the value's last use or immediately for dead results).
  std::unordered_set<uint32_t> newObjectResultIds_;
  // IR_GUARD_TYPE node indices emitted inside the loop body instead of the
  // prologue: their local is stored within the trace with a value whose tag
  // can differ from the guard's expectation, so the once-at-entry check
  // cannot vouch for later reloads and the check must re-run per iteration.
  std::unordered_set<uint32_t> inlineTypeGuardNodes_;
  // Forward branch sites (from the fallback-call three-way status check) to
  // the shared park / exception stubs, patched after stub emission.
  std::vector<size_t> parkPatches_;
  std::vector<size_t> exceptionPatches_;

#ifdef _WIN32
  static constexpr uint32_t kMaxGpRegs = 8;  // pool excludes R15 (hoisted tag-constant reg)
#else
  static constexpr uint32_t kMaxGpRegs = 10;  // pool excludes R15 (hoisted tag-constant reg)
#endif
  static constexpr uint32_t kMaxXmmRegs = 16;

  // Constant-fold analysis (per compile): for each IR_LOAD_CONST_INT ref, how
  // many uses it has in total vs how many fold into a consumer's immediate
  // operand form (ADD/SUB/MUL). A constant whose uses all fold is never
  // materialized in a register.
  std::unordered_map<uint32_t, uint32_t> constUseAll_;
  std::unordered_map<uint32_t, uint32_t> constUseFoldable_;

  std::vector<size_t> sideExitOffsets_;
  struct GuardPatchInfo {
    size_t patchOffset;
    uint32_t exitId;
  };
  std::vector<GuardPatchInfo> guardPatches_;
  // Per-exit in-flight stack bytes (x86 only): guards that fire MID-
  // instruction - while the instruction's caller-saved pushes are still on
  // the stack (attr-load / subscript-load / runtime-call helper frames) -
  // jump to their side-exit stub with rsp below the prologue state. The
  // stub's pop sequence assumes the prologue state, so each such exit's stub
  // first discards the in-flight bytes. arm64 needs no counterpart: its
  // helpers spill into the fixed prologue frame (no dynamic pushes), so SP
  // is identical at every guard point.
  std::unordered_map<uint32_t, uint32_t> exitStackFixup_;
  // Int STORE_LOCAL overflow commits: on the Int47 range-check failure the
  // side-exit stub first commits the boxed store (JitCommitBoxedLocalAt)
  // before resuming the interpreter, because the exit's resume pc is past the
  // store instruction. Keyed by exitId; the value register is still live when
  // the stub starts (nothing clobbers caller-saved IR regs between the JNE
  // and the stub).
  struct StoreCommitInfo {
    uint32_t exitId;
    uint8_t valueReg;  // X86Emitter::Reg holding the full int64 value
    uint32_t localIndex;
  };
  std::vector<StoreCommitInfo> storeCommits_;
  // Failed attr stores replay through the interpreter: the status-failure
  // branch jumps to a per-site stub that pushes the operands back onto the
  // interpreter's operand stack (JitReplayStoreAttr) and joins the generic
  // side-exit path, which resumes at the store's own pc. Offsets are in the
  // in-flight stack frame (the 9-register spill area the store call built);
  // a negative spill offset means the value still lives in the register
  // (callee-saved, untouched by the helper).
  struct AttrRedoStub {
    uint32_t exitId;
    bool pushObj;         // stack-operand stores push value+obj, local-obj stores value only
    int32_t objSpillOff;  // >= 0: raw tagged object bits at [rsp+off]; -1: objReg
    uint8_t objReg;
    int32_t valSpillOff;  // >= 0: value bits at [rsp+off]; -1: valReg
    uint8_t valReg;
    bool valIsFloat;
  };
  std::vector<AttrRedoStub> attrRedoStubs_;
  // Status-check branch sites (JNE) to patch with their redo stub offsets.
  std::vector<std::pair<size_t, uint32_t>> attrRedoPatches_;
  size_t loopBackPatchOffset_;
  // Back-edge yield-tick plumbing (only for traces with an internal loop):
  // patch positions are 0 until emitted; see EmitLoopTickCheck/SlowPath/
  // YieldStub in trace_compiler.cc.
  size_t loopTickJccPatchOffset_{0};      // rel32 field of the check's JE
  size_t loopTickSlowJnePatchOffset_{0};  // rel32 field of the slow path's JNE
  size_t loopTickSlowPathOffset_{0};      // slow path first byte
  size_t loopTickYieldStubOffset_{0};     // yield exit stub first byte
  bool compileFailed_;
  bool jitDump_;

  explicit TraceCompiler(Trace &trace, bool jitDump = false);

  uint8_t *Compile();

  void EmitPrologue();
  // Check the guard's local against the guard's expected tag and branch to
  // `exitId`'s side-exit stub on mismatch. Emitted in the prologue (entry
  // check, entryExitId) or inline before the guarded reload (per-iteration
  // check, exitId).
  void EmitTypeGuard(const IrNode &node, uint32_t exitId);
  // Back-edge scheduler-yield machinery: a register tick counter (RBP,
  // reserved from the pool) is decremented at every loop-body entry; when it
  // drains, the slow path calls LangJitLoopTick (wall-time deadline check)
  // and either takes the yield side exit (kJitLoopTickYieldExitId) or
  // re-arms and continues the loop.
  void EmitLoopTickCheck();
  void EmitLoopTickSlowPath(size_t loopBodyStart);
  void EmitLoopTickYieldStub();
  void EmitYieldTeardownTailCall(uint32_t exitId, bool setResumePc);
  // Check that a raw Slot data value (loaded from a runtime call result) has
  // the inline-int tag (kTagInt); side-exit on any other representation (e.g.
  // a heap-boxed int64) so the interpreter handles the full encoding.
  void EmitIntTagGuard(X86Emitter::Reg rawReg, uint32_t exitId);
  void EmitSideExitStubs();
  // Per-site stubs for failed attr stores: push the operands back onto the
  // interpreter's operand stack (JitReplayStoreAttr), then join the generic
  // side-exit path, which resumes at the store's own pc. Emitted after
  // EmitSideExitStubs so the generic stub offsets are known.
  void EmitAttrRedoStubs();
  void PatchGuardJumps();

  void CompileNode(const IrNode &node, size_t nodeIndex);

  void CompileLoadConstInt(const IrNode &node, IrRef result);
  void CompileLoadConstFloat(const IrNode &node, IrRef result);
  void CompileLoadConstVoid(const IrNode &node, IrRef result);
  void CompileLoadConstPtr(const IrNode &node, IrRef result);
  void CompileLoadLocal(const IrNode &node, IrRef result);
  void CompileStoreLocal(const IrNode &node);

  void CompileAddInt(const IrNode &node, IrRef result);
  void CompileSubInt(const IrNode &node, IrRef result);
  void CompileMulInt(const IrNode &node, IrRef result);
  void CompileModInt(const IrNode &node, IrRef result);
  void CompileNegInt(const IrNode &node, IrRef result);

  void CompileAddFloat(const IrNode &node, IrRef result);
  void CompileSubFloat(const IrNode &node, IrRef result);
  void CompileMulFloat(const IrNode &node, IrRef result);
  void CompileDivFloat(const IrNode &node, IrRef result);
  void CompileModFloat(const IrNode &node, IrRef result);
  void CompileNegFloat(const IrNode &node, IrRef result);

  void CompileIntToFloat(const IrNode &node, IrRef result);
  void CompileFloatToInt(const IrNode &node, IrRef result);

  void CompileCmpInt(IrOpcode cmpOp, const IrNode &node, IrRef result);
  void CompileCmpFloat(IrOpcode cmpOp, const IrNode &node, IrRef result);

  void CompileGuardCmp(const IrNode &node);
  void CompileGuardNoOverflow(const IrNode &node);

  void CompileJump(const IrNode &node);
  void CompileSideExit(const IrNode &node);
  void CompileCallRuntime(const IrNode &node);
  void CompileCallMethodRuntime(const IrNode &node, IrRef result);
  void CompileLoadGlobal(const IrNode &node, IrRef result);
  void CompileNewObject(const IrNode &node, IrRef result);

  // Drop the JitNewObject construction pin: call LangJitReleaseObjectRef on
  // the register still holding the (masked) object pointer.
  void EmitReleaseObjectRef(X86Emitter::Reg ptrReg);
  // Stage an object operand into dst and strip the NaN-box tag: loads from src
  // (or from its stable push slot at [rsp + slotOff] when slotOff >= 0), then
  // ANDs kPtrMask. Fallback method calls stage their result as raw IR_VOID
  // slot bits (kTagObject | pointer); the recorder accepts such a raw ref as
  // a method receiver and as the object operand of attr loads and stores, and
  // the runtime helpers dereference it as Object* directly.
  void StageObjectArg(X86Emitter::Reg dst, X86Emitter::Reg src, int32_t slotOff = -1);
  void CompileLoadSubscriptInt(const IrNode &node, IrRef result);
  void CompileLoadSubscriptIntMode(const IrNode &node, IrRef result);
  void CompileLoadSubscriptFloat(const IrNode &node, IrRef result);
  void CompileLoadSubscriptString(const IrNode &node, IrRef result);
  void CompileLoadSubscriptDict(const IrNode &node, IrRef result);
  void CompileStoreSubscriptDict(const IrNode &node);
  void CompileLoadAttr(const IrNode &node, IrRef result);
  void CompileStoreAttr(const IrNode &node);

  X86Emitter::Reg AllocGpReg(IrRef ref);
  X86Emitter::XmmReg AllocXmmReg(IrRef ref);
  X86Emitter::Reg GetGpReg(IrRef ref);
  X86Emitter::XmmReg GetXmmReg(IrRef ref);

  // True when the ref names an IR_LOAD_CONST_INT whose every use folds into a
  // consumer's immediate-operand form and whose value fits int32; such a
  // constant is never materialized into a register (see CompileAddInt et al.).
  bool CanFoldConstInt(IrRef ref);

  void EmitCmpDwordMemImm(X86Emitter::Reg base, int32_t disp, int32_t imm);
  void EmitMovDwordMemImm(X86Emitter::Reg base, int32_t disp, int32_t imm);
  void EmitMovsdXmmMem(X86Emitter::XmmReg dst, X86Emitter::Reg base, int32_t disp);
  void EmitMovsdMemXmm(X86Emitter::Reg base, int32_t disp, X86Emitter::XmmReg src);
  void EmitSetcc(X86Emitter::Reg dst, uint8_t opcode);
  void EmitNegReg(X86Emitter::Reg reg);
  void EmitXorpdXmmXmm(X86Emitter::XmmReg dst, X86Emitter::XmmReg src);

  struct FrameLayout {
    static constexpr int32_t kSlotSize = 8;
    static constexpr int32_t kSlotDataOffset = 0;
  };
};

}  // namespace jit
}  // namespace lang

#endif  // __JIT_TRACE_COMPILER_H__
