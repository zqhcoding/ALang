#ifndef __JIT_TRACE_COMPILER_ARM64_H__
#define __JIT_TRACE_COMPILER_ARM64_H__

#include "jit/ir.h"
#include "jit/arm64_emitter.h"
#include <vector>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <unordered_set>

namespace lang {
namespace jit {

struct TraceCompilerArm64 {
  Trace &trace_;

  std::vector<uint32_t> codeBuf_;
  Arm64Emitter emitter_;

  std::unordered_map<uint32_t, Arm64Emitter::Reg> irRefToGpReg_;
  std::unordered_map<uint32_t, Arm64Emitter::DReg> irRefToDReg_;

  uint32_t nextGpReg_;
  uint32_t nextDReg_;
  std::vector<Arm64Emitter::Reg> freeGpRegs_;
  std::vector<Arm64Emitter::DReg> freeDRegs_;
  std::unordered_map<uint32_t, size_t> lastUseGp_;
  std::unordered_map<uint32_t, size_t> lastUseDReg_;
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

  static constexpr uint32_t kMaxGpRegs = 25;
  static constexpr uint32_t kMaxDRegs = 16;

  // Frame layout (offsets from SP, set up in EmitPrologue).
  // [sp+0 .. +135]: caller-saved GP spill slots (X0-X15 at reg*8, X18 at 128)
  // [sp+136 .. +199]: caller-saved D spill slots (D0-D7 at 136+reg*8)
  // [sp+200]: result staging slot (int64 or double bits)
  // [sp+208]: status int32 slot
  // [sp+224 .. +383]: saved callee-saved regs (X19-X28, D8-D15, LR)
  // [sp+384 ..]: argv buffer for JitCallMethodRuntime (argCount * 8 bytes),
  //              grown dynamically via frameSize_ when a trace records a
  //              method call with arguments.
  static constexpr int32_t kGpSpillBase = 0;
  static constexpr int32_t kDSpillBase = 136;
  static constexpr int32_t kResultOff = 200;
  static constexpr int32_t kStatusOff = 208;
  static constexpr int32_t kCalleeSaveBase = 224;
  static constexpr int32_t kArgsBufBase = 384;
  static constexpr int32_t kFrameSize = 384;
  int32_t frameSize_;

  std::vector<size_t> sideExitOffsets_;
  struct GuardPatchInfo {
    size_t patchInsnIndex;
    uint32_t exitId;
  };
  std::vector<GuardPatchInfo> guardPatches_;
  // Int STORE_LOCAL overflow commits: on the Int47 range-check failure the
  // side-exit stub first commits the boxed store (JitCommitBoxedLocalAt)
  // before resuming the interpreter, because the exit's resume pc is past the
  // store instruction. Keyed by exitId; the value register is still live when
  // the stub starts (nothing clobbers IR regs between the Bcond and the stub).
  struct StoreCommitInfo {
    uint32_t exitId;
    uint8_t valueReg;  // Arm64Emitter::Reg holding the full int64 value
    uint32_t localIndex;
  };
  std::vector<StoreCommitInfo> storeCommits_;
  // Failed attr stores replay through the interpreter: the status-failure
  // branch jumps to a per-site stub that pushes the operands back onto the
  // interpreter's operand stack (JitReplayStoreAttr) and joins the generic
  // side-exit path, which resumes at the store's own pc. Spill offsets are
  // frame slots; a negative spill offset means the value still lives in the
  // register (callee-saved, untouched by the store helper).
  struct AttrRedoStub {
    uint32_t exitId;
    bool pushObj;         // stack-operand stores push value+obj, local-obj stores value only
    int32_t objSpillOff;  // >= 0: raw tagged object bits at [sp+off]; -1: objReg
    uint8_t objReg;
    int32_t valSpillOff;  // >= 0: value bits at [sp+off]; -1: valReg (GP or callee-saved D via its prologue slot)
    uint8_t valReg;
    bool valIsFloat;
  };
  std::vector<AttrRedoStub> attrRedoStubs_;
  std::vector<std::pair<size_t, uint32_t>> attrRedoPatches_;
  size_t loopBackPatchOffset_;
  // Back-edge yield-tick plumbing (only for traces with an internal loop);
  // indices are instruction indices into codeBuf_, 0 until emitted.
  size_t loopTickBcondPatchInsn_{0};      // check's B.EQ to the slow path
  size_t loopTickSlowBcondPatchInsn_{0};  // slow path's B.NE to the yield stub
  size_t loopTickSlowPathOffset_{0};      // slow path first byte
  size_t loopTickYieldStubOffset_{0};     // yield exit stub first byte
  bool compileFailed_;
  bool jitDump_;

  explicit TraceCompilerArm64(Trace &trace, bool jitDump = false);

  uint8_t *Compile();

  void EmitPrologue();
  // Check the guard's local against the guard's expected tag and branch to
  // `exitId`'s side-exit stub on mismatch. Emitted in the prologue (entry
  // check, entryExitId) or inline before the guarded reload (per-iteration
  // check, exitId).
  void EmitTypeGuard(const IrNode &node, uint32_t exitId);
  void EmitSideExitStubs();
  // Per-site stubs for failed attr stores (see AttrRedoStub).
  void EmitAttrRedoStubs();
  void PatchGuardJumps();
  // Back-edge scheduler-yield machinery (mirrors the x86 implementation):
  // a register tick counter (X28, reserved from the pool) is decremented at
  // every loop-body entry; when it drains, the slow path calls
  // LangJitLoopTick (wall-time deadline check) and either takes the yield
  // side exit (kJitLoopTickYieldExitId) or re-arms and continues the loop.
  void EmitLoopTickCheck();
  void EmitLoopTickSlowPath(size_t loopBodyStart);
  void EmitLoopTickYieldStub();

  // Shared teardown + tail-call-to-HandleJitSideExit body for the yield,
  // park and exception stubs. setResumePc=false keeps the branch site's
  // pre-loaded X1 (the exception stub's per-node resume pc).
  void EmitYieldTeardownTailCall(uint32_t exitId, bool setResumePc);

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
  void EmitIntTagGuard(Arm64Emitter::Reg rawReg, uint32_t exitId);

  void CompileJump(const IrNode &node);
  void CompileSideExit(const IrNode &node);
  void CompileCallRuntime(const IrNode &node);
  void CompileCallMethodRuntime(const IrNode &node, IrRef result);
  void CompileLoadGlobal(const IrNode &node, IrRef result);
  void CompileNewObject(const IrNode &node, IrRef result);

  // Drop the JitNewObject construction pin: call LangJitReleaseObjectRef on
  // the register still holding the (masked) object pointer.
  void EmitReleaseObjectRef(Arm64Emitter::Reg ptrReg);
  void CompileLoadSubscriptInt(const IrNode &node, IrRef result);
  void CompileLoadSubscriptIntMode(const IrNode &node, IrRef result);
  void CompileLoadSubscriptFloat(const IrNode &node, IrRef result);
  void CompileLoadSubscriptString(const IrNode &node, IrRef result);
  void CompileLoadSubscriptDict(const IrNode &node, IrRef result);
  void CompileStoreSubscriptDict(const IrNode &node);
  void CompileLoadAttr(const IrNode &node, IrRef result);
  void CompileStoreAttr(const IrNode &node);

  Arm64Emitter::Reg AllocGpReg(IrRef ref);
  Arm64Emitter::DReg AllocDReg(IrRef ref);
  Arm64Emitter::Reg GetGpReg(IrRef ref);
  Arm64Emitter::DReg GetDReg(IrRef ref);

  static bool IsCallerSavedGp(Arm64Emitter::Reg reg);
  static bool IsCallerSavedD(Arm64Emitter::DReg reg);
  static int32_t GpSpillOff(Arm64Emitter::Reg reg);
  static int32_t DSpillOff(Arm64Emitter::DReg reg);

  void EmitSaveCallerSavedRegs();
  void EmitRestoreCallerSavedRegs();
  void EmitLoadArgFromRegOrSpill(Arm64Emitter::Reg dst, Arm64Emitter::Reg src);
  // Object-pointer variant: loads like EmitLoadArgFromRegOrSpill, then strips
  // the NaN-box tag. Call results cross the compiled boundary as IR_VOID raw
  // slot bits (kTagObject | pointer), and the recorder accepts a raw ref in
  // several object-operand positions (method receiver, attr object); the
  // runtime helpers dereference the pointer directly, so the tag must come
  // off here. A plain heap pointer passes through the mask unchanged.
  void EmitLoadObjectArgFromRegOrSpill(Arm64Emitter::Reg dst, Arm64Emitter::Reg src);

  void LoadSlotData(Arm64Emitter::Reg dst, uint32_t varIndex);
  void StoreSlotData(Arm64Emitter::Reg src, uint32_t varIndex);

  struct FrameLayout {
    static constexpr int32_t kSlotSize = 8;
    static constexpr int32_t kSlotDataOffset = 0;
  };
};

}  // namespace jit
}  // namespace lang

#endif  // __JIT_TRACE_COMPILER_ARM64_H__
