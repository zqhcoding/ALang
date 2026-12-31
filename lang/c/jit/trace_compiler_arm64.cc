#include "jit/trace_compiler_arm64.h"
#include "jit/jit_runtime.h"
// The back-edge scheduler-yield tick is DEFAULT-ON: it is the preemption
// point for compiled traces (a hot loop yields at its back-edge every
// kJitLoopTickInterval iterations, checking the slice wall-clock deadline
// and the async-preemption flag). The historic arm64 instability traced to
// the recorder's taken-branch/pc-gap shape bugs (since fixed in the
// recorder), not the tick machinery - the full suite passes with the tick
// across the parallel stress probes. AL_JIT_TICK=0 opts out.
#include <cstdlib>
static bool JitTickEnabled() {
  static bool enabled = [] {
    const char *v = std::getenv("AL_JIT_TICK");
    return v == nullptr || v[0] != '0';
  }();
  return enabled;
}
#include "vm/vm.h"
#include "common/logger.h"
#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/mman.h>
#include <pthread.h>
#else
#include <sys/mman.h>
#endif
#include <cstring>
#include <cstdlib>
#include <cstdio>

namespace lang {
namespace jit {

static constexpr int32_t kSlotSize = sizeof(lang::vm::Slot);
static constexpr int32_t kSlotDataOff = 0;

static int32_t VarDataOffset(uint32_t varIndex) { return static_cast<int32_t>(varIndex) * kSlotSize + kSlotDataOff; }

static uint64_t JitSlotTypeToNanTag(JitSlotType jt) {
  using namespace lang::vm;
  switch (jt) {
    case JitSlotBool:
      return Slot::kTagMisc;
    case JitSlotInt:
      return Slot::kTagInt;
    case JitSlotFloat:
      return Slot::kTagHigh;
    case JitSlotString:
      return Slot::kTagString;
    case JitSlotObject:
      return Slot::kTagObject;
    case JitSlotClass:
      return Slot::kTagClass;
    default:
      return 0;
  }
}

// GP register pool (25 registers).
// Caller-saved (clobbered by helper calls): X0-X15, X18.
// Callee-saved (preserved across calls): X21-X28.
// X19 = varsBase (dedicated), X20 = framePtr (dedicated).
// X16/X17 reserved as emitter scratch (materializing large immediates); the
// back-edge tick check (EmitLoopTickCheck) also uses them transiently - they
// are dead at the loop head between iterations.
static const Arm64Emitter::Reg kGpRegPool[] = {
  Arm64Emitter::X0,  Arm64Emitter::X1,  Arm64Emitter::X2,  Arm64Emitter::X3,  Arm64Emitter::X4,
  Arm64Emitter::X5,  Arm64Emitter::X6,  Arm64Emitter::X7,  Arm64Emitter::X8,  Arm64Emitter::X9,
  Arm64Emitter::X10, Arm64Emitter::X11, Arm64Emitter::X12, Arm64Emitter::X13, Arm64Emitter::X14,
  Arm64Emitter::X15, Arm64Emitter::X18, Arm64Emitter::X21, Arm64Emitter::X22, Arm64Emitter::X23,
  Arm64Emitter::X24, Arm64Emitter::X25, Arm64Emitter::X26, Arm64Emitter::X27, Arm64Emitter::X28,
};

static const Arm64Emitter::DReg kDRegPool[] = {
  Arm64Emitter::D0,  Arm64Emitter::D1,  Arm64Emitter::D2,  Arm64Emitter::D3,  Arm64Emitter::D4,  Arm64Emitter::D5,
  Arm64Emitter::D6,  Arm64Emitter::D7,  Arm64Emitter::D8,  Arm64Emitter::D9,  Arm64Emitter::D10, Arm64Emitter::D11,
  Arm64Emitter::D12, Arm64Emitter::D13, Arm64Emitter::D14, Arm64Emitter::D15,
};

TraceCompilerArm64::TraceCompilerArm64(Trace &trace, bool jitDump)
    : trace_(trace),
      codeBuf_(),
      emitter_(codeBuf_),
      nextGpReg_(0),
      nextDReg_(0),
      frameSize_(kFrameSize),
      compileFailed_(false),
      jitDump_(jitDump) {}

Arm64Emitter::Reg TraceCompilerArm64::AllocGpReg(IrRef ref) {
  auto it = irRefToGpReg_.find(ref.id);
  if (it != irRefToGpReg_.end()) {
    return it->second;
  }
  Arm64Emitter::Reg reg;
  if (!freeGpRegs_.empty()) {
    reg = freeGpRegs_.back();
    freeGpRegs_.pop_back();
  } else {
    if (nextGpReg_ >= kMaxGpRegs) {
      LOG_W << "JIT(arm64): GP register pool exhausted (" << static_cast<uint32_t>(irRefToGpReg_.size()) << " refs, "
            << kMaxGpRegs << " regs). Aborting trace.";
      compileFailed_ = true;
      return Arm64Emitter::X0;
    }
    reg = kGpRegPool[nextGpReg_++];
  }
  irRefToGpReg_[ref.id] = reg;
  return reg;
}

Arm64Emitter::DReg TraceCompilerArm64::AllocDReg(IrRef ref) {
  auto it = irRefToDReg_.find(ref.id);
  if (it != irRefToDReg_.end()) {
    return it->second;
  }
  Arm64Emitter::DReg reg;
  if (!freeDRegs_.empty()) {
    reg = freeDRegs_.back();
    freeDRegs_.pop_back();
  } else {
    if (nextDReg_ >= kMaxDRegs) {
      LOG_W << "JIT(arm64): D register pool exhausted (" << nextDReg_ << "/" << kMaxDRegs << "). Aborting trace.";
      compileFailed_ = true;
      return Arm64Emitter::D0;
    }
    reg = kDRegPool[nextDReg_++];
  }
  irRefToDReg_[ref.id] = reg;
  return reg;
}

Arm64Emitter::Reg TraceCompilerArm64::GetGpReg(IrRef ref) {
  auto it = irRefToGpReg_.find(ref.id);
  if (it == irRefToGpReg_.end()) {
    abort();
  }
  return it->second;
}

Arm64Emitter::DReg TraceCompilerArm64::GetDReg(IrRef ref) {
  auto it = irRefToDReg_.find(ref.id);
  if (it == irRefToDReg_.end()) {
    abort();
  }
  return it->second;
}

bool TraceCompilerArm64::IsCallerSavedGp(Arm64Emitter::Reg reg) {
  return reg <= Arm64Emitter::X15 || reg == Arm64Emitter::X18;
}

bool TraceCompilerArm64::IsCallerSavedD(Arm64Emitter::DReg reg) { return reg <= Arm64Emitter::D7; }

int32_t TraceCompilerArm64::GpSpillOff(Arm64Emitter::Reg reg) {
  if (reg == Arm64Emitter::X18) {
    return 128;
  }
  return static_cast<int32_t>(reg) * 8;
}

int32_t TraceCompilerArm64::DSpillOff(Arm64Emitter::DReg reg) { return kDSpillBase + static_cast<int32_t>(reg) * 8; }

void TraceCompilerArm64::EmitSaveCallerSavedRegs() {
  for (uint32_t i = 0; i < nextGpReg_; ++i) {
    Arm64Emitter::Reg r = kGpRegPool[i];
    if (IsCallerSavedGp(r)) {
      emitter_.EmitStrRegRegImm(r, Arm64Emitter::SP, GpSpillOff(r));
    }
  }
  for (uint32_t i = 0; i < nextDReg_; ++i) {
    Arm64Emitter::DReg r = kDRegPool[i];
    if (IsCallerSavedD(r)) {
      emitter_.EmitStrDRegRegImm(r, Arm64Emitter::SP, DSpillOff(r));
    }
  }
}

void TraceCompilerArm64::EmitRestoreCallerSavedRegs() {
  for (uint32_t i = 0; i < nextGpReg_; ++i) {
    Arm64Emitter::Reg r = kGpRegPool[i];
    if (IsCallerSavedGp(r)) {
      emitter_.EmitLdrRegRegImm(r, Arm64Emitter::SP, GpSpillOff(r));
    }
  }
  for (uint32_t i = 0; i < nextDReg_; ++i) {
    Arm64Emitter::DReg r = kDRegPool[i];
    if (IsCallerSavedD(r)) {
      emitter_.EmitLdrDRegRegImm(r, Arm64Emitter::SP, DSpillOff(r));
    }
  }
}

void TraceCompilerArm64::EmitLoadArgFromRegOrSpill(Arm64Emitter::Reg dst, Arm64Emitter::Reg src) {
  if (IsCallerSavedGp(src)) {
    emitter_.EmitLdrRegRegImm(dst, Arm64Emitter::SP, GpSpillOff(src));
  } else {
    emitter_.EmitMovRegReg(dst, src);
  }
}

void TraceCompilerArm64::EmitLoadObjectArgFromRegOrSpill(Arm64Emitter::Reg dst, Arm64Emitter::Reg src) {
  EmitLoadArgFromRegOrSpill(dst, src);
  emitter_.EmitMovRegImm64(Arm64Emitter::X17, lang::vm::Slot::kPtrMask);
  emitter_.EmitAndRegReg(dst, dst, Arm64Emitter::X17);
}

void TraceCompilerArm64::EmitReleaseObjectRef(Arm64Emitter::Reg ptrReg) {
  // The value register is live at this point (its last use just ran) - read
  // it directly, no spill window involved. Save/restore the caller-saved
  // pool around the helper call like every other runtime helper.
  EmitSaveCallerSavedRegs();
  emitter_.EmitMovRegReg(Arm64Emitter::X0, ptrReg);
  emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(LangJitReleaseObjectRef));
  emitter_.EmitBlrReg(Arm64Emitter::X9);
  EmitRestoreCallerSavedRegs();
}

void TraceCompilerArm64::LoadSlotData(Arm64Emitter::Reg dst, uint32_t varIndex) {
  emitter_.EmitLdrRegRegImm(dst, Arm64Emitter::X19, VarDataOffset(varIndex));
}

void TraceCompilerArm64::StoreSlotData(Arm64Emitter::Reg src, uint32_t varIndex) {
  emitter_.EmitStrRegRegImm(src, Arm64Emitter::X19, VarDataOffset(varIndex));
}

uint8_t *TraceCompilerArm64::Compile() {
  codeBuf_.clear();
  irRefToGpReg_.clear();
  irRefToDReg_.clear();
  sideExitOffsets_.clear();
  guardPatches_.clear();
  storeCommits_.clear();
  nextGpReg_ = 0;
  nextDReg_ = 0;
  freeGpRegs_.clear();
  freeDRegs_.clear();
  lastUseGp_.clear();
  lastUseDReg_.clear();
  loopBackPatchOffset_ = 0;
  compileFailed_ = false;

  // Grow the frame so it can hold the argv buffer of the largest recorded
  // method call; the buffer itself always starts at kArgsBufBase (384), which
  // keeps every other fixed offset in the frame untouched.
  size_t maxArgBytes = 0;
  for (const IrNode &n : trace_.nodes) {
    if (n.opcode == IR_CALL_METHOD_RUNTIME || n.opcode == IR_NEW_OBJECT) {
      size_t bytes = n.argRefs.size() * 8;
      if (bytes > maxArgBytes) {
        maxArgBytes = bytes;
      }
    }
  }
  frameSize_ = kFrameSize + static_cast<int32_t>((maxArgBytes + 15) & ~static_cast<size_t>(15));

  // Ref ids of the trace's constructed objects: their registers carry the
  // construction pin that must be released at the value's last use.
  newObjectResultIds_.clear();
  for (size_t i = 0; i < trace_.nodes.size(); ++i) {
    if (trace_.nodes[i].opcode == IR_NEW_OBJECT) {
      newObjectResultIds_.insert(static_cast<uint32_t>(i));
    }
  }

  for (size_t i = 0; i < trace_.nodes.size(); ++i) {
    const IrNode &node = trace_.nodes[i];
    if (node.operandA.id != 0) {
      if (node.operandA.type == IR_FLOAT) {
        lastUseDReg_[node.operandA.id] = i;
      } else {
        lastUseGp_[node.operandA.id] = i;
      }
    }
    if (node.operandB.id != 0) {
      if (node.operandB.type == IR_FLOAT) {
        lastUseDReg_[node.operandB.id] = i;
      } else {
        lastUseGp_[node.operandB.id] = i;
      }
    }
    for (const IrRef &ar : node.argRefs) {
      if (ar.type == IR_FLOAT) {
        lastUseDReg_[ar.id] = i;
      } else {
        lastUseGp_[ar.id] = i;
      }
    }
  }

  if (jitDump_) {
    // Raw stderr, not the logger: --jit-dump is a CLI-requested diagnostic
    // dump whose exact "Trace IR" format is asserted by tests/jit/*.al.jitdump
    // and must stay independent of logger level/format configuration.
    fprintf(stderr, "Trace IR (arm64, codeIndex=%zu loopStartPc=%u):\n", trace_.codeIndex, trace_.loopStartPc);
    for (size_t i = 0; i < trace_.nodes.size(); ++i) {
      const IrNode &n = trace_.nodes[i];
      fprintf(stderr, "  [%zu] op=%d %-20s res=%s a=%s(%u) b=%s(%u) local=%u const=%lld guardId=%u exitId=%u pc=%u\n",
              i, static_cast<int>(n.opcode), n.OpcodeName(), n.TypeName(),
              n.operandA.type == IR_FLOAT  ? "f"
              : n.operandA.type == IR_PTR  ? "p"
              : n.operandA.type == IR_BOOL ? "b"
              : n.operandA.type == IR_INT  ? "i"
                                           : "v",
              n.operandA.id,
              n.operandB.type == IR_FLOAT  ? "f"
              : n.operandB.type == IR_PTR  ? "p"
              : n.operandB.type == IR_BOOL ? "b"
              : n.operandB.type == IR_INT  ? "i"
                                           : "v",
              n.operandB.id, n.localIndex, static_cast<long long>(n.constIntVal), n.guardId, n.exitId, n.srcPc);
    }
  }

  // Classify type guards: a guard whose local is stored anywhere in the
  // trace with a value whose runtime tag can differ from the guard's
  // expectation (unknown-type fallback results, or a differently-tagged
  // producer) must re-check on every iteration - the back-edge re-enters
  // the body and the guarded load pulls whatever the previous iteration
  // stored, unchecked by a once-at-entry check. Guards whose local never
  // takes a risky store keep the prologue check (zero per-iteration cost).
  inlineTypeGuardNodes_.clear();
  auto storeTagMatchesGuard = [](IrType value, JitSlotType expected) {
    switch (value) {
      case IR_INT:
        return expected == JitSlotInt;
      case IR_FLOAT:
        return expected == JitSlotFloat;
      case IR_BOOL:
        return expected == JitSlotBool;
      case IR_PTR:
        // IR_PTR producers may hold objects, interned strings, or class
        // callables - only a string-expected guard accepts every possible
        // tag (the string guard accepts owned and interned encodings).
        return expected == JitSlotString;
      default:
        return false;  // IR_VOID: the runtime type is unknowable
    }
  };
  for (size_t g = 0; g < trace_.nodes.size(); ++g) {
    const IrNode &guard = trace_.nodes[g];
    if (guard.opcode != IR_GUARD_TYPE) {
      continue;
    }
    for (size_t s = 0; s < trace_.nodes.size(); ++s) {
      const IrNode &st = trace_.nodes[s];
      if (st.opcode == IR_STORE_LOCAL && st.localIndex == guard.localIndex &&
          !storeTagMatchesGuard(st.operandA.type, guard.expectedSlotType)) {
        inlineTypeGuardNodes_.insert(static_cast<uint32_t>(g));
        break;
      }
    }
  }

  EmitPrologue();

  // Only traces with an internal loop (the IR_JUMP back-edge to the trace
  // head) carry the scheduler-yield tick check; straight-line traces are
  // bounded by their node count and terminate on their own.
  bool hasLoopJump = false;
  for (const IrNode &n : trace_.nodes) {
    if (n.opcode == IR_JUMP) {
      hasLoopJump = true;
      break;
    }
  }
  // The back-edge patch target must BE the tick check: capturing
  // loopBodyStart before emitting it makes every back-edge re-run the
  // decrement. Capturing it after would strand the check on the entry path
  // only (executed once per trace entry, never per iteration).
  size_t loopBodyStart = emitter_.CurrentOffset();
  if (hasLoopJump && JitTickEnabled()) {
    EmitLoopTickCheck();
  }

  for (size_t i = 0; i < trace_.nodes.size(); ++i) {
    if (compileFailed_) {
      return nullptr;
    }
    const IrNode &node = trace_.nodes[i];
    IrRef result(static_cast<uint32_t>(i), node.resultType);
    CompileNode(node, i);
    if (compileFailed_) {
      return nullptr;
    }
    // Construction-pin release: JitNewObject hands the trace a GcRef pin
    // with no owner. At the value's last use (the register still holds the
    // masked pointer), drop the pin - the storing path adopted its own
    // reference and borrow-only consumers hold nothing.
    auto releaseIfNewObjectResult = [&](const IrRef &ref) {
      if (ref.id != 0 && newObjectResultIds_.count(ref.id) != 0) {
        auto gpIt = lastUseGp_.find(ref.id);
        if (gpIt != lastUseGp_.end() && gpIt->second == i) {
          auto regIt = irRefToGpReg_.find(ref.id);
          if (regIt != irRefToGpReg_.end()) {
            EmitReleaseObjectRef(regIt->second);
          }
        }
      }
    };
    releaseIfNewObjectResult(node.operandA);
    releaseIfNewObjectResult(node.operandB);
    for (const IrRef &ar : node.argRefs) {
      releaseIfNewObjectResult(ar);
    }
    if (node.operandA.id != 0) {
      auto gpIt = lastUseGp_.find(node.operandA.id);
      if (gpIt != lastUseGp_.end() && gpIt->second == i) {
        auto regIt = irRefToGpReg_.find(node.operandA.id);
        if (regIt != irRefToGpReg_.end()) {
          freeGpRegs_.push_back(regIt->second);
          irRefToGpReg_.erase(regIt);
        }
      }
      auto dIt = lastUseDReg_.find(node.operandA.id);
      if (dIt != lastUseDReg_.end() && dIt->second == i) {
        auto regIt = irRefToDReg_.find(node.operandA.id);
        if (regIt != irRefToDReg_.end()) {
          freeDRegs_.push_back(regIt->second);
          irRefToDReg_.erase(regIt);
        }
      }
    }
    if (node.operandB.id != 0) {
      auto gpIt = lastUseGp_.find(node.operandB.id);
      if (gpIt != lastUseGp_.end() && gpIt->second == i) {
        auto regIt = irRefToGpReg_.find(node.operandB.id);
        if (regIt != irRefToGpReg_.end()) {
          freeGpRegs_.push_back(regIt->second);
          irRefToGpReg_.erase(regIt);
        }
      }
      auto dIt = lastUseDReg_.find(node.operandB.id);
      if (dIt != lastUseDReg_.end() && dIt->second == i) {
        auto regIt = irRefToDReg_.find(node.operandB.id);
        if (regIt != irRefToDReg_.end()) {
          freeDRegs_.push_back(regIt->second);
          irRefToDReg_.erase(regIt);
        }
      }
    }
    for (const IrRef &ar : node.argRefs) {
      auto gpIt = lastUseGp_.find(ar.id);
      if (gpIt != lastUseGp_.end() && gpIt->second == i) {
        auto regIt = irRefToGpReg_.find(ar.id);
        if (regIt != irRefToGpReg_.end()) {
          freeGpRegs_.push_back(regIt->second);
          irRefToGpReg_.erase(regIt);
        }
      }
      auto dIt = lastUseDReg_.find(ar.id);
      if (dIt != lastUseDReg_.end() && dIt->second == i) {
        auto regIt = irRefToDReg_.find(ar.id);
        if (regIt != irRefToDReg_.end()) {
          freeDRegs_.push_back(regIt->second);
          irRefToDReg_.erase(regIt);
        }
      }
    }
  }

  EmitSideExitStubs();

  EmitAttrRedoStubs();

  PatchGuardJumps();

  if (loopBackPatchOffset_ != 0) {
    emitter_.PatchBOffset(loopBackPatchOffset_, static_cast<int32_t>(loopBodyStart));
  }

  if (hasLoopJump && JitTickEnabled()) {
    EmitLoopTickSlowPath(loopBodyStart);
    EmitLoopTickYieldStub();
    emitter_.PatchBcondOffset(loopTickBcondPatchInsn_, static_cast<int32_t>(loopTickSlowPathOffset_));
    emitter_.PatchBcondOffset(loopTickSlowBcondPatchInsn_, static_cast<int32_t>(loopTickYieldStubOffset_));
  }

  // Park / exception stubs for fallback method calls: the branch sites set
  // X1 = the per-node resume pc (park ignores it), the stubs supply the
  // exit id and tear the JIT frame down before tail-calling the handler.
  if (!parkPatches_.empty()) {
    size_t parkStubOffset = emitter_.CurrentOffset();
    EmitYieldTeardownTailCall(jit::kJitParkYieldExitId, true);
    for (size_t off : parkPatches_) {
      emitter_.PatchBcondOffset(off, static_cast<int32_t>(parkStubOffset));
    }
  }
  if (!exceptionPatches_.empty()) {
    size_t excStubOffset = emitter_.CurrentOffset();
    EmitYieldTeardownTailCall(jit::kJitExceptionExitId, false);
    for (size_t off : exceptionPatches_) {
      emitter_.PatchBcondOffset(off, static_cast<int32_t>(excStubOffset));
    }
  }

  size_t nativeCodeSize = codeBuf_.size() * sizeof(uint32_t);
  if (nativeCodeSize == 0) {
    return nullptr;
  }
#ifdef _WIN32
  void *mem = VirtualAlloc(nullptr, nativeCodeSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
  if (mem == nullptr) {
    return nullptr;
  }
  memcpy(mem, codeBuf_.data(), nativeCodeSize);
  FlushInstructionCache(GetCurrentProcess(), mem, nativeCodeSize);
#elif defined(__APPLE__)
  // Apple Silicon W^X: PROT_WRITE|PROT_EXEC without MAP_JIT returns EACCES.
  // Use MAP_JIT + pthread_jit_write_protect_np() to toggle W/X states.
  void *mem =
    mmap(nullptr, nativeCodeSize, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
  if (mem == MAP_FAILED) {
    return nullptr;
  }
  pthread_jit_write_protect_np(0);  // write mode
  memcpy(mem, codeBuf_.data(), nativeCodeSize);
  pthread_jit_write_protect_np(1);  // execute mode
#else
  void *mem = mmap(nullptr, nativeCodeSize, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mem == MAP_FAILED) {
    return nullptr;
  }
  memcpy(mem, codeBuf_.data(), nativeCodeSize);
#endif

  trace_.nativeCode = static_cast<uint8_t *>(mem);
  trace_.nativeCodeSize = nativeCodeSize;
  trace_.nativeEntryOffset = 0;
  trace_.isCompiled = true;
  if (jitDump_) {
    // Raw stderr: CLI-requested dump, see the Trace IR note above.
    fprintf(stderr, "JIT(arm64) code at %p, size=%zu:\n", mem, nativeCodeSize);
    for (size_t i = 0; i < nativeCodeSize; ++i) {
      if (i > 0 && i % 16 == 0) {
        fprintf(stderr, "\n");
      }
      fprintf(stderr, "%02x ", static_cast<uint8_t *>(mem)[i]);
    }
    fprintf(stderr, "\n");
  }

  return trace_.nativeCode + trace_.nativeEntryOffset;
}

void TraceCompilerArm64::EmitPrologue() {
  // Set up frame: SP -= frameSize_
  emitter_.EmitSubRegRegImm(Arm64Emitter::SP, Arm64Emitter::SP, frameSize_);

  // Save callee-saved GP: X19-X28 + LR
  emitter_.EmitStpRegRegRegImm(Arm64Emitter::X19, Arm64Emitter::X20, Arm64Emitter::SP, 224);
  emitter_.EmitStpRegRegRegImm(Arm64Emitter::X21, Arm64Emitter::X22, Arm64Emitter::SP, 240);
  emitter_.EmitStpRegRegRegImm(Arm64Emitter::X23, Arm64Emitter::X24, Arm64Emitter::SP, 256);
  emitter_.EmitStpRegRegRegImm(Arm64Emitter::X25, Arm64Emitter::X26, Arm64Emitter::SP, 272);
  emitter_.EmitStpRegRegRegImm(Arm64Emitter::X27, Arm64Emitter::X28, Arm64Emitter::SP, 288);
  // Save LR at [SP, #304]
  emitter_.EmitStrRegRegImm(Arm64Emitter::X30, Arm64Emitter::SP, 304);

  // Save callee-saved D: D8-D15
  emitter_.EmitStpDRegDRegRegImm(Arm64Emitter::D8, Arm64Emitter::D9, Arm64Emitter::SP, 320);
  emitter_.EmitStpDRegDRegRegImm(Arm64Emitter::D10, Arm64Emitter::D11, Arm64Emitter::SP, 336);
  emitter_.EmitStpDRegDRegRegImm(Arm64Emitter::D12, Arm64Emitter::D13, Arm64Emitter::SP, 352);
  emitter_.EmitStpDRegDRegRegImm(Arm64Emitter::D14, Arm64Emitter::D15, Arm64Emitter::SP, 368);

  // Move entry args into dedicated registers:
  //   X0 = varsBase (Slot* frame_->vars.data())
  //   X1 = framePtr (Frame* frame_)
  emitter_.EmitMovRegReg(Arm64Emitter::X19, Arm64Emitter::X0);
  emitter_.EmitMovRegReg(Arm64Emitter::X20, Arm64Emitter::X1);

  // Emit type guards recorded for this trace. Risky-store guards are emitted
  // inline (CompileNode) and re-check per iteration; the rest fire once here,
  // at trace entry, and resume at the loop head (nothing of the loop has run
  // yet).
  for (size_t i = 0; i < trace_.nodes.size(); ++i) {
    const IrNode &node = trace_.nodes[i];
    if (node.opcode == IR_GUARD_TYPE && inlineTypeGuardNodes_.count(static_cast<uint32_t>(i)) == 0) {
      EmitTypeGuard(node, node.entryExitId != 0 ? node.entryExitId : node.exitId);
    }
  }
}

void TraceCompilerArm64::EmitLoopTickCheck() {
  // Emitted at the loop-body entry (the IR_JUMP back-edge patch target):
  // decrement the global tick counter and branch to the slow path when it
  // drains. X16/X17 are emitter scratch - dead at the loop head between
  // iterations - so using them costs no live IR value. The helper (called
  // from the slow path) resets the counter when it does not request a yield.
  emitter_.EmitMovRegImm64(Arm64Emitter::X16, reinterpret_cast<uint64_t>(&gJitLoopTickCounter));
  emitter_.EmitLdrRegRegImm(Arm64Emitter::X17, Arm64Emitter::X16, 0);
  // SUBS, not SUB: ARM64 SUB does not set NZCV (x86 SUB sets ZF), so the
  // B.EQ below must test the decremented value itself. With plain SUB the
  // branch tested stale body flags and the slow path fired on nearly every
  // check.
  emitter_.EmitSubsRegRegImm(Arm64Emitter::X17, Arm64Emitter::X17, 1);
  emitter_.EmitStrRegRegImm(Arm64Emitter::X17, Arm64Emitter::X16, 0);
  loopTickBcondPatchInsn_ = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);  // -> slow path (patched in Compile)
}

void TraceCompilerArm64::EmitLoopTickSlowPath(size_t loopBodyStart) {
  loopTickSlowPathOffset_ = emitter_.CurrentOffset();
  // The check fires between iterations, where any caller-saved pool register
  // can hold a live IR value: spill them to the frame spill slots (the same
  // slots helper calls use - free at the back-edge), call the deadline
  // helper, then restore. X17 (emitter scratch, never allocated to IR refs)
  // stashes the helper's return value across the restore, which reloads X0.
  EmitSaveCallerSavedRegs();
  emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(LangJitLoopTick));
  emitter_.EmitBlrReg(Arm64Emitter::X9);
  emitter_.EmitMovRegReg(Arm64Emitter::X17, Arm64Emitter::X0);
  EmitRestoreCallerSavedRegs();
  emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0);
  loopTickSlowBcondPatchInsn_ = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);  // -> yield stub (patched in Compile)
  // No yield: the helper re-armed the counter; re-run the check, which
  // falls through into the loop body.
  size_t backInsn = codeBuf_.size();
  emitter_.EmitB(0);
  emitter_.PatchBOffset(backInsn, static_cast<int32_t>(loopBodyStart));
}

void TraceCompilerArm64::EmitLoopTickYieldStub() {
  loopTickYieldStubOffset_ = emitter_.CurrentOffset();
  // The slow path restored everything it saved, so the frame is at the
  // post-prologue state: restore the prologue-saved callee-saved registers
  // (same sequence as EmitSideExitStubs), tear down the frame, then tail
  // call the handler with the yield exit id. Resume pc = loop head; the
  // interpreter re-runs the loop-head instruction after the slice yields.
  EmitYieldTeardownTailCall(jit::kJitLoopTickYieldExitId, true);
}

void TraceCompilerArm64::EmitYieldTeardownTailCall(uint32_t exitId, bool setResumePc) {
  // Restore the prologue-saved callee-saved registers, tear down the frame,
  // then tail call the handler. X1 = resume pc: set from loopStartPc unless
  // the caller pre-loaded the per-node resume pc (the exception stub's case
  // - its branch sites set X1 before branching).
  const uint64_t codeIndex = trace_.codeIndex;
  emitter_.EmitLdpDRegDRegRegImm(Arm64Emitter::D14, Arm64Emitter::D15, Arm64Emitter::SP, 368);
  emitter_.EmitLdpDRegDRegRegImm(Arm64Emitter::D12, Arm64Emitter::D13, Arm64Emitter::SP, 352);
  emitter_.EmitLdpDRegDRegRegImm(Arm64Emitter::D10, Arm64Emitter::D11, Arm64Emitter::SP, 336);
  emitter_.EmitLdpDRegDRegRegImm(Arm64Emitter::D8, Arm64Emitter::D9, Arm64Emitter::SP, 320);
  emitter_.EmitLdrRegRegImm(Arm64Emitter::X30, Arm64Emitter::SP, 304);
  emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X27, Arm64Emitter::X28, Arm64Emitter::SP, 288);
  emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X25, Arm64Emitter::X26, Arm64Emitter::SP, 272);
  emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X23, Arm64Emitter::X24, Arm64Emitter::SP, 256);
  emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X21, Arm64Emitter::X22, Arm64Emitter::SP, 240);
  emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X19, Arm64Emitter::X20, Arm64Emitter::SP, 224);
  emitter_.EmitAddRegRegImm(Arm64Emitter::SP, Arm64Emitter::SP, frameSize_);
  // X0 = codeIndex, X1 = pc, X2 = exitId, X3 = tracePc (loopStartPc)
  emitter_.EmitMovRegImm64(Arm64Emitter::X0, codeIndex);
  if (setResumePc) {
    emitter_.EmitMovRegImm32(Arm64Emitter::X1, trace_.loopStartPc);
  }
  emitter_.EmitMovRegImm32(Arm64Emitter::X2, exitId);
  emitter_.EmitMovRegImm32(Arm64Emitter::X3, trace_.loopStartPc);
  emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitSideExitHandler));
  emitter_.EmitBrReg(Arm64Emitter::X9);
}

void TraceCompilerArm64::EmitTypeGuard(const IrNode &node, uint32_t exitId) {
  int32_t dataOff = VarDataOffset(node.localIndex);

  // Load raw slot data, extract top 16 bits
  emitter_.EmitLdrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X19, dataOff);
  emitter_.EmitLsrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 48);

  if (node.expectedSlotType == JitSlotFloat) {
    // Float: valid double has top16 < 0xFFF0 (kTagHigh >> 48).
    // Side-exit if top16 >= 0xFFF0 (i.e. value is NaN-boxed non-float).
    // The heap-boxed int64 tag (kTagInt64Box = 0x7FFC) also sits below
    // kTagHigh but is NOT a double - reject it explicitly, otherwise a
    // float-typed local holding a boxed int64 passes the guard and its
    // GcBytes pointer is read as raw double bits.
    emitter_.EmitMovRegImm64(Arm64Emitter::X17, 0xFFF0);
    emitter_.EmitCmpRegReg(Arm64Emitter::X16, Arm64Emitter::X17);
    size_t patchInsn = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_CS, 0);
    guardPatches_.push_back({patchInsn, exitId});
    emitter_.EmitMovRegImm64(Arm64Emitter::X17, static_cast<uint64_t>(lang::vm::Slot::kTagInt64Box >> 48));
    emitter_.EmitCmpRegReg(Arm64Emitter::X16, Arm64Emitter::X17);
    patchInsn = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
    guardPatches_.push_back({patchInsn, exitId});
  } else if (node.expectedSlotType == JitSlotString) {
    // String: accept BOTH string representations - owned heap strings
    // (kTagString = 0xFFF2) and borrowed intern-pool members
    // (kTagInternedString = 0xFFFD). The interpreter's IsString() treats
    // them identically and a local can legally flip between the two (a
    // compile-time const local vs a runtime subscript result), so an
    // exact-tag guard would churn the trace on a representation change
    // even though the content semantics are identical.
    emitter_.EmitMovRegImm64(Arm64Emitter::X17, static_cast<uint64_t>(lang::vm::Slot::kTagString >> 48));
    emitter_.EmitCmpRegReg(Arm64Emitter::X16, Arm64Emitter::X17);
    // First tag matched: skip the second check. The internal branch's
    // distance depends on how many instructions EmitMovRegImm64 expands
    // to, so it is back-patched after the second check is emitted (same
    // mechanism as PatchGuardJumps).
    size_t skipInsn = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
    emitter_.EmitMovRegImm64(Arm64Emitter::X17, static_cast<uint64_t>(lang::vm::Slot::kTagInternedString >> 48));
    emitter_.EmitCmpRegReg(Arm64Emitter::X16, Arm64Emitter::X17);
    size_t patchInsn = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
    guardPatches_.push_back({patchInsn, exitId});
    size_t delta = codeBuf_.size() - (skipInsn + 1);  // in instructions
    emitter_.PatchBcondOffset(skipInsn, static_cast<int32_t>((skipInsn + 1 + delta) * 4));
  } else {
    // Exact tag match: side-exit if top16 != expected tag
    uint64_t expectedTag = JitSlotTypeToNanTag(node.expectedSlotType);
    uint32_t tag16 = static_cast<uint32_t>(expectedTag >> 48);
    emitter_.EmitMovRegImm64(Arm64Emitter::X17, static_cast<uint64_t>(tag16));
    emitter_.EmitCmpRegReg(Arm64Emitter::X16, Arm64Emitter::X17);
    size_t patchInsn = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
    guardPatches_.push_back({patchInsn, exitId});
  }

  if (exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(exitId + 1, 0);
  }
}

void TraceCompilerArm64::CompileNode(const IrNode &node, size_t nodeIndex) {
  IrRef result(static_cast<uint32_t>(nodeIndex), node.resultType);

  switch (node.opcode) {
    case IR_NOP:
      break;
    case IR_LOAD_CONST_INT:
      CompileLoadConstInt(node, result);
      break;
    case IR_LOAD_CONST_FLOAT:
      CompileLoadConstFloat(node, result);
      break;
    case IR_LOAD_CONST_VOID:
      CompileLoadConstVoid(node, result);
      break;
    case IR_LOAD_CONST_PTR:
      CompileLoadConstPtr(node, result);
      break;
    case IR_LOAD_LOCAL:
      CompileLoadLocal(node, result);
      break;
    case IR_STORE_LOCAL:
      CompileStoreLocal(node);
      break;
    case IR_ADD_INT:
      CompileAddInt(node, result);
      break;
    case IR_SUB_INT:
      CompileSubInt(node, result);
      break;
    case IR_MUL_INT:
      CompileMulInt(node, result);
      break;
    case IR_MOD_INT:
      CompileModInt(node, result);
      break;
    case IR_NEG_INT:
      CompileNegInt(node, result);
      break;
    case IR_ADD_FLOAT:
      CompileAddFloat(node, result);
      break;
    case IR_SUB_FLOAT:
      CompileSubFloat(node, result);
      break;
    case IR_MUL_FLOAT:
      CompileMulFloat(node, result);
      break;
    case IR_DIV_FLOAT:
      CompileDivFloat(node, result);
      break;
    case IR_MOD_FLOAT:
      CompileModFloat(node, result);
      break;
    case IR_NEG_FLOAT:
      CompileNegFloat(node, result);
      break;
    case IR_INT_TO_FLOAT:
      CompileIntToFloat(node, result);
      break;
    case IR_FLOAT_TO_INT:
      CompileFloatToInt(node, result);
      break;
    case IR_CMP_LT_INT:
      CompileCmpInt(IR_CMP_LT_INT, node, result);
      break;
    case IR_CMP_LE_INT:
      CompileCmpInt(IR_CMP_LE_INT, node, result);
      break;
    case IR_CMP_EQ_INT:
      CompileCmpInt(IR_CMP_EQ_INT, node, result);
      break;
    case IR_CMP_NE_INT:
      CompileCmpInt(IR_CMP_NE_INT, node, result);
      break;
    case IR_CMP_GT_INT:
      CompileCmpInt(IR_CMP_GT_INT, node, result);
      break;
    case IR_CMP_GE_INT:
      CompileCmpInt(IR_CMP_GE_INT, node, result);
      break;
    case IR_CMP_LT_FLOAT:
      CompileCmpFloat(IR_CMP_LT_FLOAT, node, result);
      break;
    case IR_CMP_LE_FLOAT:
      CompileCmpFloat(IR_CMP_LE_FLOAT, node, result);
      break;
    case IR_CMP_EQ_FLOAT:
      CompileCmpFloat(IR_CMP_EQ_FLOAT, node, result);
      break;
    case IR_CMP_NE_FLOAT:
      CompileCmpFloat(IR_CMP_NE_FLOAT, node, result);
      break;
    case IR_CMP_GT_FLOAT:
      CompileCmpFloat(IR_CMP_GT_FLOAT, node, result);
      break;
    case IR_CMP_GE_FLOAT:
      CompileCmpFloat(IR_CMP_GE_FLOAT, node, result);
      break;
    case IR_GUARD_TYPE:
      // Risky-store guards re-check per iteration at their recorded position
      // (the previous iteration's store may have changed the local's tag);
      // the rest are already emitted in the prologue.
      if (inlineTypeGuardNodes_.count(static_cast<uint32_t>(nodeIndex)) != 0) {
        EmitTypeGuard(node, node.exitId);
      }
      break;
    case IR_GUARD_CMP:
      CompileGuardCmp(node);
      break;
    case IR_GUARD_NO_OVERFLOW:
      CompileGuardNoOverflow(node);
      break;
    case IR_JUMP:
      CompileJump(node);
      break;
    case IR_SIDE_EXIT:
      CompileSideExit(node);
      break;
    case IR_CALL_RUNTIME:
      CompileCallRuntime(node);
      break;
    case IR_CALL_METHOD_RUNTIME:
      CompileCallMethodRuntime(node, result);
      break;
    case IR_LOAD_GLOBAL:
      CompileLoadGlobal(node, result);
      break;
    case IR_NEW_OBJECT:
      CompileNewObject(node, result);
      break;
    case IR_LOAD_SUBSCRIPT_INT:
      CompileLoadSubscriptInt(node, result);
      break;
    case IR_LOAD_SUBSCRIPT_INTMODE:
      CompileLoadSubscriptIntMode(node, result);
      break;
    case IR_LOAD_SUBSCRIPT_FLOAT:
      CompileLoadSubscriptFloat(node, result);
      break;
    case IR_LOAD_SUBSCRIPT_STRING:
      CompileLoadSubscriptString(node, result);
      break;
    case IR_LOAD_SUBSCRIPT_DICT:
      CompileLoadSubscriptDict(node, result);
      break;
    case IR_STORE_SUBSCRIPT_DICT:
      CompileStoreSubscriptDict(node);
      break;
    case IR_LOAD_ATTR:
      CompileLoadAttr(node, result);
      break;
    case IR_STORE_ATTR:
      CompileStoreAttr(node);
      break;
    default:
      break;
  }
}

void TraceCompilerArm64::CompileLoadConstInt(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  emitter_.EmitMovRegImm64(dst, static_cast<uint64_t>(node.constIntVal));
}

void TraceCompilerArm64::CompileLoadConstFloat(const IrNode &node, IrRef result) {
  Arm64Emitter::DReg dst = AllocDReg(result);
  emitter_.EmitFmovDRegImm(dst, node.constFloatVal);
}

void TraceCompilerArm64::CompileLoadConstVoid(const IrNode &node, IrRef result) {
  // Dead placeholder (popped by PopTop): nothing will ever read a register
  // for it - skip instead of burning a GP register slot per dead void call.
  if (lastUseGp_.find(result.id) == lastUseGp_.end()) {
    return;
  }
  // A void-slot constant (kTagMisc|kSubVoid raw bits) - the placeholder a
  // void method's result pushes. Materialized only when actually consumed.
  Arm64Emitter::Reg dst = AllocGpReg(result);
  uint64_t bits = static_cast<uint64_t>(node.constIntVal);
  uint16_t low16 = static_cast<uint16_t>(bits & 0xFFFF);
  uint16_t high16 = static_cast<uint16_t>(bits >> 48);
  emitter_.EmitMovzRegImm16(dst, high16, 48);
  if (low16 != 0) {
    emitter_.EmitMovkRegImm16(dst, low16, 0);
  }
}

void TraceCompilerArm64::CompileLoadLocal(const IrNode &node, IrRef result) {
  int32_t dataOff = VarDataOffset(node.localIndex);

  if (node.resultType == IR_INT) {
    Arm64Emitter::Reg dst = AllocGpReg(result);
    emitter_.EmitLdrRegRegImm(dst, Arm64Emitter::X19, dataOff);
    // No inline-int tag guard here (unlike x86 CompileLoadLocal): the
    // prologue GUARD_TYPE already exact-matched kTagInt (0xFFFC) for this
    // local at trace entry, and within a trace locals are only written by
    // range-checked int stores or tag-guarded call results - a heap-boxed
    // kTagInt64Box value cannot reach this load. Sign-extend 47-bit payload:
    // shift left 16 (discard tag), arithmetic right 16.
    emitter_.EmitLslRegRegImm(dst, dst, 16);
    emitter_.EmitAsrRegRegImm(dst, dst, 16);
  } else if (node.resultType == IR_PTR) {
    Arm64Emitter::Reg dst = AllocGpReg(result);
    emitter_.EmitLdrRegRegImm(dst, Arm64Emitter::X19, dataOff);
    emitter_.EmitMovRegImm64(Arm64Emitter::X17, lang::vm::Slot::kPtrMask);
    emitter_.EmitAndRegReg(dst, dst, Arm64Emitter::X17);
  } else if (node.resultType == IR_STRING_SLOT) {
    emitter_.EmitLdrRegRegImm(AllocGpReg(result), Arm64Emitter::X19, dataOff);
  } else if (node.resultType == IR_BOOL) {
    Arm64Emitter::Reg dst = AllocGpReg(result);
    // Load raw slot into X16, compare to Bool(true) tag, cset dst
    emitter_.EmitLdrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X19, dataOff);
    // Bool(true).data_ = kTagMisc | (kSubBoolTrue << kSubTagShift) = 0xFFF4000000000000
    // = movz x17, #0xFFF4, lsl #48
    emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFF4, 48);
    emitter_.EmitCmpRegReg(Arm64Emitter::X16, Arm64Emitter::X17);
    emitter_.EmitCsetReg(dst, Arm64Emitter::COND_EQ);
  } else if (node.resultType == IR_FLOAT) {
    Arm64Emitter::DReg dst = AllocDReg(result);
    emitter_.EmitLdrDRegRegImm(dst, Arm64Emitter::X19, dataOff);
  }
}

void TraceCompilerArm64::CompileStoreLocal(const IrNode &node) {
  int32_t dataOff = VarDataOffset(node.localIndex);

  if (node.operandA.type == IR_INT) {
    Arm64Emitter::Reg src = GetGpReg(node.operandA);
    // Int47 range check: sign-extend round trip (lsl 16 / asr 16) must be the
    // identity; otherwise the value is outside the inline Int47 range and the
    // zero-extend packing below would silently truncate it. Side exit so the
    // interpreter re-executes the store with full Slot::Int semantics (heap-
    // boxed representation). X16 is emitter scratch, never an IR reg.
    if (node.exitId != 0) {
      emitter_.EmitMovRegReg(Arm64Emitter::X16, src);
      emitter_.EmitLslRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 16);
      emitter_.EmitAsrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 16);
      emitter_.EmitCmpRegReg(Arm64Emitter::X16, src);
      size_t patchInsn = codeBuf_.size();
      emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
      guardPatches_.push_back({patchInsn, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
      // On overflow the stub commits the boxed store before resuming the
      // interpreter (the exit pc is past the store - see StoreCommitInfo).
      storeCommits_.push_back({node.exitId, static_cast<uint8_t>(src), node.localIndex});
    }
    // Zero-extend low 48 bits, then OR with kTagInt
    emitter_.EmitMovRegReg(Arm64Emitter::X16, src);
    emitter_.EmitLslRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 16);
    emitter_.EmitLsrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 16);
    // kTagInt = 0xFFFC000000000000 = movz x17, #0xFFFC, lsl #48
    emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFFC, 48);
    emitter_.EmitOrrRegReg(Arm64Emitter::X16, Arm64Emitter::X16, Arm64Emitter::X17);
    emitter_.EmitStrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X19, dataOff);
  } else if (node.operandA.type == IR_PTR || node.operandA.type == IR_STRING_SLOT) {
    Arm64Emitter::Reg src = GetGpReg(node.operandA);
    // Borrowed intern-char provenance (this trace's own string subscript):
    // the pointer is a permanent intern-pool member - build the
    // kTagInternedString slot directly, with NO refcount adoption (adopting
    // would treat the borrowed pointer as an owned reference).
    if (node.operandA.id < trace_.nodes.size() && trace_.nodes[node.operandA.id].opcode == IR_LOAD_SUBSCRIPT_STRING) {
      // kTagInternedString = 0xFFFD000000000000 = movz x17, #0xFFFD, lsl #48
      emitter_.EmitMovRegReg(Arm64Emitter::X16, src);
      emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFFD, 48);
      emitter_.EmitOrrRegReg(Arm64Emitter::X16, Arm64Emitter::X16, Arm64Emitter::X17);
      emitter_.EmitStrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X19, dataOff);
      return;
    }
    // Route the store through the runtime helper: the raw bits must arrive in
    // the var owning their implied reference (the var's Slot teardown releases
    // them), so the helper adopts before storing. Same call convention as
    // CompileCallMethodRuntime: spill the live caller-saved pool registers to
    // the frame slots, set up AAPCS64 args, call, restore. X19 (vars base) and
    // X21-X28 are callee-saved and survive; X16/X17 are emitter scratch.
    EmitSaveCallerSavedRegs();
    // raw = ptr | kTagObject (kTagObject = 0xFFF1000000000000 = movz x17,
    // #0xFFF1, lsl #48).
    EmitLoadArgFromRegOrSpill(Arm64Emitter::X6, src);
    if (node.operandA.type == IR_PTR) {
      emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFF1, 48);
      emitter_.EmitOrrRegReg(Arm64Emitter::X6, Arm64Emitter::X6, Arm64Emitter::X17);
    }
    // LangJitStoreSlotRaw(dst = &vars[localIndex].data_, raw)
    emitter_.EmitAddRegRegImm(Arm64Emitter::X0, Arm64Emitter::X19, dataOff);
    emitter_.EmitMovRegReg(Arm64Emitter::X1, Arm64Emitter::X6);
    emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(LangJitStoreSlotRaw));
    emitter_.EmitBlrReg(Arm64Emitter::X9);
    EmitRestoreCallerSavedRegs();
  } else if (node.operandA.type == IR_BOOL) {
    Arm64Emitter::Reg src = GetGpReg(node.operandA);
    // Compute Bool slot: base = 0xFFF0000000000000 (kTagMisc, false)
    //   if src != 0, set bit 46 (kSubBoolTrue = 4 << 44 = bit 46)
    emitter_.EmitCmpRegImm(src, 0);
    emitter_.EmitCsetReg(Arm64Emitter::X16, Arm64Emitter::COND_NE);
    emitter_.EmitLslRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 46);
    emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFF0, 48);
    emitter_.EmitOrrRegReg(Arm64Emitter::X16, Arm64Emitter::X17, Arm64Emitter::X16);
    emitter_.EmitStrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X19, dataOff);
  } else if (node.operandA.type == IR_FLOAT) {
    Arm64Emitter::DReg src = GetDReg(node.operandA);
    emitter_.EmitStrDRegRegImm(src, Arm64Emitter::X19, dataOff);
  } else if (node.operandA.type == IR_VOID) {
    // A consumed void result (x = obj.VoidMethod()): the ref holds the full
    // raw void-slot bits - store them unmodified, matching the interpreter.
    Arm64Emitter::Reg src = GetGpReg(node.operandA);
    emitter_.EmitStrRegRegImm(src, Arm64Emitter::X19, dataOff);
  }
}

void TraceCompilerArm64::CompileAddInt(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  Arm64Emitter::Reg a = GetGpReg(node.operandA);
  Arm64Emitter::Reg b = GetGpReg(node.operandB);
  emitter_.EmitAddRegReg(dst, a, b);
}

void TraceCompilerArm64::CompileSubInt(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  Arm64Emitter::Reg a = GetGpReg(node.operandA);
  Arm64Emitter::Reg b = GetGpReg(node.operandB);
  emitter_.EmitSubRegReg(dst, a, b);
}

void TraceCompilerArm64::CompileMulInt(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  Arm64Emitter::Reg a = GetGpReg(node.operandA);
  Arm64Emitter::Reg b = GetGpReg(node.operandB);
  emitter_.EmitMulRegReg(dst, a, b);
}

void TraceCompilerArm64::CompileModInt(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  Arm64Emitter::Reg a = GetGpReg(node.operandA);
  Arm64Emitter::Reg b = GetGpReg(node.operandB);
  // quot = a / b; result = a - quot * b
  emitter_.EmitSdivRegReg(Arm64Emitter::X16, a, b);
  emitter_.EmitMsubRegReg(dst, Arm64Emitter::X16, b, a);
}

void TraceCompilerArm64::CompileNegInt(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  Arm64Emitter::Reg src = GetGpReg(node.operandA);
  emitter_.EmitNegReg(dst, src);
}

void TraceCompilerArm64::CompileAddFloat(const IrNode &node, IrRef result) {
  Arm64Emitter::DReg dst = AllocDReg(result);
  Arm64Emitter::DReg a = GetDReg(node.operandA);
  Arm64Emitter::DReg b = GetDReg(node.operandB);
  emitter_.EmitFaddDRegDReg(dst, a, b);
}

void TraceCompilerArm64::CompileSubFloat(const IrNode &node, IrRef result) {
  Arm64Emitter::DReg dst = AllocDReg(result);
  Arm64Emitter::DReg a = GetDReg(node.operandA);
  Arm64Emitter::DReg b = GetDReg(node.operandB);
  emitter_.EmitFsubDRegDReg(dst, a, b);
}

void TraceCompilerArm64::CompileMulFloat(const IrNode &node, IrRef result) {
  Arm64Emitter::DReg dst = AllocDReg(result);
  Arm64Emitter::DReg a = GetDReg(node.operandA);
  Arm64Emitter::DReg b = GetDReg(node.operandB);
  emitter_.EmitFmulDRegDReg(dst, a, b);
}

void TraceCompilerArm64::CompileDivFloat(const IrNode &node, IrRef result) {
  Arm64Emitter::DReg dst = AllocDReg(result);
  Arm64Emitter::DReg a = GetDReg(node.operandA);
  Arm64Emitter::DReg b = GetDReg(node.operandB);
  emitter_.EmitFdivDRegDReg(dst, a, b);
}

void TraceCompilerArm64::CompileModFloat(const IrNode &node, IrRef result) {
  Arm64Emitter::DReg dst = AllocDReg(result);
  Arm64Emitter::DReg a = GetDReg(node.operandA);
  Arm64Emitter::DReg b = GetDReg(node.operandB);
  // quot = a / b; trunc = (double)(int64)quot; result = a - trunc * b
  emitter_.EmitFdivDRegDReg(Arm64Emitter::D16, a, b);
  emitter_.EmitFcvtzsRegDReg(Arm64Emitter::X16, Arm64Emitter::D16);
  emitter_.EmitScvtfDRegReg(Arm64Emitter::D17, Arm64Emitter::X16);
  emitter_.EmitFmulDRegDReg(Arm64Emitter::D17, Arm64Emitter::D17, b);
  emitter_.EmitFsubDRegDReg(dst, a, Arm64Emitter::D17);
}

void TraceCompilerArm64::CompileNegFloat(const IrNode &node, IrRef result) {
  Arm64Emitter::DReg dst = AllocDReg(result);
  Arm64Emitter::DReg src = GetDReg(node.operandA);
  emitter_.EmitFnegDRegDReg(dst, src);
}

void TraceCompilerArm64::CompileIntToFloat(const IrNode &node, IrRef result) {
  Arm64Emitter::DReg dst = AllocDReg(result);
  Arm64Emitter::Reg src = GetGpReg(node.operandA);
  emitter_.EmitScvtfDRegReg(dst, src);
}

void TraceCompilerArm64::CompileFloatToInt(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  Arm64Emitter::DReg src = GetDReg(node.operandA);
  emitter_.EmitFcvtzsRegDReg(dst, src);
}

static Arm64Emitter::Condition IntCmpToCond(IrOpcode cmpOp) {
  switch (cmpOp) {
    case IR_CMP_LT_INT:
      return Arm64Emitter::COND_LT;
    case IR_CMP_LE_INT:
      return Arm64Emitter::COND_LE;
    case IR_CMP_EQ_INT:
      return Arm64Emitter::COND_EQ;
    case IR_CMP_NE_INT:
      return Arm64Emitter::COND_NE;
    case IR_CMP_GT_INT:
      return Arm64Emitter::COND_GT;
    case IR_CMP_GE_INT:
      return Arm64Emitter::COND_GE;
    default:
      return Arm64Emitter::COND_EQ;
  }
}

static Arm64Emitter::Condition FloatCmpToCond(IrOpcode cmpOp) {
  switch (cmpOp) {
    case IR_CMP_LT_FLOAT:
      return Arm64Emitter::COND_LT;
    case IR_CMP_LE_FLOAT:
      return Arm64Emitter::COND_LE;
    case IR_CMP_EQ_FLOAT:
      return Arm64Emitter::COND_EQ;
    case IR_CMP_NE_FLOAT:
      return Arm64Emitter::COND_NE;
    case IR_CMP_GT_FLOAT:
      return Arm64Emitter::COND_GT;
    case IR_CMP_GE_FLOAT:
      return Arm64Emitter::COND_GE;
    default:
      return Arm64Emitter::COND_EQ;
  }
}

void TraceCompilerArm64::CompileCmpInt(IrOpcode cmpOp, const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  Arm64Emitter::Reg a = GetGpReg(node.operandA);
  Arm64Emitter::Reg b = GetGpReg(node.operandB);
  emitter_.EmitCmpRegReg(a, b);
  emitter_.EmitCsetReg(dst, IntCmpToCond(cmpOp));
}

void TraceCompilerArm64::CompileCmpFloat(IrOpcode cmpOp, const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  Arm64Emitter::DReg a = GetDReg(node.operandA);
  Arm64Emitter::DReg b = GetDReg(node.operandB);
  emitter_.EmitFcmpDRegDReg(a, b);
  emitter_.EmitCsetReg(dst, FloatCmpToCond(cmpOp));
}

// Inverted conditions for guard branches: guard fails when condition is NOT met.
// LT->GE, LE->GT, EQ->NE, NE->EQ, GT->LE, GE->LT
static Arm64Emitter::Condition InvertCond(Arm64Emitter::Condition c) {
  switch (c) {
    case Arm64Emitter::COND_EQ:
      return Arm64Emitter::COND_NE;
    case Arm64Emitter::COND_NE:
      return Arm64Emitter::COND_EQ;
    case Arm64Emitter::COND_LT:
      return Arm64Emitter::COND_GE;
    case Arm64Emitter::COND_LE:
      return Arm64Emitter::COND_GT;
    case Arm64Emitter::COND_GT:
      return Arm64Emitter::COND_LE;
    case Arm64Emitter::COND_GE:
      return Arm64Emitter::COND_LT;
    default:
      return c;
  }
}

void TraceCompilerArm64::CompileGuardCmp(const IrNode &node) {
  IrOpcode cmpOp = static_cast<IrOpcode>(node.guardId);

  if (node.operandA.type == IR_INT || node.operandA.type == IR_BOOL || node.operandA.type == IR_PTR ||
      node.operandA.type == IR_STRING_SLOT) {
    // IR_STRING_SLOT guards compare the full slot bits: the plain-local
    // string equality specialization loads them and guards the tag first.
    Arm64Emitter::Reg a = GetGpReg(node.operandA);
    Arm64Emitter::Reg b = GetGpReg(node.operandB);
    emitter_.EmitCmpRegReg(a, b);
  } else if (node.operandA.type == IR_FLOAT) {
    Arm64Emitter::DReg a = GetDReg(node.operandA);
    Arm64Emitter::DReg b = GetDReg(node.operandB);
    emitter_.EmitFcmpDRegDReg(a, b);
  }

  // Float guard conditions must map through the fcmp flag semantics
  // (unordered handling aside, the flag layout matches); routing them
  // through IntCmpToCond fell into its default EQ and every float guard
  // compiled as "exit when not equal" - the first float GUARD_CMP ever
  // executed exposed it (observed: a float loop condition exited the trace
  // on the first entry regardless of the comparison outcome).
  bool isFloatCmp = cmpOp >= IR_CMP_LT_FLOAT && cmpOp <= IR_CMP_GE_FLOAT;
  Arm64Emitter::Condition invCond = InvertCond(isFloatCmp ? FloatCmpToCond(cmpOp) : IntCmpToCond(cmpOp));
  size_t patchInsn = codeBuf_.size();
  emitter_.EmitBcond(invCond, 0);
  guardPatches_.push_back({patchInsn, node.exitId});

  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }
}

void TraceCompilerArm64::CompileGuardNoOverflow(const IrNode &node) {
  // Overflow flag (V) set if the last flag-setting op overflowed.
  // ARM64 add/sub do NOT set flags; only adds/subs do. Since CompileAddInt
  // uses `add` (not `adds`), V may be stale. IR_GUARD_NO_OVERFLOW is not
  // currently emitted by the recorder, so this is conservative.
  size_t patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_VS, 0);
  guardPatches_.push_back({patchInsn, node.exitId});

  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }
}

void TraceCompilerArm64::EmitIntTagGuard(Arm64Emitter::Reg rawReg, uint32_t exitId) {
  // rawReg holds a full raw Slot data_ value. Its top 16 bits must be the
  // inline-int tag (kTagInt = 0xFFFC). A heap-boxed int64 (kTagInt64Box =
  // 0x7FFC) or any other representation must deopt so the interpreter
  // executes with full Slot semantics.
  // X17 scratch: never allocated to IR refs, so rawReg != X17. EmitCmpRegImm
  // may clobber X16 when materializing the immediate - fine, X16 is emitter
  // scratch and dead here.
  emitter_.EmitMovRegReg(Arm64Emitter::X17, rawReg);
  emitter_.EmitLsrRegRegImm(Arm64Emitter::X17, Arm64Emitter::X17, 48);
  emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0xFFFC);
  size_t patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
  guardPatches_.push_back({patchInsn, exitId});
  if (exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(exitId + 1, 0);
  }
}

void TraceCompilerArm64::CompileJump(const IrNode &node) {
  (void)node;
  // Unconditional branch back to loop head; patched later.
  loopBackPatchOffset_ = codeBuf_.size();
  emitter_.EmitB(0);
}
void TraceCompilerArm64::CompileSideExit(const IrNode &node) {
  size_t exitId = node.exitId;
  if (exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(exitId + 1, 0);
  }
  sideExitOffsets_[exitId] = emitter_.CurrentOffset();
}

void TraceCompilerArm64::CompileCallRuntime(const IrNode &node) {
  // IR_CALL_RUNTIME is not currently emitted by the recorder.
  // Implemented for completeness: call function at node.runtimeFuncId with
  // args (constIntVal, srcCodeIndex, srcPc). The function pointer is not
  // available in the IR; this is a no-op fallback.
  (void)node;
}

void TraceCompilerArm64::CompileCallMethodRuntime(const IrNode &node, IrRef result) {
  EmitSaveCallerSavedRegs();

  // JitCallMethodRuntime(objPtr, methodNameId, argCount, argValuesPtr, status,
  // resumePc)
  // AAPCS64: X0=objPtr, X1=methodNameId, X2=argCount, X3=argValuesPtr, X4=status,
  // X5=resumePc (the call's post-call pc: the park path points the traced
  // frame there so the interpreter continues after the call instead of
  // replaying the committed loop-head window).
  //
  // methodNameId = node.constIntVal (intern id), argCount = node.localIndex.
  // After EmitSaveCallerSavedRegs the live caller-saved values (X0-X15, X18,
  // D0-D7) are spilled into the frame, so X5-X7 / X16-X17 are free scratch.
  Arm64Emitter::Reg objReg = GetGpReg(node.operandA);
  // The receiver ref can be a fallback call's raw result (IR_VOID slot bits
  // with the kTagObject tag still on): a chained call like a.Make().Use()
  // feeds this register straight into JitCallMethodRuntime, which
  // dereferences it as Object* - strip the tag at the load.
  EmitLoadObjectArgFromRegOrSpill(Arm64Emitter::X0, objReg);
  emitter_.EmitMovRegImm64(Arm64Emitter::X1, static_cast<uint64_t>(node.constIntVal));
  emitter_.EmitMovRegImm32(Arm64Emitter::X2, node.localIndex);

  // Spill each argument into the argv buffer at [SP, #kArgsBufBase + i*8] as a
  // raw NaN-boxed Slot data_ value.
  for (size_t i = 0; i < node.argRefs.size(); ++i) {
    const IrRef &arg = node.argRefs[i];
    int64_t off = kArgsBufBase + static_cast<int64_t>(i) * 8;
    if (arg.type == IR_FLOAT) {
      Arm64Emitter::DReg srcD = GetDReg(arg);
      if (IsCallerSavedD(srcD)) {
        emitter_.EmitLdrDRegRegImm(Arm64Emitter::D0, Arm64Emitter::SP, DSpillOff(srcD));
      } else {
        emitter_.EmitFmovDRegDReg(Arm64Emitter::D0, srcD);
      }
      emitter_.EmitStrDRegRegImm(Arm64Emitter::D0, Arm64Emitter::SP, off);
    } else {
      Arm64Emitter::Reg src = GetGpReg(arg);
      EmitLoadArgFromRegOrSpill(Arm64Emitter::X6, src);
      if (arg.type == IR_INT) {
        // Int47 range check (same round-trip trick as CompileStoreLocal): an
        // argument outside the inline Int47 range would be silently truncated
        // by the lsl/lsr packing below. Side exit so the interpreter re-runs
        // the call with full Slot::Int semantics (heap-boxed representation).
        emitter_.EmitMovRegReg(Arm64Emitter::X16, Arm64Emitter::X6);
        emitter_.EmitLslRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 16);
        emitter_.EmitAsrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 16);
        emitter_.EmitCmpRegReg(Arm64Emitter::X16, Arm64Emitter::X6);
        size_t rangePatchInsn = codeBuf_.size();
        emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
        guardPatches_.push_back({rangePatchInsn, node.exitId});
        if (node.exitId >= sideExitOffsets_.size()) {
          sideExitOffsets_.resize(node.exitId + 1, 0);
        }
        // data_ = (int & kPtrMask) | kTagInt
        emitter_.EmitLslRegRegImm(Arm64Emitter::X6, Arm64Emitter::X6, 16);
        emitter_.EmitLsrRegRegImm(Arm64Emitter::X6, Arm64Emitter::X6, 16);
        emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFFC, 48);
        emitter_.EmitOrrRegReg(Arm64Emitter::X6, Arm64Emitter::X6, Arm64Emitter::X17);
        emitter_.EmitStrRegRegImm(Arm64Emitter::X6, Arm64Emitter::SP, off);
      } else if (arg.type == IR_STRING_SLOT) {
        emitter_.EmitStrRegRegImm(Arm64Emitter::X6, Arm64Emitter::SP, off);
      } else if (arg.type == IR_PTR) {
        emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFF1, 48);
        emitter_.EmitOrrRegReg(Arm64Emitter::X6, Arm64Emitter::X6, Arm64Emitter::X17);
        emitter_.EmitStrRegRegImm(Arm64Emitter::X6, Arm64Emitter::SP, off);
      } else {  // IR_BOOL: kTagMisc | (3 + (val != 0)) << 44. The (3<<44) base
                // must be ADDED, not ORed (bit 44 is already set in 3<<44).
        emitter_.EmitCmpRegImm(Arm64Emitter::X6, 0);
        emitter_.EmitCsetReg(Arm64Emitter::X7, Arm64Emitter::COND_NE);
        emitter_.EmitLslRegRegImm(Arm64Emitter::X7, Arm64Emitter::X7, 44);
        emitter_.EmitMovzRegImm16(Arm64Emitter::X16, 0xFFF3, 48);
        emitter_.EmitAddRegReg(Arm64Emitter::X16, Arm64Emitter::X16, Arm64Emitter::X7);
        emitter_.EmitStrRegRegImm(Arm64Emitter::X16, Arm64Emitter::SP, off);
      }
    }
  }

  emitter_.EmitAddRegRegImm(Arm64Emitter::X3, Arm64Emitter::SP, kArgsBufBase);        // argValuesPtr
  emitter_.EmitAddRegRegImm(Arm64Emitter::X4, Arm64Emitter::SP, kStatusOff);          // status
  emitter_.EmitMovRegImm64(Arm64Emitter::X5, static_cast<uint64_t>(node.srcPc + 1));  // resumePc
  emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitCallMethodRuntime));
  emitter_.EmitBlrReg(Arm64Emitter::X9);

  // Stage result (raw slot data in X0) to stack slot
  emitter_.EmitStrRegRegImm(Arm64Emitter::X0, Arm64Emitter::SP, kResultOff);

  // Check runtime status; three-way: 0 = ok, 2 = the callee parked (exit
  // via the park stub - the parked continuation lives inside the callee
  // frames), 3 = the callee raised (exit via the exception stub, which
  // re-raises the stashed exception), anything else = guard exit.
  // Live caller-saved regs are still spilled in the frame (EmitRestoreCallerSavedRegs
  // has not run yet), so the side-exit stub can tear the frame down directly.
  // LDR W16 (32-bit) zero-extends to X16, avoiding stale high 32 bits from
  // uninitialized stack garbage that would make CMP X16,#0 spuriously NE.
  emitter_.EmitLdrWRegRegImm(Arm64Emitter::X16, Arm64Emitter::SP, kStatusOff);
  // X1 = this call's resume pc (the instruction after the call): the park
  // stub ignores it, the exception stub hands it to HandleJitSideExit so the
  // interpreter continues past the call. X1's live value sits in its spill
  // slot until EmitRestoreCallerSavedRegs - an exit branch never returns.
  emitter_.EmitMovzRegImm16(Arm64Emitter::X17, static_cast<uint16_t>(node.srcPc + 1), 0);
  emitter_.EmitMovRegReg(Arm64Emitter::X1, Arm64Emitter::X17);
  emitter_.EmitCmpRegImm(Arm64Emitter::X16, jit::kJitParkStatus);
  size_t parkPatchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
  parkPatches_.push_back(parkPatchInsn);
  emitter_.EmitCmpRegImm(Arm64Emitter::X16, jit::kJitExceptionStatus);
  size_t excPatchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
  exceptionPatches_.push_back(excPatchInsn);
  emitter_.EmitCmpRegImm(Arm64Emitter::X16, 0);
  size_t patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }

  EmitRestoreCallerSavedRegs();

  // Load result from stack slot - but only when the result ref is actually
  // consumed. A dead result (the common shape: a void or ignored return
  // popped by PopTop for stack balance) must NOT be materialized with the
  // inline-int tag guard: a void callee returns a kTagMisc slot, the guard
  // always fails, and the trace would deopt after its very first iteration
  // (evicted, loop degrades to the interpreter, and the deopt resume at the
  // loop head re-executes the recording iteration's body). When the result
  // IS consumed, the guard is correct: a consumed result must be an inline
  // int for the traced IR to be valid.
  if (lastUseGp_.find(result.id) != lastUseGp_.end() || lastUseDReg_.find(result.id) != lastUseDReg_.end()) {
    Arm64Emitter::Reg resultReg = AllocGpReg(result);
    emitter_.EmitLdrRegRegImm(resultReg, Arm64Emitter::SP, kResultOff);
    if (result.type == IR_INT) {
      // Heap-boxed int64 must deopt: the sign-extend decode below would
      // silently corrupt a kTagInt64Box value.
      EmitIntTagGuard(resultReg, node.exitId);
      emitter_.EmitLslRegRegImm(resultReg, resultReg, 16);
      emitter_.EmitAsrRegRegImm(resultReg, resultReg, 16);
    }
    // IR_VOID results (the recorder's only call-result type) intentionally
    // keep the raw slot bits in the register: the store path writes them
    // verbatim and object consumers strip the tag at their own load sites
    // (EmitLoadObjectArgFromRegOrSpill).
  }
}

void TraceCompilerArm64::CompileLoadGlobal(const IrNode &node, IrRef result) {
  EmitSaveCallerSavedRegs();

  // JitLoadGlobal(symIdx, status)
  // X0 = symIdx (node.constIntVal), X1 = status ptr
  emitter_.EmitMovRegImm64(Arm64Emitter::X0, static_cast<uint64_t>(node.constIntVal));
  emitter_.EmitAddRegRegImm(Arm64Emitter::X1, Arm64Emitter::SP, kStatusOff);
  emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitLoadGlobal));
  emitter_.EmitBlrReg(Arm64Emitter::X9);

  // Stage result (raw slot data in X0) to stack slot
  emitter_.EmitStrRegRegImm(Arm64Emitter::X0, Arm64Emitter::SP, kResultOff);

  EmitRestoreCallerSavedRegs();

  if (result.type == IR_FLOAT) {
    // Raw-slot double bits must actually be a double: top16 >= 0xFFF0 is a
    // NaN-boxed non-float and top16 == 0x7FFC is the heap-boxed int64
    // encoding - either read as raw double bits returns garbage. Deopt.
    emitter_.EmitLdrRegRegImm(Arm64Emitter::X17, Arm64Emitter::SP, kResultOff);
    emitter_.EmitLsrRegRegImm(Arm64Emitter::X17, Arm64Emitter::X17, 48);
    emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0xFFF0);
    size_t patchInsn2 = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_CS, 0);
    guardPatches_.push_back({patchInsn2, node.exitId});
    emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0x7FFC);
    patchInsn2 = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
    guardPatches_.push_back({patchInsn2, node.exitId});
    Arm64Emitter::DReg resultReg = AllocDReg(result);
    emitter_.EmitLdrDRegRegImm(resultReg, Arm64Emitter::SP, kResultOff);
    return;
  }

  Arm64Emitter::Reg resultReg = AllocGpReg(result);
  emitter_.EmitLdrRegRegImm(resultReg, Arm64Emitter::SP, kResultOff);
  if (result.type == IR_INT) {
    // Heap-boxed int64 must deopt: the sign-extend decode below would
    // silently corrupt a kTagInt64Box value.
    EmitIntTagGuard(resultReg, node.exitId);
    emitter_.EmitLslRegRegImm(resultReg, resultReg, 16);
    emitter_.EmitAsrRegRegImm(resultReg, resultReg, 16);
  } else if (result.type == IR_PTR) {
    if (node.expectedSlotType == JitSlotObject) {
      // Object global: guard the kTagObject encoding (0xFFF1) BEFORE masking.
      // A global rebound to a string/int/bool must deopt - the masked bits of
      // a string slot reconstruct a pointer the attr helpers would
      // dereference as an Object*.
      emitter_.EmitMovRegImm64(Arm64Emitter::X17, static_cast<uint64_t>(0xFFF1ULL << 48));
      emitter_.EmitAndRegReg(Arm64Emitter::X17, resultReg, Arm64Emitter::X17);
      emitter_.EmitCmpRegImm(Arm64Emitter::X17, static_cast<uint64_t>(0xFFF1ULL << 48));
      size_t objPatchInsn = codeBuf_.size();
      emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
      guardPatches_.push_back({objPatchInsn, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
    }
    if (node.expectedSlotType == JitSlotClass) {
      // Class global: guard the kTagClass encoding BEFORE masking. A global
      // rebound to a non-class value must deopt - the masked pointer of an
      // int slot re-tagged as kTagClass would reconstruct a garbage callable
      // the runtime's own tag check can no longer reject.
      emitter_.EmitMovRegImm64(Arm64Emitter::X17, static_cast<uint64_t>(0xFFF5ULL << 48));
      emitter_.EmitAndRegReg(Arm64Emitter::X17, resultReg, Arm64Emitter::X17);
      emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0);
      size_t classPatchInsn = codeBuf_.size();
      emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
      guardPatches_.push_back({classPatchInsn, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
    }
    emitter_.EmitMovRegImm64(Arm64Emitter::X17, lang::vm::Slot::kPtrMask);
    emitter_.EmitAndRegReg(resultReg, resultReg, Arm64Emitter::X17);
  } else if (result.type == IR_BOOL) {
    // Bool global: the slot must hold one of the two bool encodings exactly.
    // Anything else (an unset global's invalid slot, a rebound int/object)
    // must deopt - the interpreter re-runs the load with NameError or
    // truthiness semantics instead of collapsing every foreign encoding to
    // false. X17 is emitter scratch.
    emitter_.EmitMovRegImm64(
      Arm64Emitter::X17,
      (static_cast<uint64_t>(lang::vm::Slot::kSubBoolTrue) << lang::vm::Slot::kSubTagShift) | lang::vm::Slot::kTagMisc);
    emitter_.EmitCmpRegReg(resultReg, Arm64Emitter::X17);
    size_t truePatchInsn = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);  // matched -> normalize
    emitter_.EmitMovRegImm64(Arm64Emitter::X17,
                             (static_cast<uint64_t>(lang::vm::Slot::kSubBoolFalse) << lang::vm::Slot::kSubTagShift) |
                               lang::vm::Slot::kTagMisc);
    emitter_.EmitCmpRegReg(resultReg, Arm64Emitter::X17);
    size_t exitPatchInsn = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);  // matched -> normalize
    size_t exitInsn = codeBuf_.size();
    emitter_.EmitB(0);  // -> side exit (patched via guardPatches_)
    emitter_.PatchBcondOffset(truePatchInsn, static_cast<int32_t>(exitInsn));
    emitter_.PatchBcondOffset(exitPatchInsn, static_cast<int32_t>(exitInsn));
    guardPatches_.push_back({exitInsn, node.exitId});
    if (node.exitId >= sideExitOffsets_.size()) {
      sideExitOffsets_.resize(node.exitId + 1, 0);
    }
    // Normalize to 0/1 for the IR_BOOL consumers.
    emitter_.EmitMovRegImm64(
      Arm64Emitter::X17,
      (static_cast<uint64_t>(lang::vm::Slot::kSubBoolTrue) << lang::vm::Slot::kSubTagShift) | lang::vm::Slot::kTagMisc);
    emitter_.EmitCmpRegReg(resultReg, Arm64Emitter::X17);
    emitter_.EmitCsetReg(resultReg, Arm64Emitter::COND_EQ);
  }
}

void TraceCompilerArm64::CompileNewObject(const IrNode &node, IrRef result) {
  EmitSaveCallerSavedRegs();

  // JitNewObject(classSlotData, argCount, argValuesPtr, status)
  // X0 = classSlotData (from operandA reg), X1 = argCount (node.constIntVal),
  // X2 = argValuesPtr (argv buffer; 0 when the construction has no
  // initializers), X3 = status ptr.
  Arm64Emitter::Reg classReg = GetGpReg(node.operandA);
  EmitLoadArgFromRegOrSpill(Arm64Emitter::X0, classReg);
  // The class reference is a masked CallableExt pointer (IR_PTR producers
  // strip the NaN-box tag) - re-attach kTagClass so JitNewObject's tag
  // validation accepts the raw slot. OR is idempotent when the value still
  // carries the tag.
  emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFF5, 48);
  emitter_.EmitOrrRegReg(Arm64Emitter::X0, Arm64Emitter::X0, Arm64Emitter::X17);
  emitter_.EmitMovRegImm32(Arm64Emitter::X1, static_cast<uint32_t>(node.constIntVal));

  // Spill each initializer into the argv buffer at [SP, #kArgsBufBase + i*8]
  // as a raw NaN-boxed Slot data_ value (same shape as CompileCallMethodRuntime:
  // the helper adopts its own reference per bound var).
  for (size_t i = 0; i < node.argRefs.size(); ++i) {
    const IrRef &arg = node.argRefs[i];
    int64_t off = kArgsBufBase + static_cast<int64_t>(i) * 8;
    if (arg.type == IR_FLOAT) {
      Arm64Emitter::DReg srcD = GetDReg(arg);
      if (IsCallerSavedD(srcD)) {
        emitter_.EmitLdrDRegRegImm(Arm64Emitter::D0, Arm64Emitter::SP, DSpillOff(srcD));
      } else {
        emitter_.EmitFmovDRegDReg(Arm64Emitter::D0, srcD);
      }
      emitter_.EmitStrDRegRegImm(Arm64Emitter::D0, Arm64Emitter::SP, off);
    } else {
      Arm64Emitter::Reg src = GetGpReg(arg);
      EmitLoadArgFromRegOrSpill(Arm64Emitter::X6, src);
      if (arg.type == IR_INT) {
        // Int47 range check (same convention as CompileCallMethodRuntime): an
        // initializer outside the inline Int47 range would be silently
        // truncated by the packing below - side exit so the interpreter
        // constructs with full Slot::Int semantics (heap-boxed).
        emitter_.EmitMovRegReg(Arm64Emitter::X16, Arm64Emitter::X6);
        emitter_.EmitLslRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 16);
        emitter_.EmitAsrRegRegImm(Arm64Emitter::X16, Arm64Emitter::X16, 16);
        emitter_.EmitCmpRegReg(Arm64Emitter::X16, Arm64Emitter::X6);
        size_t rangePatchInsn = codeBuf_.size();
        emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
        guardPatches_.push_back({rangePatchInsn, node.exitId});
        if (node.exitId >= sideExitOffsets_.size()) {
          sideExitOffsets_.resize(node.exitId + 1, 0);
        }
        emitter_.EmitLslRegRegImm(Arm64Emitter::X6, Arm64Emitter::X6, 16);
        emitter_.EmitLsrRegRegImm(Arm64Emitter::X6, Arm64Emitter::X6, 16);
        emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFFC, 48);
        emitter_.EmitOrrRegReg(Arm64Emitter::X6, Arm64Emitter::X6, Arm64Emitter::X17);
        emitter_.EmitStrRegRegImm(Arm64Emitter::X6, Arm64Emitter::SP, off);
      } else if (arg.type == IR_STRING_SLOT) {
        emitter_.EmitStrRegRegImm(Arm64Emitter::X6, Arm64Emitter::SP, off);
      } else if (arg.type == IR_PTR) {
        emitter_.EmitMovzRegImm16(Arm64Emitter::X17, 0xFFF1, 48);
        emitter_.EmitOrrRegReg(Arm64Emitter::X6, Arm64Emitter::X6, Arm64Emitter::X17);
        emitter_.EmitStrRegRegImm(Arm64Emitter::X6, Arm64Emitter::SP, off);
      } else {  // IR_BOOL
        emitter_.EmitCmpRegImm(Arm64Emitter::X6, 0);
        emitter_.EmitCsetReg(Arm64Emitter::X7, Arm64Emitter::COND_NE);
        emitter_.EmitLslRegRegImm(Arm64Emitter::X7, Arm64Emitter::X7, 44);
        emitter_.EmitMovzRegImm16(Arm64Emitter::X16, 0xFFF3, 48);
        emitter_.EmitAddRegReg(Arm64Emitter::X16, Arm64Emitter::X16, Arm64Emitter::X7);
        emitter_.EmitStrRegRegImm(Arm64Emitter::X16, Arm64Emitter::SP, off);
      }
    }
  }

  if (node.argRefs.empty()) {
    emitter_.EmitMovRegImm64(Arm64Emitter::X2, 0);
  } else {
    emitter_.EmitAddRegRegImm(Arm64Emitter::X2, Arm64Emitter::SP, kArgsBufBase);
  }
  emitter_.EmitAddRegRegImm(Arm64Emitter::X3, Arm64Emitter::SP, kStatusOff);
  emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitNewObject));
  emitter_.EmitBlrReg(Arm64Emitter::X9);

  emitter_.EmitStrRegRegImm(Arm64Emitter::X0, Arm64Emitter::SP, kResultOff);

  // Status check (the old shape never checked - a failed construction returned
  // a null pointer that the compiled code would store as the object): side
  // exit to the interpreter on failure, same convention as the method call.
  emitter_.EmitLdrWRegRegImm(Arm64Emitter::X16, Arm64Emitter::SP, kStatusOff);
  emitter_.EmitCmpRegImm(Arm64Emitter::X16, 0);
  size_t patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }

  EmitRestoreCallerSavedRegs();

  Arm64Emitter::Reg resultReg = AllocGpReg(result);
  emitter_.EmitLdrRegRegImm(resultReg, Arm64Emitter::SP, kResultOff);
  // JitNewObject returns the RAW constructed-object slot bits (kTagObject |
  // pointer). Every IR_PTR producer hands consumers a masked pointer - mask
  // here too, or a downstream attr/store helper dereferences the tag bits.
  emitter_.EmitMovRegImm64(Arm64Emitter::X17, lang::vm::Slot::kPtrMask);
  emitter_.EmitAndRegReg(resultReg, resultReg, Arm64Emitter::X17);
  // Dead result (nothing consumes the constructed object in this trace):
  // the construction pin would leak one reference per iteration - release
  // it right here. Consumed results are released at their last-use node.
  if (lastUseGp_.find(result.id) == lastUseGp_.end() && lastUseDReg_.find(result.id) == lastUseDReg_.end()) {
    EmitReleaseObjectRef(resultReg);
  }
}

void TraceCompilerArm64::CompileLoadSubscriptInt(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg entityReg = GetGpReg(node.operandA);
  Arm64Emitter::Reg indexReg = GetGpReg(node.operandB);
  Arm64Emitter::Reg resultReg = AllocGpReg(result);

  const auto &offs = GetJitObjectOffsets();

  // Load obj->listData
  emitter_.EmitLdrRegRegImm(entityReg, entityReg, static_cast<int32_t>(offs.listDataOff));
  // Guard: listData != null -> side exit if null (cbz)
  emitter_.EmitCmpRegImm(entityReg, 0);
  size_t patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }

  // Load the vector's end pointer and then elements.data() (both read
  // listData, which the second load overwrites).
  emitter_.EmitLdrRegRegImm(Arm64Emitter::X17, entityReg, static_cast<int32_t>(offs.elementsSizeOff));
  emitter_.EmitLdrRegRegImm(entityReg, entityReg, static_cast<int32_t>(offs.elementsDataOff));

  // Compute address: elements + index * sizeof(Slot) + slotDataOff
  // X16 = index * 8 (Slot size)
  emitter_.EmitMovRegImm32(Arm64Emitter::X16, kSlotSize);
  emitter_.EmitMulRegReg(Arm64Emitter::X16, Arm64Emitter::X16, indexReg);
  emitter_.EmitAddRegReg(resultReg, Arm64Emitter::X16, entityReg);
  // Bounds guard: the recorded index was in range, but the list may have
  // shrunk (or been reassigned to a shorter list) between record time and
  // any later replay - an element address at or past the vector's end
  // pointer must side-exit instead of reading out of bounds. The unsigned
  // compare (COND_CS) also catches wrapped negative offsets.
  emitter_.EmitCmpRegReg(resultReg, Arm64Emitter::X17);
  patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_CS, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  // Lower bound: a replay-time negative index wraps below the vector's
  // begin pointer; the interpreter's negative-index semantics run there.
  emitter_.EmitCmpRegReg(resultReg, entityReg);
  patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_CC, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  emitter_.EmitAddRegRegImm(resultReg, resultReg, static_cast<int32_t>(offs.slotDataOff));

  // Load the NaN-boxed slot data and decode int (sign-extend 47-bit)
  emitter_.EmitLdrRegRegImm(resultReg, resultReg, 0);
  // Heap-boxed int64 (kTagInt64Box) can be stored in a list even though the
  // trace recorded an inline int - deopt in that case.
  EmitIntTagGuard(resultReg, node.exitId);
  emitter_.EmitLslRegRegImm(resultReg, resultReg, 16);
  emitter_.EmitAsrRegRegImm(resultReg, resultReg, 16);
}

// Pure-int list subscript: reads List::intElements directly. Mirrors
// CompileLoadSubscriptInt with three differences: an intMode-byte guard
// (a flush since recording moved the elements into the generic vector and
// the interpreter re-runs the load there), a smaller element stride (raw
// int64 instead of the NaN-boxed Slot) and no tag decode (intElements hold
// unboxed values). The operand registers are only ever read; X16/X17 are
// emitter scratch, never IR registers.
void TraceCompilerArm64::CompileLoadSubscriptIntMode(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg entityReg = GetGpReg(node.operandA);
  Arm64Emitter::Reg indexReg = GetGpReg(node.operandB);
  Arm64Emitter::Reg resultReg = AllocGpReg(result);

  const auto &offs = GetJitObjectOffsets();

  // Load obj->listData
  emitter_.EmitLdrRegRegImm(entityReg, entityReg, static_cast<int32_t>(offs.listDataOff));
  // Guard: listData != null -> side exit if null (cbz)
  emitter_.EmitCmpRegImm(entityReg, 0);
  size_t patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }
  // Guard: intMode still true. The 4-byte load stays inside the object:
  // the bool is the last List member followed by struct padding.
  emitter_.EmitLdrWRegRegImm(Arm64Emitter::X16, entityReg, static_cast<int32_t>(offs.intModeOff));
  emitter_.EmitCmpRegImm(Arm64Emitter::X16, 1);
  patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
  guardPatches_.push_back({patchInsn, node.exitId});

  // Load the int vector's end pointer and then data() (both read listData,
  // which the second load overwrites).
  emitter_.EmitLdrRegRegImm(Arm64Emitter::X17, entityReg, static_cast<int32_t>(offs.intElementsSizeOff));
  emitter_.EmitLdrRegRegImm(entityReg, entityReg, static_cast<int32_t>(offs.intElementsDataOff));

  // Compute address: data() + index * sizeof(int64_t)
  emitter_.EmitMovRegImm32(Arm64Emitter::X16, 8);
  emitter_.EmitMulRegReg(Arm64Emitter::X16, Arm64Emitter::X16, indexReg);
  emitter_.EmitAddRegReg(resultReg, Arm64Emitter::X16, entityReg);
  // Bounds guard: the recorded index was in range, but the list may have
  // shrunk (or been reassigned to a shorter list) between record time and
  // any later replay - an element address at or past the vector's end
  // pointer must side-exit instead of reading out of bounds. The unsigned
  // compare (COND_CS) also catches wrapped negative offsets.
  emitter_.EmitCmpRegReg(resultReg, Arm64Emitter::X17);
  patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_CS, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  // Lower bound: a replay-time negative index wraps below the vector's
  // begin pointer; the interpreter's negative-index semantics run there.
  // entityReg holds the vector's begin pointer here.
  emitter_.EmitCmpRegReg(resultReg, entityReg);
  patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_CC, 0);
  guardPatches_.push_back({patchInsn, node.exitId});

  // Raw int64 load: no NaN-box tag decode.
  emitter_.EmitLdrRegRegImm(resultReg, resultReg, 0);
}

void TraceCompilerArm64::CompileLoadSubscriptFloat(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg entityReg = GetGpReg(node.operandA);
  Arm64Emitter::Reg indexReg = GetGpReg(node.operandB);
  Arm64Emitter::DReg resultDReg = AllocDReg(result);

  const auto &offs = GetJitObjectOffsets();

  emitter_.EmitLdrRegRegImm(entityReg, entityReg, static_cast<int32_t>(offs.listDataOff));
  emitter_.EmitCmpRegImm(entityReg, 0);
  size_t patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }

  // Load the vector's end pointer and then elements.data() (both read
  // listData, which the second load overwrites).
  emitter_.EmitLdrRegRegImm(Arm64Emitter::X17, entityReg, static_cast<int32_t>(offs.elementsSizeOff));
  emitter_.EmitLdrRegRegImm(entityReg, entityReg, static_cast<int32_t>(offs.elementsDataOff));

  // Compute the element address. The address lives in indexReg: the index's
  // last use is the mul below, so its register is dead from there on, and
  // the element type guard's immediate compares (EmitCmpRegImm uses X16 as
  // its scratch) must not be able to destroy the address the final load
  // reads through. The historical float-load deopt SEGV was exactly that
  // clobber: the guard compare overwrote X16 (the address) and the load then
  // dereferenced the immediate instead of the element.
  emitter_.EmitMovRegImm32(Arm64Emitter::X16, kSlotSize);
  emitter_.EmitMulRegReg(Arm64Emitter::X16, Arm64Emitter::X16, indexReg);
  emitter_.EmitAddRegReg(indexReg, Arm64Emitter::X16, entityReg);
  // Bounds guard (see CompileLoadSubscriptInt): the element address at or
  // past the vector's end pointer side-exits; the unsigned compare also
  // catches wrapped negative offsets. The exit fires with only emitter
  // scratch live (no stack fixup needed, same as the type guards below).
  emitter_.EmitCmpRegReg(indexReg, Arm64Emitter::X17);
  patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_CS, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  // Lower bound: see CompileLoadSubscriptInt. entityReg still holds the
  // vector's begin pointer here.
  emitter_.EmitCmpRegReg(indexReg, entityReg);
  patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_CC, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  emitter_.EmitAddRegRegImm(indexReg, indexReg, static_cast<int32_t>(offs.slotDataOff));

  // Element type guard: the raw 64-bit slot must actually be a double.
  // top16 >= 0xFFF0 means a NaN-boxed non-float; top16 == 0x7FFC is the
  // heap-boxed int64 encoding - reading either as raw double bits returns
  // garbage. Deopt to the interpreter instead. Only X16/X17 touch here
  // (emitter scratch, never IR regs).
  emitter_.EmitLdrRegRegImm(Arm64Emitter::X17, indexReg, 0);
  emitter_.EmitLsrRegRegImm(Arm64Emitter::X17, Arm64Emitter::X17, 48);
  emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0xFFF0);
  patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_CS, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0x7FFC);
  patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
  guardPatches_.push_back({patchInsn, node.exitId});

  // Load float (raw double bits) from slot
  emitter_.EmitLdrDRegRegImm(resultDReg, indexReg, 0);
}

// String ASCII subscript via the runtime helper: the helper re-validates the
// ASCII shape and bounds and returns the borrowed intern-pool char pointer
// (null on any mismatch -> side exit, interpreter re-runs with full
// semantics). The result is a BARE GcString pointer - stores of this ref
// build a kTagInternedString slot without refcount adoption (see
// CompileStoreLocal's borrow branch).
void TraceCompilerArm64::CompileLoadSubscriptString(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg entityReg = GetGpReg(node.operandA);
  Arm64Emitter::Reg indexReg = GetGpReg(node.operandB);
  Arm64Emitter::Reg resultReg = AllocGpReg(result);

  EmitSaveCallerSavedRegs();
  EmitLoadArgFromRegOrSpill(Arm64Emitter::X0, entityReg);
  EmitLoadArgFromRegOrSpill(Arm64Emitter::X1, indexReg);
  emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(LangJitSubscriptString));
  emitter_.EmitBlrReg(Arm64Emitter::X9);
  // Stash the helper result in X16 (emitter scratch - not saved/restored by
  // the spill pair) BEFORE restoring: X0 is restored from its push slot and
  // would otherwise overwrite the return value.
  emitter_.EmitMovRegReg(Arm64Emitter::X16, Arm64Emitter::X0);
  EmitRestoreCallerSavedRegs();

  emitter_.EmitMovRegReg(resultReg, Arm64Emitter::X16);
  emitter_.EmitCmpRegImm(resultReg, 0);
  size_t patchInsn = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
  guardPatches_.push_back({patchInsn, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }
}

void TraceCompilerArm64::CompileLoadConstPtr(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg dst = AllocGpReg(result);
  emitter_.EmitMovRegImm64(dst, static_cast<uint64_t>(node.constIntVal));
}

// Dict subscript load via the runtime helper: the helper re-validates the
// dict shape, the key's presence and the value's inline-int representation
// (status != 0 -> side exit; the interpreter re-runs with KeyError /
// heterogeneous-value semantics).
void TraceCompilerArm64::CompileLoadSubscriptDict(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg entityReg = GetGpReg(node.operandA);
  Arm64Emitter::Reg indexReg = GetGpReg(node.operandB);

  EmitSaveCallerSavedRegs();
  EmitLoadArgFromRegOrSpill(Arm64Emitter::X0, entityReg);
  EmitLoadArgFromRegOrSpill(Arm64Emitter::X1, indexReg);
  emitter_.EmitAddRegRegImm(Arm64Emitter::X2, Arm64Emitter::SP, kStatusOff);
  emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitLoadSubscriptDict));
  emitter_.EmitBlrReg(Arm64Emitter::X9);

  emitter_.EmitLdrWRegRegImm(Arm64Emitter::X17, Arm64Emitter::SP, kStatusOff);
  emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0);
  {
    size_t statusPatch = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
    guardPatches_.push_back({statusPatch, node.exitId});
    if (node.exitId >= sideExitOffsets_.size()) {
      sideExitOffsets_.resize(node.exitId + 1, 0);
    }
  }

  emitter_.EmitStrRegRegImm(Arm64Emitter::X0, Arm64Emitter::SP, kResultOff);
  EmitRestoreCallerSavedRegs();

  Arm64Emitter::Reg resultReg = AllocGpReg(result);
  emitter_.EmitLdrRegRegImm(resultReg, Arm64Emitter::SP, kResultOff);
}

// Dict subscript store via the runtime helper (may rehash/allocate inside
// the container guard - the spill pair keeps live caller-saved registers
// stable across the call).
void TraceCompilerArm64::CompileStoreSubscriptDict(const IrNode &node) {
  Arm64Emitter::Reg entityReg = GetGpReg(node.operandA);
  Arm64Emitter::Reg keyReg = GetGpReg(node.operandB);
  Arm64Emitter::Reg valueReg = GetGpReg(node.argRefs[0]);

  EmitSaveCallerSavedRegs();
  EmitLoadArgFromRegOrSpill(Arm64Emitter::X0, entityReg);
  EmitLoadArgFromRegOrSpill(Arm64Emitter::X1, keyReg);
  EmitLoadArgFromRegOrSpill(Arm64Emitter::X2, valueReg);
  emitter_.EmitAddRegRegImm(Arm64Emitter::X3, Arm64Emitter::SP, kStatusOff);
  emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitStoreSubscriptDict));
  emitter_.EmitBlrReg(Arm64Emitter::X9);

  emitter_.EmitLdrWRegRegImm(Arm64Emitter::X17, Arm64Emitter::SP, kStatusOff);
  emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0);
  size_t statusPatch = codeBuf_.size();
  emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
  guardPatches_.push_back({statusPatch, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }
  EmitRestoreCallerSavedRegs();
}

void TraceCompilerArm64::CompileLoadAttr(const IrNode &node, IrRef result) {
  Arm64Emitter::Reg objReg = GetGpReg(node.operandA);
  ssize_t flatIdx = node.constIntVal;

  if (node.resultType == IR_FLOAT) {
    EmitSaveCallerSavedRegs();

    // JitLoadAttrFloat(objPtr, flatIdx, recordedClassCodeIndex, status)
    // -> double in D0. X0 = objPtr, X1 = flatIdx, X2 = recorded class,
    // X3 = status ptr. The object ref can be a fallback call's raw result
    // (tag still on) - strip it at the load.
    EmitLoadObjectArgFromRegOrSpill(Arm64Emitter::X0, objReg);
    emitter_.EmitMovRegImm64(Arm64Emitter::X1, static_cast<uint64_t>(flatIdx));
    emitter_.EmitMovRegImm64(Arm64Emitter::X2, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitAddRegRegImm(Arm64Emitter::X3, Arm64Emitter::SP, kStatusOff);
    emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitLoadAttrFloat));
    emitter_.EmitBlrReg(Arm64Emitter::X9);

    // Non-double attribute (e.g. it became a heap-boxed int64 since
    // recording): the helper flags *status - side exit instead of using the
    // meaningless 0.0 return. Check BEFORE staging D0 over kStatusOff.
    // LDR W17 (32-bit): the helper writes only 4 bytes of status; a 64-bit
    // load would pick up stale high bytes from stack garbage and spuriously
    // side-exit (same rationale as CompileCallMethodRuntime).
    emitter_.EmitLdrWRegRegImm(Arm64Emitter::X17, Arm64Emitter::SP, kStatusOff);
    emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0);
    {
      size_t statusPatch = codeBuf_.size();
      emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
      guardPatches_.push_back({statusPatch, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
    }

    // Stage result (D0) to stack
    emitter_.EmitStrDRegRegImm(Arm64Emitter::D0, Arm64Emitter::SP, kResultOff);

    EmitRestoreCallerSavedRegs();

    Arm64Emitter::DReg resultDReg = AllocDReg(result);
    emitter_.EmitLdrDRegRegImm(resultDReg, Arm64Emitter::SP, kResultOff);
  } else {
    EmitSaveCallerSavedRegs();

    // JitLoadAttrInt(objPtr, flatIdx, recordedClassCodeIndex, status)
    // -> int64 in X0. The object ref can be a fallback call's raw result
    // (tag still on) - strip it at the load, same as the float branch above.
    EmitLoadObjectArgFromRegOrSpill(Arm64Emitter::X0, objReg);
    emitter_.EmitMovRegImm64(Arm64Emitter::X1, static_cast<uint64_t>(flatIdx));
    emitter_.EmitMovRegImm64(Arm64Emitter::X2, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitAddRegRegImm(Arm64Emitter::X3, Arm64Emitter::SP, kStatusOff);
    emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitLoadAttrInt));
    emitter_.EmitBlrReg(Arm64Emitter::X9);

    // Non-int attribute (slot became a double since recording) or bad flat
    // index: the helper flags *status - side exit instead of using the
    // meaningless 0 return. Mirrors the float path's status check; read
    // before the result is staged over the status slot.
    // LDR W17 (32-bit): same stale-high-bytes rationale as the float path.
    emitter_.EmitLdrWRegRegImm(Arm64Emitter::X17, Arm64Emitter::SP, kStatusOff);
    emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0);
    {
      size_t statusPatch = codeBuf_.size();
      emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
      guardPatches_.push_back({statusPatch, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
    }

    emitter_.EmitStrRegRegImm(Arm64Emitter::X0, Arm64Emitter::SP, kResultOff);

    EmitRestoreCallerSavedRegs();

    Arm64Emitter::Reg resultReg = AllocGpReg(result);
    emitter_.EmitLdrRegRegImm(resultReg, Arm64Emitter::SP, kResultOff);
  }
}

void TraceCompilerArm64::CompileStoreAttr(const IrNode &node) {
  Arm64Emitter::Reg objReg = GetGpReg(node.operandA);
  ssize_t flatIdx = node.constIntVal;

  EmitSaveCallerSavedRegs();

  // Status-failure bookkeeping for this store (see AttrRedoStub): the
  // operands' frame locations, refined by the branch below.
  AttrRedoStub redo{};
  redo.exitId = node.exitId;
  redo.valIsFloat = node.operandB.type == IR_FLOAT;
  redo.pushObj = node.jumpTarget == 0;  // 1 marks the fused load-local-store form
  redo.objReg = static_cast<uint8_t>(objReg);
  redo.objSpillOff = IsCallerSavedGp(objReg) ? GpSpillOff(objReg) : -1;
  redo.valReg = 0;
  redo.valSpillOff = -1;
  if (!redo.valIsFloat) {
    Arm64Emitter::Reg valReg = GetGpReg(node.operandB);
    redo.valReg = static_cast<uint8_t>(valReg);
    redo.valSpillOff = IsCallerSavedGp(valReg) ? GpSpillOff(valReg) : -1;
  }
  const bool checkStatus = node.exitId != 0;

  if (node.operandB.type == IR_INT || node.operandB.type == IR_BOOL || node.operandB.type == IR_PTR) {
    // JitStoreAttrInt(objPtr, flatIdx, value, status)
    // X0 = objPtr, X1 = flatIdx, X2 = value, X3 = status ptr. The object ref
    // can be a fallback call's raw result (tag still on) - strip it at the
    // load.
    EmitLoadObjectArgFromRegOrSpill(Arm64Emitter::X0, objReg);
    emitter_.EmitMovRegImm64(Arm64Emitter::X1, static_cast<uint64_t>(flatIdx));
    // Value: operandB is in a reg that may be caller-saved (spilled).
    // Read from spill slot or reg directly into X2.
    Arm64Emitter::Reg valReg = GetGpReg(node.operandB);
    EmitLoadArgFromRegOrSpill(Arm64Emitter::X2, valReg);
    emitter_.EmitMovRegImm64(Arm64Emitter::X3, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitAddRegRegImm(Arm64Emitter::X4, Arm64Emitter::SP, kStatusOff);
    emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitStoreAttrInt));
    emitter_.EmitBlrReg(Arm64Emitter::X9);
  } else {
    // JitStoreAttrFloat(objPtr X0, flatIdx X1, value D0, recordedClassCodeIndex
    // X2, status X3). The double value occupies D0, so the trailing integer
    // parameters sit one slot lower than in the int variant above; X2/X3 are
    // the class-index and status parameters of that signature.
    EmitLoadObjectArgFromRegOrSpill(Arm64Emitter::X0, objReg);
    emitter_.EmitMovRegImm64(Arm64Emitter::X1, static_cast<uint64_t>(flatIdx));
    // Value: operandB is in a D reg that may be caller-saved (spilled).
    Arm64Emitter::DReg valDReg = GetDReg(node.operandB);
    if (IsCallerSavedD(valDReg)) {
      // Restore from spill into D0
      emitter_.EmitLdrDRegRegImm(Arm64Emitter::D0, Arm64Emitter::SP, DSpillOff(valDReg));
      redo.valSpillOff = DSpillOff(valDReg);
    } else {
      emitter_.EmitFmovDRegDReg(Arm64Emitter::D0, valDReg);
      // Callee-saved D: the prologue saved it in the frame (D8 at 320,
      // ascending) - the redo stub reads the 64 double bits back from there.
      redo.valSpillOff = 320 + static_cast<int32_t>(valDReg - Arm64Emitter::D8) * 8;
    }
    emitter_.EmitMovRegImm64(Arm64Emitter::X2, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitAddRegRegImm(Arm64Emitter::X3, Arm64Emitter::SP, kStatusOff);
    emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitStoreAttrFloat));
    emitter_.EmitBlrReg(Arm64Emitter::X9);
  }

  // Status check: a failed store (out-of-range flat index or a
  // different-class receiver) must not silently drop or misdirect the write
  // - the redo stub re-arms the operands and the interpreter re-executes
  // the store with its full semantics. The helper writes a 32-bit status,
  // so the read must be the 32-bit LDR W: a 64-bit load would fold stale
  // stack bytes above the status field into the compare and fire the redo
  // on successful stores. Inlined-method stores (no redo exit) keep the
  // old unchecked shape.
  if (checkStatus) {
    emitter_.EmitLdrWRegRegImm(Arm64Emitter::X17, Arm64Emitter::SP, kStatusOff);
    emitter_.EmitCmpRegImm(Arm64Emitter::X17, 0);
    size_t statusPatch = codeBuf_.size();
    emitter_.EmitBcond(Arm64Emitter::COND_NE, 0);
    attrRedoPatches_.push_back({statusPatch, node.exitId});
    if (node.exitId >= sideExitOffsets_.size()) {
      sideExitOffsets_.resize(node.exitId + 1, 0);
    }
  }

  EmitRestoreCallerSavedRegs();
  if (checkStatus) {
    attrRedoStubs_.push_back(redo);
  }
}

void TraceCompilerArm64::EmitAttrRedoStubs() {
  for (const AttrRedoStub &stub : attrRedoStubs_) {
    // Byte offset of the stub: the patch helpers take instruction indexes
    // for the patch site but byte offsets for the target.
    size_t stubStart = emitter_.CurrentOffset();
    // Args: X0 = raw tagged object slot (0 when the store reads its object
    // from a local), X1 = raw value bits, W2 = isFloat. The store's caller-
    // saved registers are spilled in the frame and callee-saved ones are
    // still live, so the argument setup can read either source freely.
    if (stub.pushObj) {
      if (stub.objSpillOff >= 0) {
        emitter_.EmitLdrRegRegImm(Arm64Emitter::X0, Arm64Emitter::SP, stub.objSpillOff);
      } else {
        emitter_.EmitMovRegReg(Arm64Emitter::X0, static_cast<Arm64Emitter::Reg>(stub.objReg));
      }
      // The IR register holds the tag-stripped receiver (object loads strip
      // at the load), while the replay contract re-arms a tagged slot
      // (FromRawAdoptRef decodes the tag). Rebuild the object tag; a null
      // receiver stays null so the re-executed store reports it itself.
      emitter_.EmitMovRegImm64(Arm64Emitter::X17, lang::vm::Slot::kPtrMask);
      emitter_.EmitAndRegReg(Arm64Emitter::X0, Arm64Emitter::X0, Arm64Emitter::X17);
      emitter_.EmitCmpRegImm(Arm64Emitter::X0, 0);
      size_t nullPatch = codeBuf_.size();
      emitter_.EmitBcond(Arm64Emitter::COND_EQ, 0);
      emitter_.EmitMovRegImm64(Arm64Emitter::X17, lang::vm::Slot::kTagObject);
      emitter_.EmitOrrRegReg(Arm64Emitter::X0, Arm64Emitter::X0, Arm64Emitter::X17);
      // The patch helpers take a byte offset for the target.
      emitter_.PatchBcondOffset(nullPatch, static_cast<int32_t>(emitter_.CurrentOffset()));
    } else {
      emitter_.EmitMovRegImm64(Arm64Emitter::X0, 0);
    }
    if (stub.valSpillOff >= 0) {
      emitter_.EmitLdrRegRegImm(Arm64Emitter::X1, Arm64Emitter::SP, stub.valSpillOff);
    } else {
      emitter_.EmitMovRegReg(Arm64Emitter::X1, static_cast<Arm64Emitter::Reg>(stub.valReg));
    }
    emitter_.EmitMovRegImm32(Arm64Emitter::X2, stub.valIsFloat ? 1 : 0);
    emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitReplayStoreAttr));
    emitter_.EmitBlrReg(Arm64Emitter::X9);
    // Join the generic side-exit stub (restore + handler with this exit's
    // resume pc, the store's own pc). SP is at the post-prologue frame.
    size_t joinInsn = codeBuf_.size();
    emitter_.EmitB(0);
    emitter_.PatchBOffset(joinInsn, static_cast<int32_t>(sideExitOffsets_[stub.exitId]));
    for (auto &p : attrRedoPatches_) {
      if (p.second == stub.exitId) {
        emitter_.PatchBcondOffset(p.first, static_cast<int32_t>(stubStart));
      }
    }
  }
  attrRedoStubs_.clear();
  attrRedoPatches_.clear();
}

void TraceCompilerArm64::EmitSideExitStubs() {
  for (size_t i = 0; i < trace_.exits.size(); ++i) {
    const SideExit &exit = trace_.exits[i];
    uint32_t exitId = exit.exitId;
    if (exitId >= sideExitOffsets_.size()) {
      sideExitOffsets_.resize(exitId + 1, 0);
    }
    if (sideExitOffsets_[exitId] != 0) {
      continue;
    }
    sideExitOffsets_[exitId] = emitter_.CurrentOffset();

    // Store-overflow commits run BEFORE the register restore sequence: the
    // interpreter resumes past the store instruction, so the boxed value must
    // be committed here while the full int64 is still live in its IR register
    // and X19 still holds the vars base. AAPCS caller-saved registers (X0-X17)
    // are clobbered freely - the restore sequence reads callee-saved regs and
    // LR from the frame, and the handler args are set fresh afterwards. X30
    // (LR) is clobbered by the BLR but re-restored from the frame below.
    const StoreCommitInfo *commit = nullptr;
    for (const auto &ci : storeCommits_) {
      if (ci.exitId == exitId) {
        commit = &ci;
        break;
      }
    }
    if (commit != nullptr) {
      // Args: X0 = varsBase, X1 = localIndex, X2 = value. The value is
      // captured into X2 first: its source register may be X0/X1, which the
      // following arg setup overwrites.
      emitter_.EmitMovRegReg(Arm64Emitter::X2, static_cast<Arm64Emitter::Reg>(commit->valueReg));
      emitter_.EmitMovRegReg(Arm64Emitter::X0, Arm64Emitter::X19);
      emitter_.EmitMovRegImm32(Arm64Emitter::X1, static_cast<uint32_t>(commit->localIndex));
      emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitCommitBoxedLocalAt));
      emitter_.EmitBlrReg(Arm64Emitter::X9);
    }

    // Restore callee-saved D registers
    emitter_.EmitLdpDRegDRegRegImm(Arm64Emitter::D14, Arm64Emitter::D15, Arm64Emitter::SP, 368);
    emitter_.EmitLdpDRegDRegRegImm(Arm64Emitter::D12, Arm64Emitter::D13, Arm64Emitter::SP, 352);
    emitter_.EmitLdpDRegDRegRegImm(Arm64Emitter::D10, Arm64Emitter::D11, Arm64Emitter::SP, 336);
    emitter_.EmitLdpDRegDRegRegImm(Arm64Emitter::D8, Arm64Emitter::D9, Arm64Emitter::SP, 320);

    // Restore callee-saved GP registers and LR
    emitter_.EmitLdrRegRegImm(Arm64Emitter::X30, Arm64Emitter::SP, 304);
    emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X27, Arm64Emitter::X28, Arm64Emitter::SP, 288);
    emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X25, Arm64Emitter::X26, Arm64Emitter::SP, 272);
    emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X23, Arm64Emitter::X24, Arm64Emitter::SP, 256);
    emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X21, Arm64Emitter::X22, Arm64Emitter::SP, 240);
    emitter_.EmitLdpRegRegRegImm(Arm64Emitter::X19, Arm64Emitter::X20, Arm64Emitter::SP, 224);

    // Tear down frame
    emitter_.EmitAddRegRegImm(Arm64Emitter::SP, Arm64Emitter::SP, frameSize_);

    // Set up args for JitSideExitHandler(codeIndex, pc, exitId, tracePc)
    // X0 = codeIndex, X1 = pc, X2 = exitId, X3 = tracePc (loopStartPc)
    emitter_.EmitMovRegImm64(Arm64Emitter::X0, static_cast<uint64_t>(exit.codeIndex));
    emitter_.EmitMovRegImm32(Arm64Emitter::X1, exit.pc);
    emitter_.EmitMovRegImm32(Arm64Emitter::X2, static_cast<uint32_t>(exit.exitId));
    emitter_.EmitMovRegImm32(Arm64Emitter::X3, exit.tracePc);
    emitter_.EmitMovRegImm64(Arm64Emitter::X9, reinterpret_cast<uint64_t>(JitSideExitHandler));
    // Tail call via BR: JitSideExitHandler does not return (it restores VM
    // state via HandleJitSideExit). If it somehow returns, LR still holds
    // the original VM return address (restored above), so execution returns
    // to the VM caller cleanly. Using BR (not BLR) avoids clobbering LR.
    emitter_.EmitBrReg(Arm64Emitter::X9);
  }
}

void TraceCompilerArm64::PatchGuardJumps() {
  for (size_t i = 0; i < guardPatches_.size(); ++i) {
    const GuardPatchInfo &info = guardPatches_[i];
    size_t patchInsn = info.patchInsnIndex;
    uint32_t exitId = info.exitId;
    if (exitId < sideExitOffsets_.size() && sideExitOffsets_[exitId] != 0) {
      int32_t targetOffset = static_cast<int32_t>(sideExitOffsets_[exitId]);
      emitter_.PatchBcondOffset(patchInsn, targetOffset);
    }
  }
}

}  // namespace jit
}  // namespace lang
