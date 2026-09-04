#include "jit/x86_emitter.h"

namespace lang {
namespace jit {

static uint8_t ModRM(int mod, int reg, int rm) {
  return static_cast<uint8_t>((mod << 6) | ((reg & 7) << 3) | (rm & 7));
}

void X86Emitter::EmitByte(uint8_t b) { codeBuf_.push_back(b); }

void X86Emitter::EmitWord(uint16_t w) {
  codeBuf_.push_back(static_cast<uint8_t>(w & 0xFF));
  codeBuf_.push_back(static_cast<uint8_t>((w >> 8) & 0xFF));
}

void X86Emitter::EmitDword(uint32_t d) {
  codeBuf_.push_back(static_cast<uint8_t>(d & 0xFF));
  codeBuf_.push_back(static_cast<uint8_t>((d >> 8) & 0xFF));
  codeBuf_.push_back(static_cast<uint8_t>((d >> 16) & 0xFF));
  codeBuf_.push_back(static_cast<uint8_t>((d >> 24) & 0xFF));
}

void X86Emitter::EmitQword(uint64_t q) {
  for (int i = 0; i < 8; i++) {
    codeBuf_.push_back(static_cast<uint8_t>((q >> (i * 8)) & 0xFF));
  }
}

void X86Emitter::EmitBytes(const uint8_t *bytes, size_t count) {
  codeBuf_.insert(codeBuf_.end(), bytes, bytes + count);
}

void X86Emitter::EmitRex(uint8_t rex) {
  if (rex != 0) {
    EmitByte(static_cast<uint8_t>(0x40 | rex));
  }
}

void X86Emitter::EmitRexW(bool w, bool r, bool x, bool b) {
  uint8_t rex = 0;
  if (w) {
    rex |= 0x08;
  }
  if (r) {
    rex |= 0x04;
  }
  if (x) {
    rex |= 0x02;
  }
  if (b) {
    rex |= 0x01;
  }
  EmitRex(rex);
}

void X86Emitter::EmitMovRegImm64(Reg dst, uint64_t imm) {
  EmitRexW(true, false, false, dst >= 8);
  EmitByte(static_cast<uint8_t>(0xB8 + (dst & 7)));
  EmitQword(imm);
}

void X86Emitter::EmitMovRegImm32(Reg dst, uint32_t imm) {
  EmitRexW(true, false, false, dst >= 8);
  EmitByte(0xC7);
  EmitByte(ModRM(3, 0, dst));
  EmitDword(imm);
}

void X86Emitter::EmitMovRegReg(Reg dst, Reg src) {
  EmitRexW(true, src >= 8, false, dst >= 8);
  EmitByte(0x89);
  EmitByte(ModRM(3, src, dst));
}

void X86Emitter::EmitAddRegReg(Reg dst, Reg src) {
  EmitRexW(true, src >= 8, false, dst >= 8);
  EmitByte(0x01);
  EmitByte(ModRM(3, src, dst));
}

void X86Emitter::EmitSubRegReg(Reg dst, Reg src) {
  EmitRexW(true, src >= 8, false, dst >= 8);
  EmitByte(0x29);
  EmitByte(ModRM(3, src, dst));
}

void X86Emitter::EmitImulRegReg(Reg dst, Reg src) {
  EmitRexW(true, dst >= 8, false, src >= 8);
  EmitByte(0x0F);
  EmitByte(0xAF);
  EmitByte(ModRM(3, dst, src));
}

void X86Emitter::EmitIdivReg(Reg src) {
  EmitRexW(true, false, false, src >= 8);
  EmitByte(0xF7);
  EmitByte(ModRM(3, 7, src));
}

void X86Emitter::EmitXorRegReg(Reg dst, Reg src) {
  EmitRexW(true, src >= 8, false, dst >= 8);
  EmitByte(0x31);
  EmitByte(ModRM(3, src, dst));
}

void X86Emitter::EmitAndRegReg(Reg dst, Reg src) {
  EmitRexW(true, src >= 8, false, dst >= 8);
  EmitByte(0x21);
  EmitByte(ModRM(3, src, dst));
}

void X86Emitter::EmitOrRegImm32(Reg dst, uint32_t imm) {
  EmitRexW(true, false, false, dst >= 8);
  EmitByte(0x81);
  EmitByte(ModRM(3, 1, dst));
  EmitDword(imm);
}

void X86Emitter::EmitOrRegReg(Reg dst, Reg src) {
  EmitRexW(true, src >= 8, false, dst >= 8);
  EmitByte(0x09);
  EmitByte(ModRM(3, src, dst));
}

void X86Emitter::EmitShlRegImm8(Reg dst, uint8_t imm) {
  EmitRexW(true, false, false, dst >= 8);
  EmitByte(0xC1);
  EmitByte(ModRM(3, 4, dst));
  EmitByte(imm);
}

void X86Emitter::EmitSarRegImm8(Reg dst, uint8_t imm) {
  EmitRexW(true, false, false, dst >= 8);
  EmitByte(0xC1);
  EmitByte(ModRM(3, 7, dst));
  EmitByte(imm);
}

void X86Emitter::EmitShrRegImm8(Reg dst, uint8_t imm) {
  EmitRexW(true, false, false, dst >= 8);
  EmitByte(0xC1);
  EmitByte(ModRM(3, 5, dst));
  EmitByte(imm);
}

void X86Emitter::EmitAddRegImm32(Reg dst, int32_t imm) {
  EmitRexW(true, false, false, dst >= 8);
  if (imm >= -128 && imm <= 127) {
    EmitByte(0x83);  // sign-extended imm8 form
    EmitByte(ModRM(3, 0, dst));
    EmitByte(static_cast<uint8_t>(imm));
    return;
  }
  EmitByte(0x81);
  EmitByte(ModRM(3, 0, dst));
  EmitDword(static_cast<uint32_t>(imm));
}

void X86Emitter::EmitSubRegImm32(Reg dst, int32_t imm) {
  EmitRexW(true, false, false, dst >= 8);
  if (imm >= -128 && imm <= 127) {
    EmitByte(0x83);  // sign-extended imm8 form
    EmitByte(ModRM(3, 5, dst));
    EmitByte(static_cast<uint8_t>(imm));
    return;
  }
  EmitByte(0x81);
  EmitByte(ModRM(3, 5, dst));
  EmitDword(static_cast<uint32_t>(imm));
}

void X86Emitter::EmitImulRegImm32(Reg dst, int32_t imm) {
  EmitRexW(true, dst >= 8, false, dst >= 8);
  EmitByte(0x69);
  EmitByte(ModRM(3, dst, dst));
  EmitDword(static_cast<uint32_t>(imm));
}

void X86Emitter::EmitCmpRegImm32(Reg reg, int32_t imm) {
  EmitRexW(true, false, false, reg >= 8);
  EmitByte(0x81);
  EmitByte(ModRM(3, 7, reg));
  EmitDword(static_cast<uint32_t>(imm));
}

void X86Emitter::EmitCmpRegImm64(Reg reg, uint64_t imm) {
  EmitMovRegImm64(RAX, imm);
  EmitCmpRegReg(reg, RAX);
}

void X86Emitter::EmitCmpRegReg(Reg a, Reg b) {
  EmitRexW(true, b >= 8, false, a >= 8);
  EmitByte(0x39);
  EmitByte(ModRM(3, b, a));
}

void X86Emitter::EmitTestRegReg(Reg a, Reg b) {
  EmitRexW(true, a >= 8, false, b >= 8);
  EmitByte(0x85);
  EmitByte(ModRM(3, a, b));
}

void X86Emitter::EmitJcc(uint8_t condition, int32_t offset) {
  EmitByte(0x0F);
  EmitByte(static_cast<uint8_t>(0x80 + condition));
  EmitDword(static_cast<uint32_t>(offset));
}

void X86Emitter::EmitJmp(int32_t offset) {
  EmitByte(0xE9);
  EmitDword(static_cast<uint32_t>(offset));
}

void X86Emitter::EmitJmpReg(Reg reg) {
  EmitRexW(true, false, false, reg >= 8);
  EmitByte(0xFF);
  EmitByte(ModRM(3, 4, reg));
}

void X86Emitter::EmitCallReg(Reg reg) {
  EmitRexW(true, false, false, reg >= 8);
  EmitByte(0xFF);
  EmitByte(ModRM(3, 2, reg));
}

void X86Emitter::EmitRet() { EmitByte(0xC3); }

void X86Emitter::EmitMovsdXmmXmm(XmmReg dst, XmmReg src) {
  EmitByte(0xF2);
  EmitRexW(false, dst >= 8, false, src >= 8);
  EmitByte(0x0F);
  EmitByte(0x10);
  EmitByte(ModRM(3, dst, src));
}

void X86Emitter::EmitAddsdXmmXmm(XmmReg dst, XmmReg src) {
  EmitByte(0x66);
  EmitRexW(false, dst >= 8, false, src >= 8);
  EmitByte(0x0F);
  EmitByte(0x58);
  EmitByte(ModRM(3, dst, src));
}

void X86Emitter::EmitSubsdXmmXmm(XmmReg dst, XmmReg src) {
  EmitByte(0x66);
  EmitRexW(false, dst >= 8, false, src >= 8);
  EmitByte(0x0F);
  EmitByte(0x5C);
  EmitByte(ModRM(3, dst, src));
}

void X86Emitter::EmitMulsdXmmXmm(XmmReg dst, XmmReg src) {
  EmitByte(0x66);
  EmitRexW(false, dst >= 8, false, src >= 8);
  EmitByte(0x0F);
  EmitByte(0x59);
  EmitByte(ModRM(3, dst, src));
}

void X86Emitter::EmitDivsdXmmXmm(XmmReg dst, XmmReg src) {
  EmitByte(0x66);
  EmitRexW(false, dst >= 8, false, src >= 8);
  EmitByte(0x0F);
  EmitByte(0x5E);
  EmitByte(ModRM(3, dst, src));
}

void X86Emitter::EmitUcomisdXmmXmm(XmmReg a, XmmReg b) {
  EmitByte(0x66);
  EmitRexW(false, a >= 8, false, b >= 8);
  EmitByte(0x0F);
  EmitByte(0x2E);
  EmitByte(ModRM(3, a, b));
}

void X86Emitter::EmitCvttsd2siRegXmm(Reg dst, XmmReg src) {
  EmitByte(0xF2);
  EmitRexW(true, dst >= 8, false, src >= 8);
  EmitByte(0x0F);
  EmitByte(0x2C);
  EmitByte(ModRM(3, dst, src));
}

void X86Emitter::EmitCvtsi2sdXmmReg(XmmReg dst, Reg src) {
  EmitByte(0xF2);
  EmitRexW(true, dst >= 8, false, src >= 8);
  EmitByte(0x0F);
  EmitByte(0x2A);
  EmitByte(ModRM(3, dst, src));
}

void X86Emitter::EmitPushReg(Reg reg) {
  if (reg >= 8) {
    EmitByte(0x41);
    EmitByte(static_cast<uint8_t>(0x50 + (reg & 7)));
  } else {
    EmitByte(static_cast<uint8_t>(0x50 + reg));
  }
}

void X86Emitter::EmitPopReg(Reg reg) {
  if (reg >= 8) {
    EmitByte(0x41);
    EmitByte(static_cast<uint8_t>(0x58 + (reg & 7)));
  } else {
    EmitByte(static_cast<uint8_t>(0x58 + reg));
  }
}

void X86Emitter::EmitNop() { EmitByte(0x90); }

void X86Emitter::EmitLeaRegRegImm8(Reg dst, Reg base, int8_t offset) {
  EmitRexW(true, dst >= 8, false, base >= 8);
  EmitByte(0x8D);
  if ((base & 7) == 4) {
    EmitByte(ModRM(1, dst, 4));
    EmitByte(static_cast<uint8_t>((0 << 6) | (4 << 3) | (base & 7)));
  } else {
    EmitByte(ModRM(1, dst, base));
  }
  EmitByte(static_cast<uint8_t>(offset));
}

void X86Emitter::EmitMovRegMem(Reg dst, Reg base, int32_t offset) {
  EmitRexW(true, dst >= 8, false, base >= 8);
  EmitByte(0x8B);
  if ((base & 7) == 4) {
    EmitByte(ModRM(2, dst, 4));
    EmitByte(static_cast<uint8_t>((0 << 6) | (4 << 3) | (base & 7)));
  } else {
    EmitByte(ModRM(2, dst, base));
  }
  EmitDword(static_cast<uint32_t>(offset));
}

void X86Emitter::EmitMovMemReg(Reg base, int32_t offset, Reg src) {
  EmitRexW(true, src >= 8, false, base >= 8);
  EmitByte(0x89);
  if ((base & 7) == 4) {
    EmitByte(ModRM(2, src, 4));
    EmitByte(static_cast<uint8_t>((0 << 6) | (4 << 3) | (base & 7)));
  } else {
    EmitByte(ModRM(2, src, base));
  }
  EmitDword(static_cast<uint32_t>(offset));
}

void X86Emitter::PatchJccOffset(size_t patchOffset, int32_t targetOffset) {
  uint32_t off = static_cast<uint32_t>(targetOffset);
  codeBuf_[patchOffset] = static_cast<uint8_t>(off & 0xFF);
  codeBuf_[patchOffset + 1] = static_cast<uint8_t>((off >> 8) & 0xFF);
  codeBuf_[patchOffset + 2] = static_cast<uint8_t>((off >> 16) & 0xFF);
  codeBuf_[patchOffset + 3] = static_cast<uint8_t>((off >> 24) & 0xFF);
}

void X86Emitter::PatchJmpOffset(size_t patchOffset, int32_t targetOffset) {
  uint32_t off = static_cast<uint32_t>(targetOffset);
  codeBuf_[patchOffset] = static_cast<uint8_t>(off & 0xFF);
  codeBuf_[patchOffset + 1] = static_cast<uint8_t>((off >> 8) & 0xFF);
  codeBuf_[patchOffset + 2] = static_cast<uint8_t>((off >> 16) & 0xFF);
  codeBuf_[patchOffset + 3] = static_cast<uint8_t>((off >> 24) & 0xFF);
}

}  // namespace jit
}  // namespace lang
