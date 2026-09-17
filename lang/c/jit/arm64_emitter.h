#ifndef __JIT_ARM64_EMITTER_H__
#define __JIT_ARM64_EMITTER_H__

#include "jit/ir.h"
#include <vector>
#include <cstdint>
#include <cstddef>

namespace lang {
namespace jit {

struct Arm64Emitter {
  std::vector<uint32_t> &codeBuf_;

  explicit Arm64Emitter(std::vector<uint32_t> &buf) : codeBuf_(buf) {}

  void EmitInsn(uint32_t insn);

  enum Reg {
    X0 = 0,
    X1 = 1,
    X2 = 2,
    X3 = 3,
    X4 = 4,
    X5 = 5,
    X6 = 6,
    X7 = 7,
    X8 = 8,
    X9 = 9,
    X10 = 10,
    X11 = 11,
    X12 = 12,
    X13 = 13,
    X14 = 14,
    X15 = 15,
    X16 = 16,
    X17 = 17,
    X18 = 18,
    X19 = 19,
    X20 = 20,
    X21 = 21,
    X22 = 22,
    X23 = 23,
    X24 = 24,
    X25 = 25,
    X26 = 26,
    X27 = 27,
    X28 = 28,
    X29 = 29,
    X30 = 30,
    SP = 31,
  };

  enum DReg {
    D0 = 0,
    D1 = 1,
    D2 = 2,
    D3 = 3,
    D4 = 4,
    D5 = 5,
    D6 = 6,
    D7 = 7,
    D8 = 8,
    D9 = 9,
    D10 = 10,
    D11 = 11,
    D12 = 12,
    D13 = 13,
    D14 = 14,
    D15 = 15,
    D16 = 16,
    D17 = 17,
    D18 = 18,
    D19 = 19,
    D20 = 20,
    D21 = 21,
    D22 = 22,
    D23 = 23,
    D24 = 24,
    D25 = 25,
    D26 = 26,
    D27 = 27,
    D28 = 28,
    D29 = 29,
    D30 = 30,
    D31 = 31,
  };

  enum Condition {
    COND_EQ = 0,
    COND_NE = 1,
    COND_CS = 2,
    COND_CC = 3,
    COND_MI = 4,
    COND_PL = 5,
    COND_VS = 6,
    COND_VC = 7,
    COND_HI = 8,
    COND_LS = 9,
    COND_GE = 10,
    COND_LT = 11,
    COND_GT = 12,
    COND_LE = 13,
    COND_AL = 14,
  };

  void EmitMovzRegImm16(Reg dst, uint64_t imm, int shift = 0);
  void EmitMovkRegImm16(Reg dst, uint64_t imm, int shift = 0);
  void EmitMovRegImm64(Reg dst, uint64_t imm);
  void EmitMovRegImm32(Reg dst, uint32_t imm);
  void EmitMovRegReg(Reg dst, Reg src);

  void EmitAddRegRegImm(Reg dst, Reg src, int64_t imm);
  void EmitSubRegRegImm(Reg dst, Reg src, int64_t imm);
  void EmitSubsRegRegImm(Reg dst, Reg src, int64_t imm);
  void EmitAddRegReg(Reg dst, Reg src1, Reg src2);
  void EmitSubRegReg(Reg dst, Reg src1, Reg src2);
  void EmitAddsRegReg(Reg dst, Reg src1, Reg src2);
  void EmitSubsRegReg(Reg dst, Reg src1, Reg src2);

  void EmitMulRegReg(Reg dst, Reg src1, Reg src2);
  void EmitSdivRegReg(Reg dst, Reg src1, Reg src2);
  void EmitUdivRegReg(Reg dst, Reg src1, Reg src2);
  void EmitMsubRegReg(Reg dst, Reg src1, Reg src2, Reg src3);

  void EmitLslRegRegImm(Reg dst, Reg src, int shift);
  void EmitLsrRegRegImm(Reg dst, Reg src, int shift);
  void EmitAsrRegRegImm(Reg dst, Reg src, int shift);
  void EmitAndRegReg(Reg dst, Reg src1, Reg src2);
  void EmitCsetReg(Reg dst, Condition cond);

  void EmitNegReg(Reg dst, Reg src);
  void EmitOrrRegReg(Reg dst, Reg src1, Reg src2);

  void EmitCmpRegImm(Reg reg, int64_t imm);
  void EmitCmpRegReg(Reg a, Reg b);
  void EmitTstRegImm(Reg reg, uint64_t imm);

  void EmitBcond(Condition cond, int32_t offset);
  void EmitB(int32_t offset);
  void EmitBrReg(Reg reg);
  void EmitBlrReg(Reg reg);
  void EmitRet();

  void EmitFmovDRegImm(DReg dst, double imm);
  void EmitFmovDRegDReg(DReg dst, DReg src);
  void EmitFaddDRegDReg(DReg dst, DReg src1, DReg src2);
  void EmitFsubDRegDReg(DReg dst, DReg src1, DReg src2);
  void EmitFmulDRegDReg(DReg dst, DReg src1, DReg src2);
  void EmitFdivDRegDReg(DReg dst, DReg src1, DReg src2);

  void EmitFcvtdsDRegDReg(DReg dst, DReg src);
  void EmitFcvtdsRegDReg(Reg dst, DReg src);
  void EmitScvtfDRegReg(DReg dst, Reg src);
  void EmitFcvtzsRegDReg(Reg dst, DReg src);
  void EmitFnegDRegDReg(DReg dst, DReg src);

  void EmitFcmpDRegDReg(DReg a, DReg b);
  void EmitFcmpDRegImmZero(DReg a);

  void EmitLdrRegRegImm(Reg dst, Reg base, int32_t offset);
  void EmitLdrWRegRegImm(Reg dst, Reg base, int32_t offset);
  void EmitStrRegRegImm(Reg src, Reg base, int32_t offset);
  void EmitLdrDRegRegImm(DReg dst, Reg base, int32_t offset);
  void EmitStrDRegRegImm(DReg src, Reg base, int32_t offset);

  void EmitStpRegRegRegImm(Reg a, Reg b, Reg base, int32_t offset);
  void EmitLdpRegRegRegImm(Reg a, Reg b, Reg base, int32_t offset);
  void EmitStpDRegDRegRegImm(DReg a, DReg b, Reg base, int32_t offset);
  void EmitLdpDRegDRegRegImm(DReg a, DReg b, Reg base, int32_t offset);

  void EmitNop();

  size_t CurrentOffset() const { return codeBuf_.size() * sizeof(uint32_t); }
  void PatchBcondOffset(size_t patchInsnIndex, int32_t targetOffset);
  void PatchBOffset(size_t patchInsnIndex, int32_t targetOffset);

  static int32_t ImmToLdrOffset(int32_t byteOffset);
  static bool IsValidLdrOffset(int32_t byteOffset);
};

}  // namespace jit
}  // namespace lang

#endif  // __JIT_ARM64_EMITTER_H__
