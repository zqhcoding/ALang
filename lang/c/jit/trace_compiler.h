#ifndef __JIT_TRACE_COMPILER_H__
#define __JIT_TRACE_COMPILER_H__

#include "jit/ir.h"
#include "jit/x86_emitter.h"
#include <vector>
#include <cstdint>
#include <unordered_map>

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

#ifdef _WIN32
  static constexpr uint32_t kMaxGpRegs = 11;
#else
  static constexpr uint32_t kMaxGpRegs = 13;
#endif
  static constexpr uint32_t kMaxXmmRegs = 16;

  std::vector<size_t> sideExitOffsets_;
  struct GuardPatchInfo {
    size_t patchOffset;
    uint32_t exitId;
  };
  std::vector<GuardPatchInfo> guardPatches_;
  size_t loopBackPatchOffset_;
  bool compileFailed_;
  bool jitDump_;

  explicit TraceCompiler(Trace &trace, bool jitDump = false);

  uint8_t *Compile();

  void EmitPrologue();
  void EmitTypeGuard(const IrNode &node);
  void EmitSideExitStubs();
  void PatchGuardJumps();

  void CompileNode(const IrNode &node, size_t nodeIndex);

  void CompileLoadConstInt(const IrNode &node, IrRef result);
  void CompileLoadConstFloat(const IrNode &node, IrRef result);
  void CompileLoadLocal(const IrNode &node, IrRef result);
  void CompileStoreLocal(const IrNode &node);

  void CompileAddInt(const IrNode &node, IrRef result);
  void CompileSubInt(const IrNode &node, IrRef result);
  void CompileMulInt(const IrNode &node, IrRef result);
  void CompileDivInt(const IrNode &node, IrRef result);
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
  void CompileLoadSubscriptInt(const IrNode &node, IrRef result);
  void CompileLoadSubscriptFloat(const IrNode &node, IrRef result);
  void CompileLoadAttr(const IrNode &node, IrRef result);
  void CompileStoreAttr(const IrNode &node);

  X86Emitter::Reg AllocGpReg(IrRef ref);
  X86Emitter::XmmReg AllocXmmReg(IrRef ref);
  X86Emitter::Reg GetGpReg(IrRef ref);
  X86Emitter::XmmReg GetXmmReg(IrRef ref);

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
