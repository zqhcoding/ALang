#ifndef __JIT_X86_EMITTER_H__
#define __JIT_X86_EMITTER_H__

#include "jit/ir.h"
#include <vector>
#include <cstdint>
#include <cstddef>

namespace lang {
namespace jit {

struct X86Emitter {
  std::vector<uint8_t> &codeBuf_;

  explicit X86Emitter(std::vector<uint8_t> &buf) : codeBuf_(buf) {}

  void EmitBytes(const uint8_t *bytes, size_t count);
  void EmitByte(uint8_t b);
  void EmitWord(uint16_t w);
  void EmitDword(uint32_t d);
  void EmitQword(uint64_t q);

  void EmitRex(uint8_t rex);
  void EmitRexW(bool w, bool r, bool x, bool b);

  enum Reg {
    RAX = 0,
    RCX = 1,
    RDX = 2,
    RBX = 3,
    RSP = 4,
    RBP = 5,
    RSI = 6,
    RDI = 7,
    R8 = 8,
    R9 = 9,
    R10 = 10,
    R11 = 11,
    R12 = 12,
    R13 = 13,
    R14 = 14,
    R15 = 15,
  };

  enum XmmReg {
    XMM0 = 0,
    XMM1 = 1,
    XMM2 = 2,
    XMM3 = 3,
    XMM4 = 4,
    XMM5 = 5,
    XMM6 = 6,
    XMM7 = 7,
    XMM8 = 8,
    XMM9 = 9,
    XMM10 = 10,
    XMM11 = 11,
    XMM12 = 12,
    XMM13 = 13,
    XMM14 = 14,
    XMM15 = 15,
  };

  void EmitMovRegImm64(Reg dst, uint64_t imm);
  void EmitMovRegImm32(Reg dst, uint32_t imm);
  void EmitMovRegReg(Reg dst, Reg src);
  void EmitAddRegReg(Reg dst, Reg src);
  void EmitSubRegReg(Reg dst, Reg src);
  void EmitImulRegReg(Reg dst, Reg src);
  void EmitIdivReg(Reg src);
  void EmitXorRegReg(Reg dst, Reg src);
  void EmitAndRegReg(Reg dst, Reg src);
  void EmitOrRegImm32(Reg dst, uint32_t imm);
  void EmitOrRegReg(Reg dst, Reg src);

  void EmitShlRegImm8(Reg dst, uint8_t imm);
  void EmitSarRegImm8(Reg dst, uint8_t imm);
  void EmitShrRegImm8(Reg dst, uint8_t imm);

  void EmitAddRegImm32(Reg dst, int32_t imm);
  void EmitSubRegImm32(Reg dst, int32_t imm);
  void EmitImulRegImm32(Reg dst, int32_t imm);

  void EmitCmpRegImm32(Reg reg, int32_t imm);
  void EmitCmpRegImm64(Reg reg, uint64_t imm);
  void EmitCmpRegReg(Reg a, Reg b);
  void EmitTestRegReg(Reg a, Reg b);

  void EmitJcc(uint8_t condition, int32_t offset);
  void EmitJmp(int32_t offset);
  void EmitJmpReg(Reg reg);
  void EmitCallReg(Reg reg);
  void EmitRet();

  void EmitMovsdXmmXmm(XmmReg dst, XmmReg src);
  void EmitAddsdXmmXmm(XmmReg dst, XmmReg src);
  void EmitSubsdXmmXmm(XmmReg dst, XmmReg src);
  void EmitMulsdXmmXmm(XmmReg dst, XmmReg src);
  void EmitDivsdXmmXmm(XmmReg dst, XmmReg src);
  void EmitUcomisdXmmXmm(XmmReg a, XmmReg b);

  void EmitCvttsd2siRegXmm(Reg dst, XmmReg src);
  void EmitCvtsi2sdXmmReg(XmmReg dst, Reg src);

  void EmitPushReg(Reg reg);
  void EmitPopReg(Reg reg);

  void EmitNop();

  void EmitLeaRegRegImm8(Reg dst, Reg base, int8_t offset);
  void EmitMovRegMem(Reg dst, Reg base, int32_t offset);
  void EmitMovMemReg(Reg base, int32_t offset, Reg src);

  size_t CurrentOffset() const { return codeBuf_.size(); }
  void PatchJccOffset(size_t patchOffset, int32_t targetOffset);
  void PatchJmpOffset(size_t patchOffset, int32_t targetOffset);
};

}  // namespace jit
}  // namespace lang

#endif  // __JIT_X86_EMITTER_H__
