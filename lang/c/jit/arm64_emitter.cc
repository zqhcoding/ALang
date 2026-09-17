#include "jit/arm64_emitter.h"

#include <cstring>
#include <cmath>

namespace lang {
namespace jit {

enum : uint32_t {
  kMovzX = 0xD2800000,
  kMovkX = 0xF2800000,
  kMovX = 0xAA0003E0,
  kAddX = 0x8B000000,
  kSubX = 0xCB000000,
  kAddXImm = 0x91000000,
  kSubXImm = 0xD1000000,
  kSubsXImm = 0xF1000000,
  kAddsX = 0xAB000000,
  kSubsX = 0xEB000000,
  kAndX = 0x8A000000,
  kLslX = 0xD3400000,
  kLsrX = 0xD3400000,
  kAsrX = 0x93400000,
  kCsincX = 0x9A800400,
  kFnegD = 0x1E614000,
  kCmpXReg = 0xEB000000,
  kCmpXImm = 0xF100001F,
  kMulX = 0x9B007C00,
  kMsubX = 0x9B008000,
  kSdivX = 0x9AC00C00,
  kUdivX = 0x9AC00800,
  kNegX = 0xCB0003E0,
  kOrrX = 0xAA000000,
  kAndsXReg = 0xEA000000,
  kAndsXImm = 0xF2000000,
  kBcond = 0x54000000,
  kBUncond = 0x14000000,
  kBrX = 0xD61F0000,
  kBlrX = 0xD63F0000,
  kRet = 0xD65F03C0,
  kLdrX = 0xF9400000,
  kStrX = 0xF9000000,
  kLdrW = 0xB9400000,
  kLdrD = 0xFD400000,
  kStrD = 0xFD000000,
  kStpX = 0xA9000000,
  kLdpX = 0xA9400000,
  kStpD = 0x6D000000,
  kLdpD = 0x6D400000,
  kNop = 0xD503201F,

  kFmovDReg = 0x1E604000,
  kFmovDFromX = 0x9E670000,
  kFmovXFromD = 0x9E670400,
  kFaddD = 0x1E602800,
  kFsubD = 0x1E603800,
  kFmulD = 0x1E600800,
  kFdivD = 0x1E601800,
  kFcmpDReg = 0x1E602000,
  kFcmpDZero = 0x1E602008,
  kScvtfDX = 0x9E620000,
  kFcvtzsXD = 0x9E780000,
  kFcvtds = 0x1E60C400,
  kFcvtdsXdDn = 0x9E630400,
};

void Arm64Emitter::EmitInsn(uint32_t insn) { codeBuf_.push_back(insn); }

void Arm64Emitter::EmitMovzRegImm16(Reg dst, uint64_t imm, int shift) {
  int hw = shift / 16;
  EmitInsn(kMovzX | (hw << 21) | ((imm & 0xFFFF) << 5) | dst);
}

void Arm64Emitter::EmitMovkRegImm16(Reg dst, uint64_t imm, int shift) {
  int hw = shift / 16;
  EmitInsn(kMovkX | (hw << 21) | ((imm & 0xFFFF) << 5) | dst);
}

void Arm64Emitter::EmitMovRegImm64(Reg dst, uint64_t imm) {
  bool firstChunk = true;
  for (int shift = 0; shift < 64; shift += 16) {
    uint16_t chunk = static_cast<uint16_t>((imm >> shift) & 0xFFFF);
    if (firstChunk) {
      EmitMovzRegImm16(dst, chunk, shift);
      firstChunk = false;
    } else if (chunk != 0) {
      EmitMovkRegImm16(dst, chunk, shift);
    }
  }
  if (firstChunk) {
    EmitMovzRegImm16(dst, 0, 0);
  }
}

void Arm64Emitter::EmitMovRegImm32(Reg dst, uint32_t imm) {
  if (imm <= 0xFFFF) {
    EmitMovzRegImm16(dst, imm, 0);
  } else {
    EmitMovzRegImm16(dst, imm & 0xFFFF, 0);
    EmitMovkRegImm16(dst, (imm >> 16) & 0xFFFF, 16);
  }
}

void Arm64Emitter::EmitMovRegReg(Reg dst, Reg src) {
  if (dst != src) {
    EmitInsn(kMovX | (src << 16) | dst);
  }
}

void Arm64Emitter::EmitAddRegRegImm(Reg dst, Reg src, int64_t imm) {
  if (imm >= 0 && imm <= 4095) {
    EmitInsn(kAddXImm | (imm << 10) | (src << 5) | dst);
  } else if (imm >= 4096 && imm <= 0xFFF000 && (imm & 0xFFF) == 0) {
    EmitInsn(kAddXImm | (1 << 22) | ((imm >> 12) << 10) | (src << 5) | dst);
  } else if (imm < 0 && imm >= -4095) {
    EmitInsn(kSubXImm | ((-imm) << 10) | (src << 5) | dst);
  } else if (imm < -4095 && imm >= -0xFFF000 && ((-imm) & 0xFFF) == 0) {
    EmitInsn(kSubXImm | (1 << 22) | ((-imm >> 12) << 10) | (src << 5) | dst);
  } else {
    EmitMovRegImm64(X16, static_cast<uint64_t>(imm));
    EmitInsn(kAddX | (X16 << 16) | (src << 5) | dst);
  }
}

void Arm64Emitter::EmitSubRegRegImm(Reg dst, Reg src, int64_t imm) { EmitAddRegRegImm(dst, src, -imm); }

void Arm64Emitter::EmitSubsRegRegImm(Reg dst, Reg src, int64_t imm) {
  // Flag-setting subtract (SUBS): unlike SUB, it sets NZCV, so a following
  // B.cond tests the subtracted value itself. Needed by the back-edge tick
  // check - x86 SUB sets ZF, ARM64 SUB does not.
  if (imm >= 0 && imm <= 4095) {
    EmitInsn(kSubsXImm | (imm << 10) | (src << 5) | dst);
  } else if (imm >= 4096 && imm <= 0xFFF000 && (imm & 0xFFF) == 0) {
    EmitInsn(kSubsXImm | (1 << 22) | ((imm >> 12) << 10) | (src << 5) | dst);
  } else {
    // Out of immediate range: materialize and use the register form.
    EmitMovRegImm64(X16, static_cast<uint64_t>(imm));
    EmitInsn(kSubsX | (X16 << 16) | (src << 5) | dst);
  }
}

void Arm64Emitter::EmitAddRegReg(Reg dst, Reg src1, Reg src2) { EmitInsn(kAddX | (src2 << 16) | (src1 << 5) | dst); }

void Arm64Emitter::EmitSubRegReg(Reg dst, Reg src1, Reg src2) { EmitInsn(kSubX | (src2 << 16) | (src1 << 5) | dst); }

void Arm64Emitter::EmitAddsRegReg(Reg dst, Reg src1, Reg src2) { EmitInsn(kAddsX | (src2 << 16) | (src1 << 5) | dst); }

void Arm64Emitter::EmitSubsRegReg(Reg dst, Reg src1, Reg src2) { EmitInsn(kSubsX | (src2 << 16) | (src1 << 5) | dst); }

void Arm64Emitter::EmitLslRegRegImm(Reg dst, Reg src, int shift) {
  EmitInsn(kLslX | (((64 - shift) & 0x3F) << 16) | ((63 - shift) & 0x3F) << 10 | (src << 5) | dst);
}

void Arm64Emitter::EmitLsrRegRegImm(Reg dst, Reg src, int shift) {
  EmitInsn(kLsrX | (shift << 16) | (63 << 10) | (src << 5) | dst);
}

void Arm64Emitter::EmitAsrRegRegImm(Reg dst, Reg src, int shift) {
  EmitInsn(kAsrX | (shift << 16) | (63 << 10) | (src << 5) | dst);
}

void Arm64Emitter::EmitAndRegReg(Reg dst, Reg src1, Reg src2) { EmitInsn(kAndX | (src2 << 16) | (src1 << 5) | dst); }

void Arm64Emitter::EmitCsetReg(Reg dst, Condition cond) {
  Condition invCond;
  switch (cond) {
    case COND_EQ:
      invCond = COND_NE;
      break;
    case COND_NE:
      invCond = COND_EQ;
      break;
    case COND_GE:
      invCond = COND_LT;
      break;
    case COND_LT:
      invCond = COND_GE;
      break;
    case COND_GT:
      invCond = COND_LE;
      break;
    case COND_LE:
      invCond = COND_GT;
      break;
    default:
      invCond = cond;
      break;
  }
  EmitInsn(kCsincX | (SP << 16) | (invCond << 12) | (SP << 5) | dst);
}

void Arm64Emitter::EmitMulRegReg(Reg dst, Reg src1, Reg src2) { EmitInsn(kMulX | (src2 << 16) | (src1 << 5) | dst); }

void Arm64Emitter::EmitSdivRegReg(Reg dst, Reg src1, Reg src2) { EmitInsn(kSdivX | (src2 << 16) | (src1 << 5) | dst); }

void Arm64Emitter::EmitUdivRegReg(Reg dst, Reg src1, Reg src2) { EmitInsn(kUdivX | (src2 << 16) | (src1 << 5) | dst); }

void Arm64Emitter::EmitMsubRegReg(Reg dst, Reg src1, Reg src2, Reg src3) {
  EmitInsn(kMsubX | (src2 << 16) | (src3 << 10) | (src1 << 5) | dst);
}

void Arm64Emitter::EmitNegReg(Reg dst, Reg src) { EmitInsn(kNegX | (src << 16) | dst); }

void Arm64Emitter::EmitOrrRegReg(Reg dst, Reg src1, Reg src2) { EmitInsn(kOrrX | (src2 << 16) | (src1 << 5) | dst); }

void Arm64Emitter::EmitCmpRegImm(Reg reg, int64_t imm) {
  if (imm >= 0 && imm <= 4095) {
    EmitInsn(kCmpXImm | (imm << 10) | (reg << 5));
  } else if (imm >= 4096 && imm <= 0xFFF000 && (imm & 0xFFF) == 0) {
    EmitInsn(kCmpXImm | (1 << 22) | ((imm >> 12) << 10) | (reg << 5));
  } else if (imm < 0 && imm >= -4095) {
    uint32_t negImm = static_cast<uint32_t>(-imm);
    EmitInsn(0xB100001F | (negImm << 10) | (reg << 5));
  } else {
    EmitMovRegImm64(X16, static_cast<uint64_t>(imm));
    EmitInsn(kCmpXReg | (X16 << 16) | (reg << 5) | 0x1F);
  }
}

void Arm64Emitter::EmitCmpRegReg(Reg a, Reg b) { EmitInsn(kCmpXReg | (b << 16) | (a << 5) | 0x1F); }

static bool EncodeLogicalImmediate(uint64_t value, uint32_t *N, uint32_t *immr, uint32_t *imms) {
  if (value == 0 || value == ~0ULL) {
    return false;
  }

  int elementSize = 64;
  uint64_t pattern = value;
  while (elementSize > 2) {
    int half = elementSize / 2;
    uint64_t lower = pattern & ((1ULL << half) - 1);
    uint64_t upper = (pattern >> half) & ((1ULL << half) - 1);
    if (lower != upper) {
      break;
    }
    elementSize = half;
    pattern = lower;
  }

  int rotation = 0;
  uint64_t rotated = pattern;
  uint64_t elemMask = (1ULL << elementSize) - 1;
  while ((rotated & 1) == 0 && rotation < elementSize) {
    rotation++;
    rotated = ((pattern >> rotation) | (pattern << (elementSize - rotation))) & elemMask;
  }

  int ones = 0;
  uint64_t tmp = rotated;
  while ((tmp & 1) != 0 && ones < elementSize) {
    ones++;
    tmp >>= 1;
  }
  if (tmp != 0 || ones == 0) {
    return false;
  }

  *immr = rotation;
  if (elementSize == 64) {
    *N = 1;
    *imms = ones - 1;
  } else {
    *N = 0;
    int log2 = 0;
    int t = elementSize;
    while (t >>= 1) {
      log2++;
    }
    // imms top bits above log2 are 1s, bit[log2] is 0, low bits encode ones-1.
    uint32_t topMask = ((1U << (5 - log2)) - 1U) << (log2 + 1);
    *imms = (ones - 1) | topMask;
  }

  return true;
}

void Arm64Emitter::EmitTstRegImm(Reg reg, uint64_t imm) {
  uint32_t N, immr, imms;
  if (EncodeLogicalImmediate(imm, &N, &immr, &imms)) {
    EmitInsn(kAndsXImm | (1 << 31) | (N << 22) | (immr << 16) | (imms << 10) | (reg << 5) | 0x1F);
  } else {
    EmitMovRegImm64(X16, imm);
    EmitInsn(kAndsXReg | (X16 << 16) | (reg << 5) | 0x1F);
  }
}

void Arm64Emitter::EmitBcond(Condition cond, int32_t offset) {
  int32_t imm19 = offset / 4;
  EmitInsn(kBcond | ((imm19 & 0x7FFFF) << 5) | cond);
}

void Arm64Emitter::EmitB(int32_t offset) {
  int32_t imm26 = offset / 4;
  EmitInsn(kBUncond | (imm26 & 0x3FFFFFF));
}

void Arm64Emitter::EmitBrReg(Reg reg) { EmitInsn(kBrX | (reg << 5)); }

void Arm64Emitter::EmitBlrReg(Reg reg) { EmitInsn(kBlrX | (reg << 5)); }

void Arm64Emitter::EmitRet() { EmitInsn(kRet); }

void Arm64Emitter::EmitFmovDRegImm(DReg dst, double imm) {
  uint64_t bits;
  std::memcpy(&bits, &imm, sizeof(bits));
  EmitMovRegImm64(static_cast<Reg>(X16), bits);
  EmitInsn(kFmovDFromX | (X16 << 5) | dst);
}

void Arm64Emitter::EmitFmovDRegDReg(DReg dst, DReg src) {
  if (dst != src) {
    EmitInsn(kFmovDReg | (src << 5) | dst);
  }
}

void Arm64Emitter::EmitFaddDRegDReg(DReg dst, DReg src1, DReg src2) {
  EmitInsn(kFaddD | (src2 << 16) | (src1 << 5) | dst);
}

void Arm64Emitter::EmitFsubDRegDReg(DReg dst, DReg src1, DReg src2) {
  EmitInsn(kFsubD | (src2 << 16) | (src1 << 5) | dst);
}

void Arm64Emitter::EmitFmulDRegDReg(DReg dst, DReg src1, DReg src2) {
  EmitInsn(kFmulD | (src2 << 16) | (src1 << 5) | dst);
}

void Arm64Emitter::EmitFdivDRegDReg(DReg dst, DReg src1, DReg src2) {
  EmitInsn(kFdivD | (src2 << 16) | (src1 << 5) | dst);
}

void Arm64Emitter::EmitFcvtdsDRegDReg(DReg dst, DReg src) {
  if (dst != src) {
    EmitInsn(kFcvtds | (1 << 31) | (src << 5) | dst);
  }
}

void Arm64Emitter::EmitFcvtdsRegDReg(Reg dst, DReg src) { EmitInsn(kFcvtdsXdDn | (src << 5) | dst); }

void Arm64Emitter::EmitScvtfDRegReg(DReg dst, Reg src) { EmitInsn(kScvtfDX | (src << 5) | dst); }

void Arm64Emitter::EmitFcvtzsRegDReg(Reg dst, DReg src) { EmitInsn(kFcvtzsXD | (src << 5) | dst); }

void Arm64Emitter::EmitFnegDRegDReg(DReg dst, DReg src) { EmitInsn(kFnegD | (src << 5) | dst); }

void Arm64Emitter::EmitFcmpDRegDReg(DReg a, DReg b) { EmitInsn(kFcmpDReg | (b << 16) | (a << 5)); }

void Arm64Emitter::EmitFcmpDRegImmZero(DReg a) { EmitInsn(kFcmpDZero | (a << 5)); }

void Arm64Emitter::EmitLdrRegRegImm(Reg dst, Reg base, int32_t offset) {
  int32_t scaled = offset / 8;
  EmitInsn(kLdrX | (scaled << 10) | (base << 5) | dst);
}

void Arm64Emitter::EmitLdrWRegRegImm(Reg dst, Reg base, int32_t offset) {
  int32_t scaled = offset / 4;
  EmitInsn(kLdrW | (scaled << 10) | (base << 5) | dst);
}

void Arm64Emitter::EmitStrRegRegImm(Reg src, Reg base, int32_t offset) {
  int32_t scaled = offset / 8;
  EmitInsn(kStrX | (scaled << 10) | (base << 5) | src);
}

void Arm64Emitter::EmitLdrDRegRegImm(DReg dst, Reg base, int32_t offset) {
  int32_t scaled = offset / 8;
  EmitInsn(kLdrD | (scaled << 10) | (base << 5) | dst);
}

void Arm64Emitter::EmitStrDRegRegImm(DReg src, Reg base, int32_t offset) {
  int32_t scaled = offset / 8;
  EmitInsn(kStrD | (scaled << 10) | (base << 5) | src);
}

void Arm64Emitter::EmitStpRegRegRegImm(Reg a, Reg b, Reg base, int32_t offset) {
  int32_t scaled = offset / 8;
  uint32_t imm7 = static_cast<uint32_t>(scaled & 0x7F);
  if (scaled < 0) {
    imm7 = static_cast<uint32_t>((scaled & 0x7F));
  }
  EmitInsn(kStpX | (imm7 << 15) | (b << 10) | (base << 5) | a);
}

void Arm64Emitter::EmitLdpRegRegRegImm(Reg a, Reg b, Reg base, int32_t offset) {
  int32_t scaled = offset / 8;
  uint32_t imm7 = static_cast<uint32_t>(scaled & 0x7F);
  if (scaled < 0) {
    imm7 = static_cast<uint32_t>((scaled & 0x7F));
  }
  EmitInsn(kLdpX | (imm7 << 15) | (b << 10) | (base << 5) | a);
}

void Arm64Emitter::EmitStpDRegDRegRegImm(DReg a, DReg b, Reg base, int32_t offset) {
  int32_t scaled = offset / 8;
  uint32_t imm7 = static_cast<uint32_t>(scaled & 0x7F);
  if (scaled < 0) {
    imm7 = static_cast<uint32_t>((scaled & 0x7F));
  }
  EmitInsn(kStpD | (imm7 << 15) | (b << 10) | (base << 5) | a);
}

void Arm64Emitter::EmitLdpDRegDRegRegImm(DReg a, DReg b, Reg base, int32_t offset) {
  int32_t scaled = offset / 8;
  uint32_t imm7 = static_cast<uint32_t>(scaled & 0x7F);
  if (scaled < 0) {
    imm7 = static_cast<uint32_t>((scaled & 0x7F));
  }
  EmitInsn(kLdpD | (imm7 << 15) | (b << 10) | (base << 5) | a);
}

void Arm64Emitter::EmitNop() { EmitInsn(kNop); }

void Arm64Emitter::PatchBcondOffset(size_t patchInsnIndex, int32_t targetOffset) {
  int32_t insnOffset = static_cast<int32_t>(patchInsnIndex * sizeof(uint32_t));
  int32_t disp = (targetOffset - insnOffset) / 4;
  uint32_t imm19 = static_cast<uint32_t>(disp & 0x7FFFF);
  uint32_t cond = codeBuf_[patchInsnIndex] & 0xF;
  codeBuf_[patchInsnIndex] = kBcond | (imm19 << 5) | cond;
}

void Arm64Emitter::PatchBOffset(size_t patchInsnIndex, int32_t targetOffset) {
  int32_t insnOffset = static_cast<int32_t>(patchInsnIndex * sizeof(uint32_t));
  int32_t disp = (targetOffset - insnOffset) / 4;
  uint32_t imm26 = static_cast<uint32_t>(disp & 0x3FFFFFF);
  codeBuf_[patchInsnIndex] = kBUncond | imm26;
}

int32_t Arm64Emitter::ImmToLdrOffset(int32_t byteOffset) { return byteOffset / 8; }

bool Arm64Emitter::IsValidLdrOffset(int32_t byteOffset) {
  if (byteOffset < 0) {
    return false;
  }
  if ((byteOffset & 7) != 0) {
    return false;
  }
  int32_t scaled = byteOffset / 8;
  return scaled >= 0 && scaled <= 0xFFF;
}

}  // namespace jit
}  // namespace lang
