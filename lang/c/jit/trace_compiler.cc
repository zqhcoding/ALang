#include "jit/trace_compiler.h"
#include "jit/jit_runtime.h"
// The back-edge scheduler-yield tick is DEFAULT-ON: it is the preemption
// point for compiled traces (see trace_compiler_arm64.cc for the history -
// the historic instability traced to recorder shape bugs, now fixed).
// AL_JIT_TICK=0 opts out.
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

static const X86Emitter::Reg kGpRegPool[] = {
  X86Emitter::RAX,
  X86Emitter::RCX,
  X86Emitter::RDX,
#ifdef _WIN32
  // On Windows x64, RSI and RDI are callee-saved (non-volatile).
  // The prologue does not save them, so exclude them from the pool.
  X86Emitter::R8,
  X86Emitter::R9,
  X86Emitter::RBP,
#else
  X86Emitter::RSI, X86Emitter::RDI, X86Emitter::R8,  X86Emitter::R9,
#endif
  X86Emitter::RBP,
  X86Emitter::R12,
  X86Emitter::R14,
  // R10, R11 and R15 are RESERVED for the compiler (mirroring ARM64's
  // X16/X17): R11 = shift/compare scratch, R10 = 64-bit tag-constant
  // scratch, and R15 = the kTagInt constant hoisted in the prologue (int
  // STORE_LOCAL tagging uses it on every execution; reloading a 10-byte
  // movabs per store dominates small hot loop bodies). R10/R11 are never
  // allocated to IR refs, so helpers may clobber them freely without
  // push/pop pairs around every use; R15 stays intact across the whole
  // trace body (callee-saved, excluded from the pool, and runtime calls
  // preserve it). The back-edge tick check (EmitLoopTickCheck) also uses
  // R10/R11 transiently - they are dead at the loop head between
  // iterations.
};

static const X86Emitter::XmmReg kXmmRegPool[] = {
  X86Emitter::XMM0,  X86Emitter::XMM1,  X86Emitter::XMM2,  X86Emitter::XMM3,  X86Emitter::XMM4,  X86Emitter::XMM5,
  X86Emitter::XMM6,  X86Emitter::XMM7,  X86Emitter::XMM8,  X86Emitter::XMM9,  X86Emitter::XMM10, X86Emitter::XMM11,
  X86Emitter::XMM12, X86Emitter::XMM13, X86Emitter::XMM14, X86Emitter::XMM15,
};

TraceCompiler::TraceCompiler(Trace &trace, bool jitDump)
    : trace_(trace),
      nativeCode_(),
      emitter_(nativeCode_),
      nextGpReg_(0),
      nextXmmReg_(0),
      compileFailed_(false),
      jitDump_(jitDump) {}

X86Emitter::Reg TraceCompiler::AllocGpReg(IrRef ref) {
  auto it = irRefToGpReg_.find(ref.id);
  if (it != irRefToGpReg_.end()) {
    return it->second;
  }
  X86Emitter::Reg reg;
  if (!freeGpRegs_.empty()) {
    reg = freeGpRegs_.back();
    freeGpRegs_.pop_back();
  } else {
    if (nextGpReg_ >= kMaxGpRegs) {
      LOG_W << "JIT: GP register pool exhausted (" << static_cast<uint32_t>(irRefToGpReg_.size()) << " refs, "
            << kMaxGpRegs << " regs). Aborting trace.";
      compileFailed_ = true;
      return X86Emitter::RAX;
    }
    reg = kGpRegPool[nextGpReg_++];
  }
  irRefToGpReg_[ref.id] = reg;
  return reg;
}

X86Emitter::XmmReg TraceCompiler::AllocXmmReg(IrRef ref) {
  auto it = irRefToXmmReg_.find(ref.id);
  if (it != irRefToXmmReg_.end()) {
    return it->second;
  }
  X86Emitter::XmmReg reg;
  if (!freeXmmRegs_.empty()) {
    reg = freeXmmRegs_.back();
    freeXmmRegs_.pop_back();
  } else {
    if (nextXmmReg_ >= kMaxXmmRegs) {
      LOG_W << "JIT: XMM register pool exhausted (" << nextXmmReg_ << "/" << kMaxXmmRegs << "). Aborting trace.";
      compileFailed_ = true;
      return X86Emitter::XMM0;
    }
    reg = kXmmRegPool[nextXmmReg_++];
  }
  irRefToXmmReg_[ref.id] = reg;
  return reg;
}

X86Emitter::Reg TraceCompiler::GetGpReg(IrRef ref) {
  auto it = irRefToGpReg_.find(ref.id);
  if (it == irRefToGpReg_.end()) {
    abort();
  }
  return it->second;
}

X86Emitter::XmmReg TraceCompiler::GetXmmReg(IrRef ref) {
  auto it = irRefToXmmReg_.find(ref.id);
  if (it == irRefToXmmReg_.end()) {
    abort();
  }
  return it->second;
}

bool TraceCompiler::CanFoldConstInt(IrRef ref) {
  if (ref.id == 0 || ref.type != IR_INT || ref.id >= trace_.nodes.size()) {
    return false;
  }
  const IrNode &def = trace_.nodes[ref.id];
  if (def.opcode != IR_LOAD_CONST_INT) {
    return false;
  }
  auto allIt = constUseAll_.find(ref.id);
  if (allIt == constUseAll_.end()) {
    // Dead constant (no consumer recorded - e.g. a void-call placeholder
    // popped by PopTop): nothing will ever read a register for it, so skip
    // materializing instead of burning a GP register slot per dead node.
    return true;
  }
  auto foldIt = constUseFoldable_.find(ref.id);
  if (foldIt == constUseFoldable_.end() || allIt->second != foldIt->second) {
    return false;
  }
  return def.constIntVal >= INT32_MIN && def.constIntVal <= INT32_MAX;
}

uint8_t *TraceCompiler::Compile() {
  nativeCode_.clear();
  irRefToGpReg_.clear();
  irRefToXmmReg_.clear();
  sideExitOffsets_.clear();
  guardPatches_.clear();
  storeCommits_.clear();
  exitStackFixup_.clear();
  nextGpReg_ = 0;
  nextXmmReg_ = 0;
  freeGpRegs_.clear();
  freeXmmRegs_.clear();
  lastUseGp_.clear();
  lastUseXmm_.clear();
  loopBackPatchOffset_ = 0;
  compileFailed_ = false;

  for (size_t i = 0; i < trace_.nodes.size(); ++i) {
    const IrNode &node = trace_.nodes[i];
    if (node.operandA.id != 0) {
      if (node.operandA.type == IR_FLOAT) {
        lastUseXmm_[node.operandA.id] = i;
      } else {
        lastUseGp_[node.operandA.id] = i;
      }
    }
    if (node.operandB.id != 0) {
      if (node.operandB.type == IR_FLOAT) {
        lastUseXmm_[node.operandB.id] = i;
      } else {
        lastUseGp_[node.operandB.id] = i;
      }
    }
    for (const IrRef &ar : node.argRefs) {
      if (ar.type == IR_FLOAT) {
        lastUseXmm_[ar.id] = i;
      } else {
        lastUseGp_[ar.id] = i;
      }
    }
  }

  // Constant-fold analysis: count every use of each IR_LOAD_CONST_INT ref and
  // how many of those uses can consume an immediate operand (ADD/SUB/MUL whose
  // other operand is not itself a constant). Constants whose uses all fold are
  // skipped by CompileLoadConstInt (see CanFoldConstInt).
  constUseAll_.clear();
  constUseFoldable_.clear();
  auto IsConstIntDef = [&](IrRef ref) {
    return ref.id != 0 && ref.type == IR_INT && ref.id < trace_.nodes.size() &&
           trace_.nodes[ref.id].opcode == IR_LOAD_CONST_INT;
  };
  for (size_t i = 0; i < trace_.nodes.size(); ++i) {
    const IrNode &node = trace_.nodes[i];
    bool userAdd = node.opcode == IR_ADD_INT;
    bool userSub = node.opcode == IR_SUB_INT;
    bool userMul = node.opcode == IR_MUL_INT;
    bool aConst = IsConstIntDef(node.operandA);
    bool bConst = IsConstIntDef(node.operandB);
    if (aConst) {
      constUseAll_[node.operandA.id]++;
      if ((userAdd || userMul) && !bConst) {
        constUseFoldable_[node.operandA.id]++;
      }
    }
    if (bConst) {
      constUseAll_[node.operandB.id]++;
      if ((userAdd || userSub || userMul) && !aConst) {
        constUseFoldable_[node.operandB.id]++;
      }
    }
    for (const IrRef &ar : node.argRefs) {
      if (IsConstIntDef(ar)) {
        constUseAll_[ar.id]++;
      }
    }
  }

  if (jitDump_) {
    // Raw stderr, not the logger: --jit-dump is a CLI-requested diagnostic
    // dump whose exact "Trace IR" format is asserted by tests/jit/*.al.jitdump
    // and must stay independent of logger level/format configuration.
    fprintf(stderr, "Trace IR (codeIndex=%zu loopStartPc=%u):\n", trace_.codeIndex, trace_.loopStartPc);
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
  // Ref ids of the trace's constructed objects: their registers carry the
  // construction pin that must be released at the value's last use.
  newObjectResultIds_.clear();
  for (size_t i = 0; i < trace_.nodes.size(); ++i) {
    if (trace_.nodes[i].opcode == IR_NEW_OBJECT) {
      newObjectResultIds_.insert(static_cast<uint32_t>(i));
    }
  }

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
      auto xmmIt = lastUseXmm_.find(node.operandA.id);
      if (xmmIt != lastUseXmm_.end() && xmmIt->second == i) {
        auto regIt = irRefToXmmReg_.find(node.operandA.id);
        if (regIt != irRefToXmmReg_.end()) {
          freeXmmRegs_.push_back(regIt->second);
          irRefToXmmReg_.erase(regIt);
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
      auto xmmIt = lastUseXmm_.find(node.operandB.id);
      if (xmmIt != lastUseXmm_.end() && xmmIt->second == i) {
        auto regIt = irRefToXmmReg_.find(node.operandB.id);
        if (regIt != irRefToXmmReg_.end()) {
          freeXmmRegs_.push_back(regIt->second);
          irRefToXmmReg_.erase(regIt);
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
      auto xmmIt = lastUseXmm_.find(ar.id);
      if (xmmIt != lastUseXmm_.end() && xmmIt->second == i) {
        auto regIt = irRefToXmmReg_.find(ar.id);
        if (regIt != irRefToXmmReg_.end()) {
          freeXmmRegs_.push_back(regIt->second);
          irRefToXmmReg_.erase(regIt);
        }
      }
    }
  }

  EmitSideExitStubs();

  EmitAttrRedoStubs();

  PatchGuardJumps();

  if (loopBackPatchOffset_ != 0) {
    int32_t targetOffset = static_cast<int32_t>(loopBodyStart) - static_cast<int32_t>(loopBackPatchOffset_) - 4;
    emitter_.PatchJmpOffset(loopBackPatchOffset_, targetOffset);
  }

  if (hasLoopJump && JitTickEnabled()) {
    EmitLoopTickSlowPath(loopBodyStart);
    EmitLoopTickYieldStub();
    // Wire the two forward branches now that both targets exist.
    emitter_.PatchJccOffset(loopTickJccPatchOffset_,
                            static_cast<int32_t>(loopTickSlowPathOffset_ - loopTickJccPatchOffset_ - 4));
    emitter_.PatchJccOffset(loopTickSlowJnePatchOffset_,
                            static_cast<int32_t>(loopTickYieldStubOffset_ - loopTickSlowJnePatchOffset_ - 4));
  }

  // Park / exception stubs for fallback method calls: the branch sites set
  // the resume pc register (park ignores it), the stubs supply the exit id
  // and tear the JIT frame down before calling the handler.
  if (!parkPatches_.empty()) {
    size_t parkStubOffset = emitter_.CurrentOffset();
    EmitYieldTeardownTailCall(jit::kJitParkYieldExitId, true);
    for (size_t off : parkPatches_) {
      emitter_.PatchJccOffset(off, static_cast<int32_t>(parkStubOffset - off - 4));
    }
  }
  if (!exceptionPatches_.empty()) {
    size_t excStubOffset = emitter_.CurrentOffset();
    EmitYieldTeardownTailCall(jit::kJitExceptionExitId, false);
    for (size_t off : exceptionPatches_) {
      emitter_.PatchJccOffset(off, static_cast<int32_t>(excStubOffset - off - 4));
    }
  }

  size_t nativeCodeSize = nativeCode_.size();
#ifdef _WIN32
  void *mem = VirtualAlloc(nullptr, nativeCodeSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
  if (mem == nullptr) {
    return nullptr;
  }
  memcpy(mem, nativeCode_.data(), nativeCodeSize);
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
  memcpy(mem, nativeCode_.data(), nativeCodeSize);
  pthread_jit_write_protect_np(1);  // execute mode
#else
  void *mem = mmap(nullptr, nativeCodeSize, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mem == MAP_FAILED) {
    return nullptr;
  }
  memcpy(mem, nativeCode_.data(), nativeCodeSize);
#endif

  trace_.nativeCode = static_cast<uint8_t *>(mem);
  trace_.nativeCodeSize = nativeCodeSize;
  trace_.nativeEntryOffset = 0;
  trace_.isCompiled = true;
  if (jitDump_) {
    // Raw stderr: CLI-requested dump, see the Trace IR note above.
    fprintf(stderr, "JIT code at %p, size=%zu:\n", mem, nativeCodeSize);
    for (size_t i = 0; i < nativeCodeSize; ++i) {
      if (i > 0 && i % 16 == 0) {
        fprintf(stderr, "\n");
      }
      fprintf(stderr, "%02x ", static_cast<uint8_t>(nativeCode_[i]));
    }
    fprintf(stderr, "\n");
  }

  return trace_.nativeCode + trace_.nativeEntryOffset;
}

void TraceCompiler::EmitPrologue() {
  emitter_.EmitPushReg(X86Emitter::RBX);
  emitter_.EmitPushReg(X86Emitter::RBP);
  emitter_.EmitPushReg(X86Emitter::R12);
  emitter_.EmitPushReg(X86Emitter::R13);
  emitter_.EmitPushReg(X86Emitter::R14);
  emitter_.EmitPushReg(X86Emitter::R15);

#ifdef _WIN32
  emitter_.EmitPushReg(X86Emitter::RAX);
  // Save callee-saved XMM registers (XMM8-XMM15 are non-volatile on Windows x64)
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 64);
  EmitMovsdMemXmm(X86Emitter::RSP, 0, X86Emitter::XMM8);
  EmitMovsdMemXmm(X86Emitter::RSP, 8, X86Emitter::XMM9);
  EmitMovsdMemXmm(X86Emitter::RSP, 16, X86Emitter::XMM10);
  EmitMovsdMemXmm(X86Emitter::RSP, 24, X86Emitter::XMM11);
  EmitMovsdMemXmm(X86Emitter::RSP, 32, X86Emitter::XMM12);
  EmitMovsdMemXmm(X86Emitter::RSP, 40, X86Emitter::XMM13);
  EmitMovsdMemXmm(X86Emitter::RSP, 48, X86Emitter::XMM14);
  EmitMovsdMemXmm(X86Emitter::RSP, 56, X86Emitter::XMM15);
  emitter_.EmitMovRegReg(X86Emitter::RBX, X86Emitter::RCX);
  emitter_.EmitMovRegReg(X86Emitter::R13, X86Emitter::RDX);
#else
  emitter_.EmitMovRegReg(X86Emitter::RBX, X86Emitter::RDI);
  emitter_.EmitMovRegReg(X86Emitter::R13, X86Emitter::RSI);
  // Align the stack frame to 16 bytes (SysV: rsp must be 16-aligned at call sites).
  // The Windows prologue's extra push RAX already provides this alignment.
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
#endif

  // Hoist the inline-int tag constant into R15 (reserved, see kGpRegPool).
  emitter_.EmitMovRegImm64(X86Emitter::R15, lang::vm::Slot::kTagInt);

  for (size_t i = 0; i < trace_.nodes.size(); ++i) {
    const IrNode &node = trace_.nodes[i];
    // Risky-store guards are emitted inline (CompileNode) and re-check per
    // iteration; the rest fire once here, at trace entry, and resume at the
    // loop head (nothing of the loop has run yet).
    if (node.opcode == IR_GUARD_TYPE && inlineTypeGuardNodes_.count(static_cast<uint32_t>(i)) == 0) {
      EmitTypeGuard(node, node.entryExitId != 0 ? node.entryExitId : node.exitId);
    }
  }
}

void TraceCompiler::EmitLoopTickCheck() {
  // Emitted at the loop-body entry (the IR_JUMP back-edge patch target):
  // decrement the global tick counter and branch to the slow path when it
  // drains. R10/R11 are reserved scratch - dead at the loop head between
  // iterations. The helper (called from the slow path) resets the counter
  // when it does not request a yield.
  emitter_.EmitMovRegImm64(X86Emitter::R10, reinterpret_cast<uint64_t>(&gJitLoopTickCounter));
  emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::R10, 0);
  emitter_.EmitSubRegImm32(X86Emitter::R11, 1);
  emitter_.EmitMovMemReg(X86Emitter::R10, 0, X86Emitter::R11);
  loopTickJccPatchOffset_ = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x04, 0);  // JE -> slow path (patched in Compile)
}

void TraceCompiler::EmitLoopTickSlowPath(size_t loopBodyStart) {
  loopTickSlowPathOffset_ = emitter_.CurrentOffset();
  // Save every caller-saved register the body may hold IR values in at the
  // back-edge (full volatile set - the check fires between iterations where
  // any pool register can be live), call the deadline helper, restore, then
  // either take the yield exit or re-arm and re-run the check.
#ifdef _WIN32
  // Volatile GP on Win64: RAX, RCX, RDX, R8, R9 (RSI/RDI callee-saved).
  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 56);  // XMM0-5 slots (48) + 8 align
  for (int i = 0; i < 6; ++i) {
    EmitMovsdMemXmm(X86Emitter::RSP, i * 8, static_cast<X86Emitter::XmmReg>(i));
  }
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(LangJitLoopTick));
  emitter_.EmitCallReg(X86Emitter::RAX);
  emitter_.EmitMovRegReg(X86Emitter::R11, X86Emitter::RAX);
  for (int i = 0; i < 6; ++i) {
    EmitMovsdXmmMem(static_cast<X86Emitter::XmmReg>(i), X86Emitter::RSP, i * 8);
  }
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 56);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);
#else
  // SysV volatile GP: RAX, RCX, RDX, RSI, RDI, R8, R9 (7 pushes = 56 bytes).
  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::RSI);
  emitter_.EmitPushReg(X86Emitter::RDI);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  // All 16 XMM registers are volatile on SysV. 128 bytes of slots + 8 to
  // realign the stack (6 pushes leave rsp % 16 == 8).
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 136);
  for (int i = 0; i < 16; ++i) {
    EmitMovsdMemXmm(X86Emitter::RSP, i * 8, static_cast<X86Emitter::XmmReg>(i));
  }
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(LangJitLoopTick));
  emitter_.EmitCallReg(X86Emitter::RAX);
  emitter_.EmitMovRegReg(X86Emitter::R11, X86Emitter::RAX);
  for (int i = 0; i < 16; ++i) {
    EmitMovsdXmmMem(static_cast<X86Emitter::XmmReg>(i), X86Emitter::RSP, i * 8);
  }
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 136);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDI);
  emitter_.EmitPopReg(X86Emitter::RSI);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);
#endif
  // The yield decision is the helper's return value in R11 (RAX is restored
  // from the saved slot below the pops). Nothing between the call and here
  // preserves the flags the Jcc consumes - the stack adjust's ADD leaves
  // ZF=0, making the branch unconditionally taken - so test the result
  // explicitly (arm64 does EmitCmpRegImm(X17,0) before its Bcond).
  emitter_.EmitTestRegReg(X86Emitter::R11, X86Emitter::R11);
  loopTickSlowJnePatchOffset_ = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x05, 0);  // JNE -> yield stub (patched in Compile)
  // No yield: the helper already reset the counter; re-run the check, which
  // now falls through into the loop body.
  size_t backPatch = emitter_.CurrentOffset() + 1;
  emitter_.EmitJmp(0);
  emitter_.PatchJmpOffset(backPatch, static_cast<int32_t>(loopBodyStart) - static_cast<int32_t>(backPatch) - 4);
}

void TraceCompiler::EmitLoopTickYieldStub() {
  loopTickYieldStubOffset_ = emitter_.CurrentOffset();
  EmitYieldTeardownTailCall(jit::kJitLoopTickYieldExitId, true);
}

void TraceCompiler::EmitYieldTeardownTailCall(uint32_t exitId, bool setResumePc) {
  // Stack is at the post-prologue state here (the slow path restored
  // everything it saved), so this mirrors the tail of EmitSideExitStubs with
  // no stack fixup and no store commit. setResumePc=false keeps the branch
  // site's pre-loaded resume pc register (the exception stub's per-node
  // case); the other stubs use the loop head.
  const size_t resumePc = trace_.loopStartPc;
  const uint64_t codeIndex = trace_.codeIndex;
#ifdef _WIN32
  EmitMovsdXmmMem(X86Emitter::XMM15, X86Emitter::RSP, 56);
  EmitMovsdXmmMem(X86Emitter::XMM14, X86Emitter::RSP, 48);
  EmitMovsdXmmMem(X86Emitter::XMM13, X86Emitter::RSP, 40);
  EmitMovsdXmmMem(X86Emitter::XMM12, X86Emitter::RSP, 32);
  EmitMovsdXmmMem(X86Emitter::XMM11, X86Emitter::RSP, 24);
  EmitMovsdXmmMem(X86Emitter::XMM10, X86Emitter::RSP, 16);
  EmitMovsdXmmMem(X86Emitter::XMM9, X86Emitter::RSP, 8);
  EmitMovsdXmmMem(X86Emitter::XMM8, X86Emitter::RSP, 0);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 64);
  emitter_.EmitPopReg(X86Emitter::RAX);
  emitter_.EmitPopReg(X86Emitter::R15);
  emitter_.EmitPopReg(X86Emitter::R14);
  emitter_.EmitPopReg(X86Emitter::R13);
  emitter_.EmitPopReg(X86Emitter::R12);
  emitter_.EmitPopReg(X86Emitter::RBP);
  emitter_.EmitPopReg(X86Emitter::RBX);
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
  emitter_.EmitMovRegImm64(X86Emitter::RCX, codeIndex);
  if (setResumePc) {
    emitter_.EmitMovRegImm32(X86Emitter::RDX, static_cast<uint32_t>(resumePc));
  }
  emitter_.EmitMovRegImm32(X86Emitter::R8, exitId);
  emitter_.EmitMovRegImm32(X86Emitter::R9, trace_.loopStartPc);
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 32);
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitSideExitHandler));
  emitter_.EmitCallReg(X86Emitter::RAX);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 32);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#else
  // Skip the prologue's alignment gap so the pops below restore exactly what
  // it pushed (same sequence as EmitSideExitStubs).
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
  emitter_.EmitPopReg(X86Emitter::R15);
  emitter_.EmitPopReg(X86Emitter::R14);
  emitter_.EmitPopReg(X86Emitter::R13);
  emitter_.EmitPopReg(X86Emitter::R12);
  emitter_.EmitPopReg(X86Emitter::RBP);
  emitter_.EmitPopReg(X86Emitter::RBX);
  emitter_.EmitMovRegImm64(X86Emitter::RDI, codeIndex);
  if (setResumePc) {
    emitter_.EmitMovRegImm32(X86Emitter::RSI, static_cast<uint32_t>(resumePc));
  }
  emitter_.EmitMovRegImm32(X86Emitter::RDX, exitId);
  emitter_.EmitMovRegImm32(X86Emitter::RCX, trace_.loopStartPc);
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitSideExitHandler));
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
  emitter_.EmitCallReg(X86Emitter::RAX);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#endif
  emitter_.EmitRet();
}

void TraceCompiler::EmitTypeGuard(const IrNode &node, uint32_t exitId) {
  int32_t dataOff = VarDataOffset(node.localIndex);

  X86Emitter::Reg tmpReg = X86Emitter::R11;
  emitter_.EmitMovRegMem(tmpReg, X86Emitter::RBX, dataOff);
  emitter_.EmitShrRegImm8(tmpReg, 48);

  if (node.expectedSlotType == JitSlotFloat) {
    // Float: valid double has top16 < 0xFFF0 (kTagHigh >> 48). The heap-boxed
    // int64 encoding (kTagInt64Box = 0x7FFC) also sits below kTagHigh but is
    // NOT a double - reject it explicitly, otherwise a float-typed local
    // holding a boxed int64 passes the guard and its GcBytes pointer is read
    // as raw double bits.
    uint32_t tagHigh16 = static_cast<uint32_t>(lang::vm::Slot::kTagHigh >> 48);
    emitter_.EmitCmpRegImm32(tmpReg, static_cast<int32_t>(tagHigh16));
    size_t patchOffset = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x03, 0);
    guardPatches_.push_back({patchOffset, exitId});
    emitter_.EmitCmpRegImm32(tmpReg, static_cast<int32_t>(lang::vm::Slot::kTagInt64Box >> 48));
    patchOffset = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x04, 0);  // JE -> side exit
    guardPatches_.push_back({patchOffset, exitId});
  } else if (node.expectedSlotType == JitSlotString) {
    // String: accept BOTH representations - owned heap strings
    // (kTagString) and borrowed intern-pool members (kTagInternedString).
    // Mirrors the arm64 guard; see the note there for the representation-
    // flip rationale.
    emitter_.EmitCmpRegImm32(tmpReg, static_cast<int32_t>(lang::vm::Slot::kTagString >> 48));
    // Internal skip over the second check (back-patched once the second
    // check's size is known; PatchJccOffset computes rel32 from the field
    // start exactly like the guard-patch pass).
    size_t skipOffset = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x04, 0);  // JE over the second check
    emitter_.EmitCmpRegImm32(tmpReg, static_cast<int32_t>(lang::vm::Slot::kTagInternedString >> 48));
    size_t patchOffset = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
    guardPatches_.push_back({patchOffset, exitId});
    // rel32 is measured from the end of its own field (patchOffset + 4) -
    // the same convention the guard-patch pass uses before calling
    // PatchJccOffset, which writes the already-relative displacement.
    emitter_.PatchJccOffset(skipOffset,
                            static_cast<int32_t>(emitter_.CurrentOffset()) - static_cast<int32_t>(skipOffset + 4));
  } else {
    uint64_t expectedTag = JitSlotTypeToNanTag(node.expectedSlotType);
    uint32_t tag16 = static_cast<uint32_t>(expectedTag >> 48);
    emitter_.EmitCmpRegImm32(tmpReg, static_cast<int32_t>(tag16));
    size_t patchOffset = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x05, 0);
    guardPatches_.push_back({patchOffset, exitId});
  }

  if (exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(exitId + 1, 0);
  }
}

void TraceCompiler::EmitIntTagGuard(X86Emitter::Reg rawReg, uint32_t exitId) {
  // rawReg holds a full raw Slot data_ value. Its top 16 bits must be the
  // inline-int tag (kTagInt = 0xFFFC). A heap-boxed int64 (kTagInt64Box =
  // 0x7FFC) or any other representation must deopt so the interpreter
  // re-executes with full Slot semantics. R11 is emitter-reserved (never an
  // IR reg), so rawReg cannot alias it and no save/restore is needed.
  emitter_.EmitMovRegReg(X86Emitter::R11, rawReg);
  emitter_.EmitShrRegImm8(X86Emitter::R11, 48);
  emitter_.EmitCmpRegImm32(X86Emitter::R11, 0xFFFC);
  size_t patchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
  guardPatches_.push_back({patchOffset, exitId});
  if (exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(exitId + 1, 0);
  }
}

void TraceCompiler::EmitCmpDwordMemImm(X86Emitter::Reg base, int32_t disp, int32_t imm) {
  uint8_t mod = 2;
  uint8_t rm = static_cast<uint8_t>(base & 7);
  bool needSib = (rm == 4);
  bool baseExt = (base >= 8);

  if (baseExt) {
    emitter_.EmitByte(0x41);
  }
  emitter_.EmitByte(0x81);
  if (needSib) {
    emitter_.EmitByte(static_cast<uint8_t>((mod << 6) | (7 << 3) | 4));
    emitter_.EmitByte(static_cast<uint8_t>((0 << 6) | (4 << 3) | rm));
  } else {
    emitter_.EmitByte(static_cast<uint8_t>((mod << 6) | (7 << 3) | rm));
  }
  emitter_.EmitDword(static_cast<uint32_t>(disp));
  emitter_.EmitDword(static_cast<uint32_t>(imm));
}

void TraceCompiler::EmitMovDwordMemImm(X86Emitter::Reg base, int32_t disp, int32_t imm) {
  uint8_t mod = 2;
  uint8_t rm = static_cast<uint8_t>(base & 7);
  bool needSib = (rm == 4);
  bool baseExt = (base >= 8);

  if (baseExt) {
    emitter_.EmitByte(0x41);
  }
  emitter_.EmitByte(0xC7);
  if (needSib) {
    emitter_.EmitByte(static_cast<uint8_t>((mod << 6) | (0 << 3) | 4));
    emitter_.EmitByte(static_cast<uint8_t>((0 << 6) | (4 << 3) | rm));
  } else {
    emitter_.EmitByte(static_cast<uint8_t>((mod << 6) | (0 << 3) | rm));
  }
  emitter_.EmitDword(static_cast<uint32_t>(disp));
  emitter_.EmitDword(static_cast<uint32_t>(imm));
}

void TraceCompiler::EmitMovsdXmmMem(X86Emitter::XmmReg dst, X86Emitter::Reg base, int32_t disp) {
  uint8_t mod = 2;
  uint8_t rm = static_cast<uint8_t>(base & 7);
  bool needSib = (rm == 4);
  bool dstExt = (dst >= 8);
  bool baseExt = (base >= 8);

  emitter_.EmitByte(0xF2);
  emitter_.EmitRexW(false, dstExt, false, baseExt);
  emitter_.EmitByte(0x0F);
  emitter_.EmitByte(0x10);
  if (needSib) {
    emitter_.EmitByte(static_cast<uint8_t>((mod << 6) | ((dst & 7) << 3) | 4));
    emitter_.EmitByte(static_cast<uint8_t>((0 << 6) | (4 << 3) | rm));
  } else {
    emitter_.EmitByte(static_cast<uint8_t>((mod << 6) | ((dst & 7) << 3) | rm));
  }
  emitter_.EmitDword(static_cast<uint32_t>(disp));
}

void TraceCompiler::EmitMovsdMemXmm(X86Emitter::Reg base, int32_t disp, X86Emitter::XmmReg src) {
  uint8_t mod = 2;
  uint8_t rm = static_cast<uint8_t>(base & 7);
  bool needSib = (rm == 4);
  bool srcExt = (src >= 8);
  bool baseExt = (base >= 8);

  emitter_.EmitByte(0xF2);
  emitter_.EmitRexW(false, srcExt, false, baseExt);
  emitter_.EmitByte(0x0F);
  emitter_.EmitByte(0x11);
  if (needSib) {
    emitter_.EmitByte(static_cast<uint8_t>((mod << 6) | ((src & 7) << 3) | 4));
    emitter_.EmitByte(static_cast<uint8_t>((0 << 6) | (4 << 3) | rm));
  } else {
    emitter_.EmitByte(static_cast<uint8_t>((mod << 6) | ((src & 7) << 3) | rm));
  }
  emitter_.EmitDword(static_cast<uint32_t>(disp));
}

void TraceCompiler::CompileNode(const IrNode &node, size_t nodeIndex) {
  IrRef result(nodeIndex, node.resultType);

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

void TraceCompiler::CompileLoadConstInt(const IrNode &node, IrRef result) {
  // Folded into a consumer's immediate operand: no register materialized.
  if (CanFoldConstInt(result)) {
    return;
  }
  X86Emitter::Reg dst = AllocGpReg(result);
  int64_t val = node.constIntVal;
  if (val >= 0 && val <= INT32_MAX) {
    emitter_.EmitMovRegImm32(dst, static_cast<uint32_t>(val));
  } else {
    emitter_.EmitMovRegImm64(dst, static_cast<uint64_t>(val));
  }
}

void TraceCompiler::CompileLoadConstVoid(const IrNode &node, IrRef result) {
  // Dead placeholder (popped by PopTop): nothing will ever read a register
  // for it - skip instead of burning a GP register slot per dead void call.
  if (lastUseGp_.find(result.id) == lastUseGp_.end()) {
    return;
  }
  // A void-slot constant (kTagMisc|kSubVoid raw bits) - the placeholder a
  // void method's result pushes. Materialized only when actually consumed.
  X86Emitter::Reg dst = AllocGpReg(result);
  emitter_.EmitMovRegImm64(dst, static_cast<uint64_t>(node.constIntVal));
}

void TraceCompiler::CompileLoadConstFloat(const IrNode &node, IrRef result) {
  X86Emitter::XmmReg dst = AllocXmmReg(result);
  uint64_t bits;
  memcpy(&bits, &node.constFloatVal, sizeof(bits));
  emitter_.EmitMovRegImm64(X86Emitter::R11, bits);
  emitter_.EmitPushReg(X86Emitter::R11);
  EmitMovsdXmmMem(dst, X86Emitter::RSP, 0);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
}

void TraceCompiler::CompileLoadLocal(const IrNode &node, IrRef result) {
  int32_t dataOff = VarDataOffset(node.localIndex);

  if (node.resultType == IR_INT) {
    X86Emitter::Reg dst = AllocGpReg(result);
    emitter_.EmitMovRegMem(dst, X86Emitter::RBX, dataOff);
    emitter_.EmitShlRegImm8(dst, 16);
    emitter_.EmitSarRegImm8(dst, 16);
  } else if (node.resultType == IR_PTR) {
    X86Emitter::Reg dst = AllocGpReg(result);
    emitter_.EmitMovRegMem(dst, X86Emitter::RBX, dataOff);
    emitter_.EmitPushReg(X86Emitter::R11);
    emitter_.EmitMovRegImm64(X86Emitter::R11, lang::vm::Slot::kPtrMask);
    emitter_.EmitAndRegReg(dst, X86Emitter::R11);
    emitter_.EmitPopReg(X86Emitter::R11);
  } else if (node.resultType == IR_STRING_SLOT) {
    emitter_.EmitMovRegMem(AllocGpReg(result), X86Emitter::RBX, dataOff);
  } else if (node.resultType == IR_BOOL) {
    X86Emitter::Reg dst = AllocGpReg(result);
    emitter_.EmitMovRegMem(dst, X86Emitter::RBX, dataOff);
    emitter_.EmitMovRegImm64(
      X86Emitter::R11,
      (static_cast<uint64_t>(lang::vm::Slot::kSubBoolTrue) << lang::vm::Slot::kSubTagShift) | lang::vm::Slot::kTagMisc);
    emitter_.EmitCmpRegReg(dst, X86Emitter::R11);
    emitter_.EmitMovRegImm32(dst, 1);
    emitter_.EmitJcc(0x04, 7);
    emitter_.EmitMovRegImm32(dst, 0);
  } else if (node.resultType == IR_FLOAT) {
    X86Emitter::XmmReg dst = AllocXmmReg(result);
    EmitMovsdXmmMem(dst, X86Emitter::RBX, dataOff);
  }
}

void TraceCompiler::CompileStoreLocal(const IrNode &node) {
  int32_t dataOff = VarDataOffset(node.localIndex);

  if (node.operandA.type == IR_INT) {
    X86Emitter::Reg src = GetGpReg(node.operandA);
    // Int47 range check: shl 16 + sar 16 sign-extends the low 48 bits; if the
    // round-trip is not the identity, the value is outside the inline Int47
    // range [-2^47, 2^47-1]. Side exit so the interpreter re-executes the
    // instruction with full Slot::Int semantics (heap-boxed representation).
    // Every IR_INT store carries an overflow exitId (assigned by the recorder).
    // R11 is emitter-reserved (never an IR reg), so no save/restore needed.
    if (node.exitId != 0) {
      emitter_.EmitMovRegReg(X86Emitter::R11, src);
      emitter_.EmitShlRegImm8(X86Emitter::R11, 16);
      emitter_.EmitSarRegImm8(X86Emitter::R11, 16);
      emitter_.EmitCmpRegReg(X86Emitter::R11, src);
      size_t patchOffset = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
      guardPatches_.push_back({patchOffset, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
      // On overflow the stub commits the boxed store before resuming the
      // interpreter (the exit pc is past the store - see StoreCommitInfo).
      storeCommits_.push_back({node.exitId, static_cast<uint8_t>(src), node.localIndex});
    } else {
      emitter_.EmitMovRegReg(X86Emitter::R11, src);
    }
    // Zero-extend low 48 bits, then OR with kTagInt (R15 = hoisted constant).
    emitter_.EmitShlRegImm8(X86Emitter::R11, 16);
    emitter_.EmitShrRegImm8(X86Emitter::R11, 16);
    emitter_.EmitOrRegReg(X86Emitter::R11, X86Emitter::R15);
    emitter_.EmitMovMemReg(X86Emitter::RBX, dataOff, X86Emitter::R11);
  } else if (node.operandA.type == IR_PTR || node.operandA.type == IR_STRING_SLOT) {
    X86Emitter::Reg src = GetGpReg(node.operandA);
    // Borrowed intern-char provenance (this trace's own string subscript):
    // the pointer is a permanent intern-pool member - build the
    // kTagInternedString slot directly, with NO refcount adoption (adopting
    // would treat the borrowed pointer as an owned reference).
    if (node.operandA.id < trace_.nodes.size() && trace_.nodes[node.operandA.id].opcode == IR_LOAD_SUBSCRIPT_STRING) {
      X86Emitter::Reg scratchReg = src == X86Emitter::R11 ? X86Emitter::R10 : X86Emitter::R11;
      emitter_.EmitPushReg(scratchReg);
      emitter_.EmitMovRegImm64(scratchReg, lang::vm::Slot::kTagInternedString);
      emitter_.EmitOrRegReg(scratchReg, src);
      emitter_.EmitMovMemReg(X86Emitter::RBX, dataOff, scratchReg);
      emitter_.EmitPopReg(scratchReg);
      return;
    }
    // Route the store through the runtime helper: the raw bits must arrive in
    // the var owning their implied reference (the var's Slot teardown releases
    // them), so the helper adopts before storing. Same call convention as
    // CompileCallMethodRuntime: spill the caller-saved set, set up SysV/Win64
    // args, call, restore. RBX (vars base) and RBP/R12/R14/R15 are
    // callee-saved and survive; R11/R10 are compiler-reserved scratch.
    emitter_.EmitPushReg(X86Emitter::RAX);
    emitter_.EmitPushReg(X86Emitter::RCX);
    emitter_.EmitPushReg(X86Emitter::RDX);
    emitter_.EmitPushReg(X86Emitter::RSI);
    emitter_.EmitPushReg(X86Emitter::RDI);
    emitter_.EmitPushReg(X86Emitter::R8);
    emitter_.EmitPushReg(X86Emitter::R9);
    emitter_.EmitPushReg(X86Emitter::R10);
    emitter_.EmitPushReg(X86Emitter::R11);
    // Tag the raw pointer (kTagObject | ptr) - R10/R11 are scratch.
    emitter_.EmitMovRegReg(X86Emitter::R11, src);
    if (node.operandA.type == IR_PTR) {
      emitter_.EmitMovRegImm64(X86Emitter::R10, lang::vm::Slot::kTagObject);
      emitter_.EmitOrRegReg(X86Emitter::R11, X86Emitter::R10);
    }
#ifdef _WIN32
    // 9 pushes (72 B leaves rsp 8 mod 16) + shadow space (32 B) + 8 keeps the call
    // site 16-byte aligned; Win64 args: RCX = dst, RDX = raw.
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 40);
    emitter_.EmitMovRegReg(X86Emitter::RCX, X86Emitter::RBX);
    emitter_.EmitAddRegImm32(X86Emitter::RCX, dataOff);
    emitter_.EmitMovRegReg(X86Emitter::RDX, X86Emitter::R11);
#else
    // 9 pushes leave rsp 8 mod 16; +8 keeps the call site 16-byte aligned.
    // SysV args: RDI = dst, RSI = raw.
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
    emitter_.EmitMovRegReg(X86Emitter::RDI, X86Emitter::RBX);
    emitter_.EmitAddRegImm32(X86Emitter::RDI, dataOff);
    emitter_.EmitMovRegReg(X86Emitter::RSI, X86Emitter::R11);
#endif
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(LangJitStoreSlotRaw));
    emitter_.EmitCallReg(X86Emitter::RAX);
#ifdef _WIN32
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 40);
#else
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#endif
    emitter_.EmitPopReg(X86Emitter::R11);
    emitter_.EmitPopReg(X86Emitter::R10);
    emitter_.EmitPopReg(X86Emitter::R9);
    emitter_.EmitPopReg(X86Emitter::R8);
    emitter_.EmitPopReg(X86Emitter::RDI);
    emitter_.EmitPopReg(X86Emitter::RSI);
    emitter_.EmitPopReg(X86Emitter::RDX);
    emitter_.EmitPopReg(X86Emitter::RCX);
    emitter_.EmitPopReg(X86Emitter::RAX);
  } else if (node.operandA.type == IR_BOOL) {
    X86Emitter::Reg src = GetGpReg(node.operandA);
    emitter_.EmitCmpRegImm32(src, 0);
    emitter_.EmitJcc(0x04, 22);
    emitter_.EmitMovRegImm64(X86Emitter::R11, lang::vm::Slot::Bool(true).data_);
    emitter_.EmitMovMemReg(X86Emitter::RBX, dataOff, X86Emitter::R11);
    emitter_.EmitJmp(17);
    emitter_.EmitMovRegImm64(X86Emitter::R11, lang::vm::Slot::Bool(false).data_);
    emitter_.EmitMovMemReg(X86Emitter::RBX, dataOff, X86Emitter::R11);
  } else if (node.operandA.type == IR_FLOAT) {
    X86Emitter::XmmReg src = GetXmmReg(node.operandA);
    EmitMovsdMemXmm(X86Emitter::RBX, dataOff, src);
  } else if (node.operandA.type == IR_VOID) {
    // A consumed void result (x = obj.VoidMethod()): the ref holds the full
    // raw void-slot bits - store them unmodified, matching the interpreter.
    X86Emitter::Reg src = GetGpReg(node.operandA);
    emitter_.EmitMovMemReg(X86Emitter::RBX, dataOff, src);
  }
}

void TraceCompiler::CompileAddInt(const IrNode &node, IrRef result) {
  // Immediate-operand fold: `add dst, imm32` avoids materializing the constant
  // into a register. Flag semantics match the register form, so a following
  // GUARD_NO_OVERFLOW (JO) stays correct.
  if (CanFoldConstInt(node.operandB)) {
    X86Emitter::Reg dst = AllocGpReg(result);
    X86Emitter::Reg srcA = GetGpReg(node.operandA);
    if (dst != srcA) {
      emitter_.EmitMovRegReg(dst, srcA);
    }
    emitter_.EmitAddRegImm32(dst, static_cast<int32_t>(trace_.nodes[node.operandB.id].constIntVal));
    return;
  }
  if (CanFoldConstInt(node.operandA)) {  // addition is commutative
    X86Emitter::Reg dst = AllocGpReg(result);
    X86Emitter::Reg srcB = GetGpReg(node.operandB);
    if (dst != srcB) {
      emitter_.EmitMovRegReg(dst, srcB);
    }
    emitter_.EmitAddRegImm32(dst, static_cast<int32_t>(trace_.nodes[node.operandA.id].constIntVal));
    return;
  }
  X86Emitter::Reg dst = AllocGpReg(result);
  X86Emitter::Reg srcA = GetGpReg(node.operandA);
  X86Emitter::Reg srcB = GetGpReg(node.operandB);
  if (dst != srcA) {
    emitter_.EmitMovRegReg(dst, srcA);
  }
  emitter_.EmitAddRegReg(dst, srcB);
}

void TraceCompiler::CompileSubInt(const IrNode &node, IrRef result) {
  // Immediate-operand fold (flag semantics match the register form).
  if (CanFoldConstInt(node.operandB)) {
    X86Emitter::Reg dst = AllocGpReg(result);
    X86Emitter::Reg srcA = GetGpReg(node.operandA);
    if (dst != srcA) {
      emitter_.EmitMovRegReg(dst, srcA);
    }
    emitter_.EmitSubRegImm32(dst, static_cast<int32_t>(trace_.nodes[node.operandB.id].constIntVal));
    return;
  }
  X86Emitter::Reg dst = AllocGpReg(result);
  X86Emitter::Reg srcA = GetGpReg(node.operandA);
  X86Emitter::Reg srcB = GetGpReg(node.operandB);
  if (dst != srcA) {
    emitter_.EmitMovRegReg(dst, srcA);
  }
  emitter_.EmitSubRegReg(dst, srcB);
}

void TraceCompiler::CompileMulInt(const IrNode &node, IrRef result) {
  // Immediate-operand fold. A power-of-two constant becomes `shl`, which is
  // bit-identical to imul in the low 64 bits (defined wraparound) - but only
  // when no GUARD_NO_OVERFLOW follows: imul defines CF/OF on overflow, while
  // OF after `shl` by more than 1 is undefined, so the guard must not observe
  // a shl. The 3-operand imul-immediate form keeps identical flag semantics.
  bool nextIsOverflowGuard =
    result.id + 1 < trace_.nodes.size() && trace_.nodes[result.id + 1].opcode == IR_GUARD_NO_OVERFLOW;
  if (CanFoldConstInt(node.operandB) || CanFoldConstInt(node.operandA)) {
    bool bFold = CanFoldConstInt(node.operandB);
    IrRef constRef = bFold ? node.operandB : node.operandA;
    IrRef valRef = bFold ? node.operandA : node.operandB;
    ssize_t c = trace_.nodes[constRef.id].constIntVal;
    X86Emitter::Reg dst = AllocGpReg(result);
    X86Emitter::Reg src = GetGpReg(valRef);
    if (dst != src) {
      emitter_.EmitMovRegReg(dst, src);
    }
    if (!nextIsOverflowGuard && c > 0 && (c & (c - 1)) == 0) {
      uint8_t shift = 0;
      uint64_t v = static_cast<uint64_t>(c);
      while ((v & 1) == 0) {
        v >>= 1;
        ++shift;
      }
      emitter_.EmitShlRegImm8(dst, shift);
    } else {
      emitter_.EmitImulRegImm32(dst, static_cast<int32_t>(c));
    }
    return;
  }
  X86Emitter::Reg dst = AllocGpReg(result);
  X86Emitter::Reg srcA = GetGpReg(node.operandA);
  X86Emitter::Reg srcB = GetGpReg(node.operandB);
  if (dst != srcA) {
    emitter_.EmitMovRegReg(dst, srcA);
  }
  emitter_.EmitImulRegReg(dst, srcB);
}

static int32_t SavedDivRegOffset(X86Emitter::Reg reg) {
  switch (reg) {
    case X86Emitter::RDX:
      return 0;
    case X86Emitter::RAX:
      return 8;
    default:
      return -1;
  }
}

void TraceCompiler::CompileModInt(const IrNode &node, IrRef result) {
  X86Emitter::Reg dst = AllocGpReg(result);
  X86Emitter::Reg srcA = GetGpReg(node.operandA);
  X86Emitter::Reg srcB = GetGpReg(node.operandB);

  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  int32_t dividendOffset = SavedDivRegOffset(srcA);
  if (dividendOffset >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RAX, X86Emitter::RSP, dividendOffset);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RAX, srcA);
  }
  int32_t divisorOffset = SavedDivRegOffset(srcB);
  if (divisorOffset >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::RSP, divisorOffset);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::R11, srcB);
  }

  emitter_.EmitByte(0x48);
  emitter_.EmitByte(0x99);
  emitter_.EmitIdivReg(X86Emitter::R11);

  if (dst == X86Emitter::RAX) {
    emitter_.EmitMovMemReg(X86Emitter::RSP, 8, X86Emitter::RDX);
  } else if (dst == X86Emitter::RDX) {
    emitter_.EmitMovMemReg(X86Emitter::RSP, 0, X86Emitter::RDX);
  } else {
    emitter_.EmitMovRegReg(dst, X86Emitter::RDX);
  }
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RAX);
}

void TraceCompiler::CompileNegInt(const IrNode &node, IrRef result) {
  X86Emitter::Reg dst = AllocGpReg(result);
  X86Emitter::Reg src = GetGpReg(node.operandA);
  if (dst != src) {
    emitter_.EmitMovRegReg(dst, src);
  }
  EmitNegReg(dst);
}

void TraceCompiler::EmitNegReg(X86Emitter::Reg reg) {
  bool regExt = (reg >= 8);
  emitter_.EmitRexW(true, false, false, regExt);
  emitter_.EmitByte(0xF7);
  emitter_.EmitByte(static_cast<uint8_t>((3 << 6) | (3 << 3) | (reg & 7)));
}

void TraceCompiler::CompileAddFloat(const IrNode &node, IrRef result) {
  X86Emitter::XmmReg dst = AllocXmmReg(result);
  X86Emitter::XmmReg srcA = GetXmmReg(node.operandA);
  X86Emitter::XmmReg srcB = GetXmmReg(node.operandB);
  if (dst != srcA) {
    emitter_.EmitMovsdXmmXmm(dst, srcA);
  }
  emitter_.EmitAddsdXmmXmm(dst, srcB);
}

void TraceCompiler::CompileSubFloat(const IrNode &node, IrRef result) {
  X86Emitter::XmmReg dst = AllocXmmReg(result);
  X86Emitter::XmmReg srcA = GetXmmReg(node.operandA);
  X86Emitter::XmmReg srcB = GetXmmReg(node.operandB);
  if (dst != srcA) {
    emitter_.EmitMovsdXmmXmm(dst, srcA);
  }
  emitter_.EmitSubsdXmmXmm(dst, srcB);
}

void TraceCompiler::CompileMulFloat(const IrNode &node, IrRef result) {
  X86Emitter::XmmReg dst = AllocXmmReg(result);
  X86Emitter::XmmReg srcA = GetXmmReg(node.operandA);
  X86Emitter::XmmReg srcB = GetXmmReg(node.operandB);
  if (dst != srcA) {
    emitter_.EmitMovsdXmmXmm(dst, srcA);
  }
  emitter_.EmitMulsdXmmXmm(dst, srcB);
}

void TraceCompiler::CompileDivFloat(const IrNode &node, IrRef result) {
  X86Emitter::XmmReg dst = AllocXmmReg(result);
  X86Emitter::XmmReg srcA = GetXmmReg(node.operandA);
  X86Emitter::XmmReg srcB = GetXmmReg(node.operandB);
  if (dst != srcA) {
    emitter_.EmitMovsdXmmXmm(dst, srcA);
  }
  emitter_.EmitDivsdXmmXmm(dst, srcB);
}

void TraceCompiler::CompileModFloat(const IrNode &node, IrRef result) {
  X86Emitter::XmmReg dst = AllocXmmReg(result);
  X86Emitter::XmmReg srcA = GetXmmReg(node.operandA);
  X86Emitter::XmmReg srcB = GetXmmReg(node.operandB);
  X86Emitter::XmmReg quotTmp = X86Emitter::XMM6;
  X86Emitter::XmmReg truncQuot = X86Emitter::XMM7;

  // Save XMM6, XMM7 on stack (callee-saved on Windows x64)
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 16);
  EmitMovsdMemXmm(X86Emitter::RSP, 8, quotTmp);
  EmitMovsdMemXmm(X86Emitter::RSP, 0, truncQuot);

  emitter_.EmitMovsdXmmXmm(quotTmp, srcA);
  emitter_.EmitDivsdXmmXmm(quotTmp, srcB);
  emitter_.EmitCvttsd2siRegXmm(X86Emitter::RAX, quotTmp);
  emitter_.EmitCvtsi2sdXmmReg(truncQuot, X86Emitter::RAX);
  emitter_.EmitMulsdXmmXmm(truncQuot, srcB);
  if (dst != srcA) {
    emitter_.EmitMovsdXmmXmm(dst, srcA);
  }
  emitter_.EmitSubsdXmmXmm(dst, truncQuot);

  // Restore XMM6, XMM7
  EmitMovsdXmmMem(quotTmp, X86Emitter::RSP, 8);
  EmitMovsdXmmMem(truncQuot, X86Emitter::RSP, 0);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 16);
}

void TraceCompiler::CompileNegFloat(const IrNode &node, IrRef result) {
  X86Emitter::XmmReg dst = AllocXmmReg(result);
  X86Emitter::XmmReg src = GetXmmReg(node.operandA);
  X86Emitter::XmmReg signTmp = X86Emitter::XMM6;

  // Save XMM6 on stack (callee-saved on Windows x64)
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
  EmitMovsdMemXmm(X86Emitter::RSP, 0, signTmp);

  if (dst != src) {
    emitter_.EmitMovsdXmmXmm(dst, src);
  }
  uint64_t signMask = 0x8000000000000000ULL;
  emitter_.EmitMovRegImm64(X86Emitter::R11, signMask);
  emitter_.EmitPushReg(X86Emitter::R11);
  EmitMovsdXmmMem(signTmp, X86Emitter::RSP, 0);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
  EmitXorpdXmmXmm(dst, signTmp);

  // Restore XMM6
  EmitMovsdXmmMem(signTmp, X86Emitter::RSP, 0);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
}

void TraceCompiler::EmitXorpdXmmXmm(X86Emitter::XmmReg dst, X86Emitter::XmmReg src) {
  bool dstExt = (dst >= 8);
  bool srcExt = (src >= 8);
  emitter_.EmitByte(0x66);
  emitter_.EmitRexW(false, dstExt, false, srcExt);
  emitter_.EmitByte(0x0F);
  emitter_.EmitByte(0x57);
  emitter_.EmitByte(static_cast<uint8_t>((3 << 6) | ((dst & 7) << 3) | (src & 7)));
}

void TraceCompiler::CompileIntToFloat(const IrNode &node, IrRef result) {
  X86Emitter::XmmReg dst = AllocXmmReg(result);
  X86Emitter::Reg src = GetGpReg(node.operandA);
  emitter_.EmitCvtsi2sdXmmReg(dst, src);
}

void TraceCompiler::CompileFloatToInt(const IrNode &node, IrRef result) {
  X86Emitter::Reg dst = AllocGpReg(result);
  X86Emitter::XmmReg src = GetXmmReg(node.operandA);
  emitter_.EmitCvttsd2siRegXmm(dst, src);
}

static uint8_t IntCmpToSetcc(IrOpcode cmpOp) {
  switch (cmpOp) {
    case IR_CMP_LT_INT:
      return 0x9C;
    case IR_CMP_LE_INT:
      return 0x9E;
    case IR_CMP_EQ_INT:
      return 0x94;
    case IR_CMP_NE_INT:
      return 0x95;
    case IR_CMP_GT_INT:
      return 0x9F;
    case IR_CMP_GE_INT:
      return 0x9D;
    default:
      return 0x94;
  }
}

static uint8_t FloatCmpToSetcc(IrOpcode cmpOp) {
  switch (cmpOp) {
    case IR_CMP_LT_FLOAT:
      return 0x92;
    case IR_CMP_LE_FLOAT:
      return 0x96;
    case IR_CMP_EQ_FLOAT:
      return 0x94;
    case IR_CMP_NE_FLOAT:
      return 0x95;
    case IR_CMP_GT_FLOAT:
      return 0x97;
    case IR_CMP_GE_FLOAT:
      return 0x93;
    default:
      return 0x94;
  }
}

void TraceCompiler::EmitSetcc(X86Emitter::Reg dst, uint8_t opcode) {
  if (dst >= 8) {
    abort();
  }
  emitter_.EmitByte(0x0F);
  emitter_.EmitByte(opcode);
  emitter_.EmitByte(static_cast<uint8_t>((3 << 6) | (0 << 3) | (dst & 7)));
}

void TraceCompiler::CompileCmpInt(IrOpcode cmpOp, const IrNode &node, IrRef result) {
  X86Emitter::Reg dst = AllocGpReg(result);
  X86Emitter::Reg srcA = GetGpReg(node.operandA);
  X86Emitter::Reg srcB = GetGpReg(node.operandB);

  emitter_.EmitCmpRegReg(srcA, srcB);
  emitter_.EmitXorRegReg(dst, dst);
  EmitSetcc(dst, IntCmpToSetcc(cmpOp));
}

void TraceCompiler::CompileCmpFloat(IrOpcode cmpOp, const IrNode &node, IrRef result) {
  X86Emitter::Reg dst = AllocGpReg(result);
  X86Emitter::XmmReg srcA = GetXmmReg(node.operandA);
  X86Emitter::XmmReg srcB = GetXmmReg(node.operandB);

  emitter_.EmitUcomisdXmmXmm(srcA, srcB);
  emitter_.EmitXorRegReg(dst, dst);
  EmitSetcc(dst, FloatCmpToSetcc(cmpOp));
}

static uint8_t CmpOpToJccInverted(IrOpcode cmpOp) {
  switch (cmpOp) {
    case IR_CMP_LT_INT:
    case IR_CMP_LT_FLOAT:
      return 0x0D;
    case IR_CMP_LE_INT:
    case IR_CMP_LE_FLOAT:
      return 0x07;
    case IR_CMP_EQ_INT:
    case IR_CMP_EQ_FLOAT:
      return 0x05;
    case IR_CMP_NE_INT:
    case IR_CMP_NE_FLOAT:
      return 0x04;
    case IR_CMP_GT_INT:
    case IR_CMP_GT_FLOAT:
      return 0x06;
    case IR_CMP_GE_INT:
    case IR_CMP_GE_FLOAT:
      return 0x0C;
    default:
      return 0x05;
  }
}

void TraceCompiler::CompileGuardCmp(const IrNode &node) {
  IrOpcode cmpOp = static_cast<IrOpcode>(node.guardId);
  uint8_t invertedCond = CmpOpToJccInverted(cmpOp);

  if (node.operandA.type == IR_INT) {
    X86Emitter::Reg srcA = GetGpReg(node.operandA);
    X86Emitter::Reg srcB = GetGpReg(node.operandB);
    emitter_.EmitCmpRegReg(srcA, srcB);
  } else if (node.operandA.type == IR_FLOAT) {
    X86Emitter::XmmReg srcA = GetXmmReg(node.operandA);
    X86Emitter::XmmReg srcB = GetXmmReg(node.operandB);
    emitter_.EmitUcomisdXmmXmm(srcA, srcB);
  } else if (node.operandA.type == IR_PTR || node.operandA.type == IR_BOOL || node.operandA.type == IR_STRING_SLOT) {
    // Interned-pointer equality guards (the string-subscript guard family
    // compares interned char/const-string pointers), bool compares, and
    // string-local slot-bits compares (the plain-local string equality
    // specialization loads the full slot bits and guards the tag first):
    // full 64-bit GP compares, mirroring the arm64 backend's handling.
    // Without a real compare the Jcc below reads whatever flags the
    // preceding instructions left behind and the guard never (or always)
    // fires - silent wrong values.
    X86Emitter::Reg srcA = GetGpReg(node.operandA);
    X86Emitter::Reg srcB = GetGpReg(node.operandB);
    emitter_.EmitCmpRegReg(srcA, srcB);
  }

  size_t patchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(invertedCond, 0);
  guardPatches_.push_back({patchOffset, node.exitId});

  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }
}

void TraceCompiler::CompileGuardNoOverflow(const IrNode &node) {
  size_t patchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x00, 0);
  guardPatches_.push_back({patchOffset, node.exitId});

  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }
}

void TraceCompiler::CompileJump(const IrNode &node) {
  loopBackPatchOffset_ = emitter_.CurrentOffset() + 1;
  emitter_.EmitJmp(0);
}

void TraceCompiler::CompileSideExit(const IrNode &node) {
  size_t exitId = node.exitId;
  if (exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(exitId + 1, 0);
  }
  sideExitOffsets_[exitId] = emitter_.CurrentOffset();
}

void TraceCompiler::CompileCallRuntime(const IrNode &node) {
#ifdef _WIN32
  emitter_.EmitMovRegImm64(X86Emitter::RCX, node.constIntVal);
  emitter_.EmitMovRegImm64(X86Emitter::RDX, static_cast<uint64_t>(node.srcCodeIndex));
  emitter_.EmitMovRegImm32(X86Emitter::R8, node.srcPc);
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 32);
  emitter_.EmitCallReg(X86Emitter::RAX);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 32);
#else
  emitter_.EmitMovRegImm64(X86Emitter::RDI, node.constIntVal);
  emitter_.EmitMovRegImm64(X86Emitter::RSI, static_cast<uint64_t>(node.srcCodeIndex));
  emitter_.EmitMovRegImm32(X86Emitter::RDX, node.srcPc);
  emitter_.EmitCallReg(X86Emitter::RAX);
#endif
}

void TraceCompiler::CompileCallMethodRuntime(const IrNode &node, IrRef result) {
  // Save caller-saved registers
  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::RSI);
  emitter_.EmitPushReg(X86Emitter::RDI);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  emitter_.EmitPushReg(X86Emitter::R10);
  emitter_.EmitPushReg(X86Emitter::R11);

  // Reserve Win64 shadow space (32 B), a status slot (8 B), the argv buffer
  // (argCount * 8 B) and a result slot (8 B). The reserved amount is kept
  // ≡ 8 (mod 16) so the call target's rsp stays 16-byte aligned (the 9 pushes
  // above already reduced rsp by 72 ≡ 8 mod 16).
  uint32_t argCount = node.localIndex;
  // Both ABIs keep the status slot at 0x20 (Win64 also passes resumePc at
  // 0x28) and start the argv buffer at 0x30. SysV passes everything else in
  // registers, but the result staging below writes [rsp + reserved - 8],
  // which lands ON the status slot when argCount == 0 and argvBase is 0x28
  // (reserved == 0x28): the returned slot bits overwrite the status dword,
  // the post-call status check reads them as a failure, and the trace
  // side-exits to the loop head - replaying the committed loop body once
  // per fallback call (observed as an accumulator applied twice under a
  // zero-argument method call). Starting argv at 0x30 keeps the staged
  // result at argv[n-1] (a dead post-call slot) or above the status slot
  // for argCount == 0. The reserved amount stays congruent to 8 modulo 16
  // (the 9 pushes above already reduced rsp by 72, i.e. 8 mod 16).
  uint32_t argvBase = 0x30;
  uint32_t reserved = argvBase + argCount * 8;
  if (reserved % 16 == 0) {
    reserved += 8;
  }
  emitter_.EmitSubRegImm32(X86Emitter::RSP, reserved);

  // JitCallMethodRuntime(objPtr, methodNameId, argCount, argValuesPtr, status)
  // Linux SysV:  RDI=objPtr, RSI=methodNameId, RDX=argCount, RCX=argValuesPtr, R8=status
  // Win64:       RCX=objPtr, RDX=methodNameId, R8=argCount,  R9=argValuesPtr,  [rsp+0x20]=status
  // The boxing below clobbers RAX/R11 (box scratch). Any live arg/obj value
  // living in a caller-saved register was already pushed at stub entry, so it
  // is re-read from its stable push slot ([rsp + reserved + idx*8]) rather than
  // from the possibly-clobbered register. Callee-saved values (RBP/R12/R14/R15)
  // are untouched by boxing, so they are read straight from their register.
  auto PushSlotOff = [reserved](X86Emitter::Reg reg) -> int32_t {
    int32_t idx;
    switch (reg) {
      case X86Emitter::RAX:
        idx = 8;
        break;
      case X86Emitter::RCX:
        idx = 7;
        break;
      case X86Emitter::RDX:
        idx = 6;
        break;
      case X86Emitter::RSI:
        idx = 5;
        break;
      case X86Emitter::RDI:
        idx = 4;
        break;
      case X86Emitter::R8:
        idx = 3;
        break;
      case X86Emitter::R9:
        idx = 2;
        break;
      case X86Emitter::R10:
        idx = 1;
        break;
      case X86Emitter::R11:
        idx = 0;
        break;
      default:
        return -1;  // not caller-saved; live value stays in the register
    }
    return static_cast<int32_t>(reserved) + idx * 8;
  };

  // Load objPtr into the arg register. The receiver ref can be a fallback
  // call's raw result (IR_VOID slot bits with the kTagObject tag still on):
  // a chained call like a.Make().Use() feeds this register straight into
  // JitCallMethodRuntime, which dereferences it as Object* - strip the tag
  // at the load. The box loop below only clobbers RAX/R11, so RCX/RDI stays
  // valid.
  X86Emitter::Reg objReg = GetGpReg(node.operandA);
  int32_t objSlotOff = PushSlotOff(objReg);
#ifdef _WIN32
  StageObjectArg(X86Emitter::RCX, objReg, objSlotOff);
#else
  StageObjectArg(X86Emitter::RDI, objReg, objSlotOff);
#endif

  // Spill each argument value to the argv buffer as a raw NaN-boxed Slot
  // data_ value at [rsp + argvBase + i*8].
  for (size_t i = 0; i < node.argRefs.size(); ++i) {
    const IrRef &arg = node.argRefs[i];
    int32_t argOff = static_cast<int32_t>(argvBase) + static_cast<int32_t>(i) * 8;
    if (arg.type == IR_FLOAT) {
      X86Emitter::XmmReg xmm = GetXmmReg(arg);
      EmitMovsdMemXmm(X86Emitter::RSP, argOff, xmm);
    } else {
      X86Emitter::Reg src = GetGpReg(arg);
      int32_t slotOff = PushSlotOff(src);
      if (slotOff >= 0) {
        emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::RSP, slotOff);
      } else {
        emitter_.EmitMovRegReg(X86Emitter::R11, src);
      }
      if (arg.type == IR_INT) {
        // Int47 range check (same round-trip trick as CompileStoreLocal): a
        // spilled argument that exceeds the inline Int47 range would be
        // silently truncated by the shl/shr packing below. Side exit so the
        // interpreter re-executes the call with full Slot::Int semantics.
        // R10 is emitter-reserved scratch (never an IR reg).
        emitter_.EmitMovRegReg(X86Emitter::R10, X86Emitter::R11);
        emitter_.EmitShlRegImm8(X86Emitter::R10, 16);
        emitter_.EmitSarRegImm8(X86Emitter::R10, 16);
        emitter_.EmitCmpRegReg(X86Emitter::R10, X86Emitter::R11);
        size_t rangePatchOffset = emitter_.CurrentOffset() + 2;
        emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
        guardPatches_.push_back({rangePatchOffset, node.exitId});
        // The check fires mid-call-setup: the 9 caller-saved pushes and the
        // argv/status frame (reserved) are still on the stack - the
        // side-exit stub must discard them before its register pops.
        exitStackFixup_[node.exitId] = 9 * 8 + reserved;
        if (node.exitId >= sideExitOffsets_.size()) {
          sideExitOffsets_.resize(node.exitId + 1, 0);
        }
        emitter_.EmitShlRegImm8(X86Emitter::R11, 16);
        emitter_.EmitShrRegImm8(X86Emitter::R11, 16);
        emitter_.EmitMovRegImm64(X86Emitter::R10, lang::vm::Slot::kTagInt);
        emitter_.EmitOrRegReg(X86Emitter::R11, X86Emitter::R10);
      } else if (arg.type == IR_PTR) {
        emitter_.EmitMovRegImm64(X86Emitter::R10, lang::vm::Slot::kTagObject);
        emitter_.EmitOrRegReg(X86Emitter::R11, X86Emitter::R10);
      } else if (arg.type == IR_BOOL) {
        // Add to the false encoding because its base already has bit 44 set.
        emitter_.EmitShlRegImm8(X86Emitter::R11, 44);
        emitter_.EmitMovRegImm64(X86Emitter::R10, 3ULL << 44);
        emitter_.EmitAddRegReg(X86Emitter::R11, X86Emitter::R10);
        emitter_.EmitMovRegImm64(X86Emitter::R10, lang::vm::Slot::kTagMisc);
        emitter_.EmitOrRegReg(X86Emitter::R11, X86Emitter::R10);
      }
      emitter_.EmitMovMemReg(X86Emitter::RSP, argOff, X86Emitter::R11);
    }
  }

  // Set up remaining call arguments. The status slot at [rsp+0x20] is separate
  // from the result slot (argvBase 0x30 keeps the staged result off it even
  // for argCount == 0), so the status stays readable after the call.
  // resumePc = the call's post-call pc (6th helper argument): the park path
  // points the traced frame there so the interpreter continues after the call
  // instead of replaying the committed loop-head window.
#ifdef _WIN32
  emitter_.EmitMovRegImm64(X86Emitter::RDX, static_cast<uint64_t>(node.constIntVal));
  emitter_.EmitMovRegImm32(X86Emitter::R8, argCount);
  emitter_.EmitLeaRegRegImm8(X86Emitter::R9, X86Emitter::RSP, static_cast<int32_t>(argvBase));  // argValuesPtr
  emitter_.EmitLeaRegRegImm8(X86Emitter::R10, X86Emitter::RSP, 0x20);
  emitter_.EmitMovMemReg(X86Emitter::RSP, 0x20, X86Emitter::R10);
  emitter_.EmitMovRegImm32(X86Emitter::R10, static_cast<uint32_t>(node.srcPc + 1));
  emitter_.EmitMovMemReg(X86Emitter::RSP, 0x28, X86Emitter::R10);
#else
  emitter_.EmitMovRegImm64(X86Emitter::RSI, static_cast<uint64_t>(node.constIntVal));
  emitter_.EmitMovRegImm32(X86Emitter::RDX, argCount);
  emitter_.EmitLeaRegRegImm8(X86Emitter::RCX, X86Emitter::RSP, static_cast<int32_t>(argvBase));  // argValuesPtr
  emitter_.EmitLeaRegRegImm8(X86Emitter::R8, X86Emitter::RSP, 0x20);                             // status
  emitter_.EmitMovRegImm32(X86Emitter::R9, static_cast<uint32_t>(node.srcPc + 1));               // resumePc
#endif
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitCallMethodRuntime));
  emitter_.EmitCallReg(X86Emitter::RAX);

  // Stage result (raw Slot data_ in RAX) into the result slot above the argv
  // buffer; the status dword remains live at [rsp+0x20] until then.
  emitter_.EmitMovMemReg(X86Emitter::RSP, static_cast<int32_t>(reserved) - 8, X86Emitter::RAX);

  // Restore stack
  emitter_.EmitAddRegImm32(X86Emitter::RSP, reserved);
  emitter_.EmitPopReg(X86Emitter::R11);
  emitter_.EmitPopReg(X86Emitter::R10);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDI);
  emitter_.EmitPopReg(X86Emitter::RSI);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);

  // Check runtime status; three-way: 0 = ok, 2 = the callee parked (exit
  // via the park stub - the parked continuation lives inside the callee
  // frames), 3 = the callee raised (exit via the exception stub, which
  // re-raises the stashed exception), anything else = guard exit.
  // The 9 pops raised rsp by 72, so the old status slot now sits at
  // rsp - (reserved + 40). Nothing between the pops and this cmp changes FLAGS.
  // RSI = this call's resume pc (the instruction after the call): the park
  // stub ignores it, the exception stub hands it to HandleJitSideExit so the
  // interpreter continues past the call. RSI's live value sits in its push
  // slot until the pops - an exit branch never returns.
#ifdef _WIN32
  emitter_.EmitMovRegImm32(X86Emitter::R8, static_cast<uint32_t>(node.srcPc + 1));
#else
  emitter_.EmitMovRegImm32(X86Emitter::RSI, static_cast<uint32_t>(node.srcPc + 1));
#endif
  EmitCmpDwordMemImm(X86Emitter::RSP, -(static_cast<int32_t>(reserved) + 40), jit::kJitParkStatus);
  size_t parkPatchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x04, 0);  // JE -> park stub
  parkPatches_.push_back(parkPatchOffset);
  EmitCmpDwordMemImm(X86Emitter::RSP, -(static_cast<int32_t>(reserved) + 40), jit::kJitExceptionStatus);
  size_t excPatchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x04, 0);  // JE -> exception stub
  exceptionPatches_.push_back(excPatchOffset);
  EmitCmpDwordMemImm(X86Emitter::RSP, -(static_cast<int32_t>(reserved) + 40), 0);
  size_t patchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x05, 0);  // JNZ -> side exit
  guardPatches_.push_back({patchOffset, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }

  // Load result from saved stack position - but only when the result ref is
  // actually consumed. A dead result (the common shape: a void or ignored
  // return popped by PopTop for stack balance) must NOT be materialized with
  // the inline-int tag guard: a void callee returns a kTagMisc slot, the
  // guard always fails, and the trace would deopt after its very first
  // iteration (evicted, loop degrades to the interpreter, and the deopt
  // resume at the loop head re-executes the recording iteration's body).
  // When the result IS consumed, the guard is correct: a consumed result must
  // be an inline int for the traced IR to be valid.
  if (lastUseGp_.find(result.id) != lastUseGp_.end() || lastUseXmm_.find(result.id) != lastUseXmm_.end()) {
    X86Emitter::Reg resultReg = AllocGpReg(result);
    emitter_.EmitMovRegMem(resultReg, X86Emitter::RSP, -80);
    if (result.type == IR_INT) {
      EmitIntTagGuard(resultReg, node.exitId);
      emitter_.EmitShlRegImm8(resultReg, 16);
      emitter_.EmitSarRegImm8(resultReg, 16);
    }
  }
}

void TraceCompiler::CompileLoadGlobal(const IrNode &node, IrRef result) {
  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::RSI);
  emitter_.EmitPushReg(X86Emitter::RDI);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  emitter_.EmitPushReg(X86Emitter::R10);
  emitter_.EmitPushReg(X86Emitter::R11);

  emitter_.EmitSubRegImm32(X86Emitter::RSP, 0x28);
#ifdef _WIN32
  emitter_.EmitMovRegImm64(X86Emitter::RCX, node.constIntVal);
  emitter_.EmitLeaRegRegImm8(X86Emitter::RDX, X86Emitter::RSP, 0x20);
#else
  emitter_.EmitMovRegImm64(X86Emitter::RDI, node.constIntVal);
  emitter_.EmitLeaRegRegImm8(X86Emitter::RSI, X86Emitter::RSP, 0x20);
#endif
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitLoadGlobal));
  emitter_.EmitCallReg(X86Emitter::RAX);
  emitter_.EmitMovMemReg(X86Emitter::RSP, 0x20, X86Emitter::RAX);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 0x28);

  emitter_.EmitPopReg(X86Emitter::R11);
  emitter_.EmitPopReg(X86Emitter::R10);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDI);
  emitter_.EmitPopReg(X86Emitter::RSI);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);

  if (result.type == IR_FLOAT) {
    // Raw-slot double bits must actually be a double: top16 >= 0xFFF0 is a
    // NaN-boxed non-float and top16 == 0x7FFC is the heap-boxed int64
    // encoding - either read as raw double bits returns garbage. Deopt.
    emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::RSP, -80);
    emitter_.EmitShrRegImm8(X86Emitter::R11, 48);
    emitter_.EmitCmpRegImm32(X86Emitter::R11, static_cast<int32_t>(lang::vm::Slot::kTagHigh >> 48));
    size_t floatPatch = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x03, 0);
    guardPatches_.push_back({floatPatch, node.exitId});
    emitter_.EmitCmpRegImm32(X86Emitter::R11, static_cast<int32_t>(lang::vm::Slot::kTagInt64Box >> 48));
    floatPatch = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x04, 0);
    guardPatches_.push_back({floatPatch, node.exitId});
    X86Emitter::XmmReg resultReg = AllocXmmReg(result);
    EmitMovsdXmmMem(resultReg, X86Emitter::RSP, -80);
    return;
  }

  X86Emitter::Reg resultReg = AllocGpReg(result);
  emitter_.EmitMovRegMem(resultReg, X86Emitter::RSP, -80);
  if (result.type == IR_INT) {
    EmitIntTagGuard(resultReg, node.exitId);
    emitter_.EmitShlRegImm8(resultReg, 16);
    emitter_.EmitSarRegImm8(resultReg, 16);
  } else if (result.type == IR_PTR) {
    if (node.expectedSlotType == JitSlotObject) {
      // Object global: guard the kTagObject encoding BEFORE masking. A global
      // rebound to a string/int/bool must deopt - the masked bits of a string
      // slot reconstruct a pointer the attr helpers would dereference as an
      // Object*. R11 is emitter-reserved scratch (never an IR reg).
      emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::RSP, -80);
      emitter_.EmitShrRegImm8(X86Emitter::R11, 48);
      emitter_.EmitCmpRegImm32(X86Emitter::R11, static_cast<int32_t>(lang::vm::Slot::kTagObject >> 48));
      size_t objPatchOffset = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
      guardPatches_.push_back({objPatchOffset, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
    }
    if (node.expectedSlotType == JitSlotClass) {
      // Class global: guard the kTagClass encoding BEFORE masking. A global
      // rebound to a non-class value must deopt - the masked pointer of an
      // int slot re-tagged as kTagClass would reconstruct a garbage callable
      // the runtime's own tag check can no longer reject. R11 is
      // emitter-reserved scratch (never an IR reg).
      emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::RSP, -80);
      emitter_.EmitShrRegImm8(X86Emitter::R11, 48);
      emitter_.EmitCmpRegImm32(X86Emitter::R11, static_cast<int32_t>(lang::vm::Slot::kTagClass >> 48));
      size_t classPatchOffset = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
      guardPatches_.push_back({classPatchOffset, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
    }
    X86Emitter::Reg scratchReg = resultReg == X86Emitter::R11 ? X86Emitter::R10 : X86Emitter::R11;
    emitter_.EmitPushReg(scratchReg);
    emitter_.EmitMovRegImm64(scratchReg, lang::vm::Slot::kPtrMask);
    emitter_.EmitAndRegReg(resultReg, scratchReg);
    emitter_.EmitPopReg(scratchReg);
  } else if (result.type == IR_BOOL) {
    // Bool global: the slot must hold one of the two bool encodings exactly.
    // Anything else (an unset global's invalid slot, a rebound int/object)
    // must deopt - the interpreter re-runs the load with NameError or
    // truthiness semantics instead of collapsing every foreign encoding to
    // false. R10/R11 are emitter-reserved scratch; the comparand register
    // must never alias resultReg (an IR reg).
    X86Emitter::Reg scratchReg = resultReg == X86Emitter::R11 ? X86Emitter::R10 : X86Emitter::R11;
    emitter_.EmitMovRegImm64(
      scratchReg,
      (static_cast<uint64_t>(lang::vm::Slot::kSubBoolTrue) << lang::vm::Slot::kSubTagShift) | lang::vm::Slot::kTagMisc);
    emitter_.EmitCmpRegReg(resultReg, scratchReg);
    size_t truePatch = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x04, 0);  // JE -> matched, keep
    emitter_.EmitMovRegImm64(scratchReg,
                             (static_cast<uint64_t>(lang::vm::Slot::kSubBoolFalse) << lang::vm::Slot::kSubTagShift) |
                               lang::vm::Slot::kTagMisc);
    emitter_.EmitCmpRegReg(resultReg, scratchReg);
    size_t falsePatch = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x04, 0);  // JE -> matched, keep
    size_t exitPatch = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x05, 0);  // JNE -> side exit (patched via guardPatches_)
    // The matched paths skip over the JNE: both JE targets land past it.
    size_t afterJne = emitter_.CurrentOffset();
    emitter_.PatchJccOffset(truePatch, static_cast<int32_t>(afterJne) - static_cast<int32_t>(truePatch + 4));
    emitter_.PatchJccOffset(falsePatch, static_cast<int32_t>(afterJne) - static_cast<int32_t>(falsePatch + 4));
    guardPatches_.push_back({exitPatch, node.exitId});
    if (node.exitId >= sideExitOffsets_.size()) {
      sideExitOffsets_.resize(node.exitId + 1, 0);
    }
    // Normalize to 0/1 for the IR_BOOL consumers (same shape as before, with
    // the alias-safe scratch).
    emitter_.EmitMovRegImm64(
      scratchReg,
      (static_cast<uint64_t>(lang::vm::Slot::kSubBoolTrue) << lang::vm::Slot::kSubTagShift) | lang::vm::Slot::kTagMisc);
    emitter_.EmitCmpRegReg(resultReg, scratchReg);
    emitter_.EmitMovRegImm32(resultReg, 1);
    emitter_.EmitJcc(0x04, 7);
    emitter_.EmitMovRegImm32(resultReg, 0);
  }
}

void TraceCompiler::CompileNewObject(const IrNode &node, IrRef result) {
  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::RSI);
  emitter_.EmitPushReg(X86Emitter::RDI);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  emitter_.EmitPushReg(X86Emitter::R10);
  emitter_.EmitPushReg(X86Emitter::R11);

  // Reserve Win64 shadow space (32 B), a status slot (8 B), the argv buffer
  // (initializer count * 8 B) and a result slot (8 B), kept congruent to 8
  // modulo 16 - the same layout CompileCallMethodRuntime uses.
  uint32_t argCount = static_cast<uint32_t>(node.argRefs.size());
  uint32_t reserved = 0x30 + argCount * 8;
  if (reserved % 16 == 0) {
    reserved += 8;
  }
  emitter_.EmitSubRegImm32(X86Emitter::RSP, reserved);

  auto PushSlotOff = [reserved](X86Emitter::Reg reg) -> int32_t {
    int32_t idx;
    switch (reg) {
      case X86Emitter::RAX:
        idx = 8;
        break;
      case X86Emitter::RCX:
        idx = 7;
        break;
      case X86Emitter::RDX:
        idx = 6;
        break;
      case X86Emitter::RSI:
        idx = 5;
        break;
      case X86Emitter::RDI:
        idx = 4;
        break;
      case X86Emitter::R8:
        idx = 3;
        break;
      case X86Emitter::R9:
        idx = 2;
        break;
      case X86Emitter::R10:
        idx = 1;
        break;
      case X86Emitter::R11:
        idx = 0;
        break;
      default:
        return -1;  // not caller-saved; live value stays in the register
    }
    return static_cast<int32_t>(reserved) + idx * 8;
  };

  // JitNewObject(classSlotData, argCount, argValuesPtr, status)
  // Linux SysV:  RDI=classSlotData, RSI=argCount, RDX=argValuesPtr, RCX=status
  // Win64:       RCX=classSlotData, RDX=argCount, R8=argValuesPtr, R9=status
  X86Emitter::Reg classReg = GetGpReg(node.operandA);
  int32_t classSlotOff = PushSlotOff(classReg);
#ifdef _WIN32
  if (classSlotOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RCX, X86Emitter::RSP, classSlotOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RCX, classReg);
  }
#else
  if (classSlotOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RDI, X86Emitter::RSP, classSlotOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RDI, classReg);
  }
#endif
  // The class reference is a masked CallableExt pointer (IR_PTR producers
  // strip the NaN-box tag) - re-attach kTagClass so JitNewObject's tag
  // validation accepts the raw slot. OR is idempotent when the value still
  // carries the tag. R10 is emitter-reserved scratch.
  emitter_.EmitMovRegImm64(X86Emitter::R10, lang::vm::Slot::kTagClass);
#ifdef _WIN32
  emitter_.EmitOrRegReg(X86Emitter::RCX, X86Emitter::R10);
#else
  emitter_.EmitOrRegReg(X86Emitter::RDI, X86Emitter::R10);
#endif

  // Spill each initializer into the argv buffer at [rsp + 0x28 + i*8] as a
  // raw NaN-boxed Slot data_ value (the helper adopts its own reference per
  // bound var). Same shape as CompileCallMethodRuntime.
  for (size_t i = 0; i < node.argRefs.size(); ++i) {
    const IrRef &arg = node.argRefs[i];
    int32_t argOff = 0x28 + static_cast<int32_t>(i) * 8;
    if (arg.type == IR_FLOAT) {
      X86Emitter::XmmReg xmm = GetXmmReg(arg);
      EmitMovsdMemXmm(X86Emitter::RSP, argOff, xmm);
    } else {
      X86Emitter::Reg src = GetGpReg(arg);
      int32_t slotOff = PushSlotOff(src);
      if (slotOff >= 0) {
        emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::RSP, slotOff);
      } else {
        emitter_.EmitMovRegReg(X86Emitter::R11, src);
      }
      if (arg.type == IR_INT) {
        // Int47 range check (same convention as CompileCallMethodRuntime):
        // an out-of-range initializer would be silently truncated by the
        // packing below - side exit so the interpreter constructs with full
        // Slot::Int semantics (heap-boxed). R10 is emitter-reserved scratch.
        emitter_.EmitMovRegReg(X86Emitter::R10, X86Emitter::R11);
        emitter_.EmitShlRegImm8(X86Emitter::R10, 16);
        emitter_.EmitSarRegImm8(X86Emitter::R10, 16);
        emitter_.EmitCmpRegReg(X86Emitter::R10, X86Emitter::R11);
        size_t rangePatchOffset = emitter_.CurrentOffset() + 2;
        emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
        guardPatches_.push_back({rangePatchOffset, node.exitId});
        // The check fires mid-call-setup: the 9 caller-saved pushes and the
        // argv/status frame (reserved) are still on the stack - the
        // side-exit stub must discard them before its register pops.
        exitStackFixup_[node.exitId] = 9 * 8 + reserved;
        if (node.exitId >= sideExitOffsets_.size()) {
          sideExitOffsets_.resize(node.exitId + 1, 0);
        }
        emitter_.EmitShlRegImm8(X86Emitter::R11, 16);
        emitter_.EmitShrRegImm8(X86Emitter::R11, 16);
        emitter_.EmitMovRegImm64(X86Emitter::R10, lang::vm::Slot::kTagInt);
        emitter_.EmitOrRegReg(X86Emitter::R11, X86Emitter::R10);
      } else if (arg.type == IR_PTR) {
        emitter_.EmitMovRegImm64(X86Emitter::R10, lang::vm::Slot::kTagObject);
        emitter_.EmitOrRegReg(X86Emitter::R11, X86Emitter::R10);
      } else if (arg.type == IR_BOOL) {
        // Add to the false encoding because its base already has bit 44 set.
        emitter_.EmitShlRegImm8(X86Emitter::R11, 44);
        emitter_.EmitMovRegImm64(X86Emitter::R10, 3ULL << 44);
        emitter_.EmitAddRegReg(X86Emitter::R11, X86Emitter::R10);
        emitter_.EmitMovRegImm64(X86Emitter::R10, lang::vm::Slot::kTagMisc);
        emitter_.EmitOrRegReg(X86Emitter::R11, X86Emitter::R10);
      }
      emitter_.EmitMovMemReg(X86Emitter::RSP, argOff, X86Emitter::R11);
    }
  }

#ifdef _WIN32
  emitter_.EmitMovRegImm32(X86Emitter::RDX, static_cast<uint32_t>(node.constIntVal));
  if (node.argRefs.empty()) {
    emitter_.EmitMovRegImm64(X86Emitter::R8, 0);
  } else {
    emitter_.EmitLeaRegRegImm8(X86Emitter::R8, X86Emitter::RSP, 0x28);
  }
  emitter_.EmitLeaRegRegImm8(X86Emitter::R9, X86Emitter::RSP, 0x20);
#else
  emitter_.EmitMovRegImm32(X86Emitter::RSI, static_cast<uint32_t>(node.constIntVal));
  if (node.argRefs.empty()) {
    emitter_.EmitMovRegImm64(X86Emitter::RDX, 0);
  } else {
    emitter_.EmitLeaRegRegImm8(X86Emitter::RDX, X86Emitter::RSP, 0x28);
  }
  emitter_.EmitLeaRegRegImm8(X86Emitter::RCX, X86Emitter::RSP, 0x20);
#endif
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitNewObject));
  emitter_.EmitCallReg(X86Emitter::RAX);

  // Stage result (raw Slot data_ in RAX) into the result slot above the argv
  // buffer; the status dword remains live at [rsp+0x20] until then.
  emitter_.EmitMovMemReg(X86Emitter::RSP, static_cast<int32_t>(reserved) - 8, X86Emitter::RAX);

  // Restore stack
  emitter_.EmitAddRegImm32(X86Emitter::RSP, reserved);
  emitter_.EmitPopReg(X86Emitter::R11);
  emitter_.EmitPopReg(X86Emitter::R10);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDI);
  emitter_.EmitPopReg(X86Emitter::RSI);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);

  // Status check (the old shape never checked - a failed construction
  // returned a null pointer the compiled code would store as the object):
  // side exit to the interpreter on failure, same convention as the call.
  // The 9 pops raised rsp by 72, so the old status slot sits at
  // rsp - (reserved + 40). Nothing between the pops and this cmp changes FLAGS.
  EmitCmpDwordMemImm(X86Emitter::RSP, -(static_cast<int32_t>(reserved) + 40), 0);
  size_t patchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x05, 0);  // JNZ -> side exit
  guardPatches_.push_back({patchOffset, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }

  X86Emitter::Reg resultReg = AllocGpReg(result);
  emitter_.EmitMovRegMem(resultReg, X86Emitter::RSP, -80);
  // JitNewObject returns the RAW constructed-object slot bits (kTagObject |
  // pointer). Every IR_PTR producer hands consumers a masked pointer - mask
  // here too, or a downstream attr/store helper dereferences the tag bits.
  X86Emitter::Reg maskScratch = resultReg == X86Emitter::R11 ? X86Emitter::R10 : X86Emitter::R11;
  emitter_.EmitPushReg(maskScratch);
  emitter_.EmitMovRegImm64(maskScratch, lang::vm::Slot::kPtrMask);
  emitter_.EmitAndRegReg(resultReg, maskScratch);
  emitter_.EmitPopReg(maskScratch);
  // Dead result (nothing consumes the constructed object in this trace):
  // the construction pin would leak one reference per iteration - release
  // it right here. Consumed results are released at their last-use node.
  if (lastUseGp_.find(result.id) == lastUseGp_.end() && lastUseXmm_.find(result.id) == lastUseXmm_.end()) {
    EmitReleaseObjectRef(resultReg);
  }
}

void TraceCompiler::EmitReleaseObjectRef(X86Emitter::Reg ptrReg) {
  // The value register is live at this point (its last use just ran) - read
  // it directly. The release call runs OUTSIDE the per-node caller-saved push
  // sequence the other call sites use, right after an arbitrary node whose
  // results may live in ANY caller-saved register - so this site carries the
  // same full push/pop pair they do. A partial save (the argument register
  // alone) lets the helper's internal register usage destroy live values:
  // GcUnref leaves its own scratch in RDX and friends, and the trace then
  // keeps computing with the leftovers.
  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::RSI);
  emitter_.EmitPushReg(X86Emitter::RDI);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  emitter_.EmitPushReg(X86Emitter::R10);
  emitter_.EmitPushReg(X86Emitter::R11);
#ifdef _WIN32
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 0x28);
  emitter_.EmitMovRegReg(X86Emitter::RCX, ptrReg);
#else
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 0x8);
  emitter_.EmitMovRegReg(X86Emitter::RDI, ptrReg);
#endif
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(LangJitReleaseObjectRef));
  emitter_.EmitCallReg(X86Emitter::RAX);
#ifdef _WIN32
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 0x28);
#else
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 0x8);
#endif
  emitter_.EmitPopReg(X86Emitter::R11);
  emitter_.EmitPopReg(X86Emitter::R10);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDI);
  emitter_.EmitPopReg(X86Emitter::RSI);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);
}

void TraceCompiler::StageObjectArg(X86Emitter::Reg dst, X86Emitter::Reg src, int32_t slotOff) {
  if (slotOff >= 0) {
    emitter_.EmitMovRegMem(dst, X86Emitter::RSP, slotOff);
  } else {
    emitter_.EmitMovRegReg(dst, src);
  }
  // Strip the NaN-box tag. R11 is emitter-reserved scratch (never an IR reg);
  // every call site runs after the caller-saved push sequence, so R11's prior
  // content is already stashed on the stack and dead here. A plain heap
  // pointer passes the AND unchanged (kPtrMask covers the full pointer).
  emitter_.EmitMovRegImm64(X86Emitter::R11, lang::vm::Slot::kPtrMask);
  emitter_.EmitAndRegReg(dst, X86Emitter::R11);
}

void TraceCompiler::CompileLoadSubscriptInt(const IrNode &node, IrRef result) {
  X86Emitter::Reg entityReg = GetGpReg(node.operandA);
  X86Emitter::Reg indexReg = GetGpReg(node.operandB);
  X86Emitter::Reg resultReg = AllocGpReg(result);

  auto &offs = GetJitObjectOffsets();

  // Load obj->listData into R11 (emitter-reserved scratch, never an IR reg):
  // the operand registers stay untouched so a later consumer of the entity or
  // index ref reads the same value the interpreter would.
  emitter_.EmitMovRegMem(X86Emitter::R11, entityReg, static_cast<int32_t>(offs.listDataOff));
  // Guard: listData != null (side exit if null)
  emitter_.EmitCmpRegImm32(X86Emitter::R11, 0);
  size_t patchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x04, 0);
  guardPatches_.push_back({patchOffset, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }

  // R10 = vector end, R11 = elements.data(). Both read listData, so the
  // second load overwrites the first scratch register.
  emitter_.EmitMovRegMem(X86Emitter::R10, X86Emitter::R11, static_cast<int32_t>(offs.elementsSizeOff));
  emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::R11, static_cast<int32_t>(offs.elementsDataOff));

  // Compute address: elements.data() + index * sizeof(Slot) + slotDataOff.
  emitter_.EmitMovRegReg(resultReg, indexReg);
  emitter_.EmitShlRegImm8(resultReg, 3);
  emitter_.EmitAddRegReg(resultReg, X86Emitter::R11);
  // Bounds guard: the recorded index was in range, but the list may have
  // shrunk (or been reassigned to a shorter list) between record time and
  // any later replay - an element address at or past the vector's end
  // pointer must side-exit instead of reading out of bounds. The unsigned
  // compare also catches wrapped negative offsets.
  emitter_.EmitCmpRegReg(resultReg, X86Emitter::R10);
  size_t boundsPatch = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x03, 0);
  guardPatches_.push_back({boundsPatch, node.exitId});
  // Lower bound: a replay-time negative index addresses before
  // elements.data(); the interpreter's negative-index semantics run there.
  emitter_.EmitCmpRegReg(resultReg, X86Emitter::R11);
  boundsPatch = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x02, 0);
  guardPatches_.push_back({boundsPatch, node.exitId});
  // Add slotDataOff (0 for NaN-boxed slots)
  emitter_.EmitAddRegImm32(resultReg, static_cast<int32_t>(offs.slotDataOff));

  // Load the NaN-boxed slot data and decode int with shift trick
  emitter_.EmitMovRegMem(resultReg, resultReg, 0);
  // The element may be a heap-boxed int64 (value outside the inline Int47
  // range) even though the trace recorded an inline int - deopt in that case.
  EmitIntTagGuard(resultReg, node.exitId);
  emitter_.EmitShlRegImm8(resultReg, 16);
  emitter_.EmitSarRegImm8(resultReg, 16);
}

void TraceCompiler::CompileLoadSubscriptFloat(const IrNode &node, IrRef result) {
  X86Emitter::Reg entityReg = GetGpReg(node.operandA);
  X86Emitter::Reg indexReg = GetGpReg(node.operandB);
  X86Emitter::XmmReg resultXmm = AllocXmmReg(result);

  auto &offs = GetJitObjectOffsets();

  // RAX is the instruction's scratch address register. Preserve its prior
  // value: it can be an IR operand register, and every guard below shares
  // this one push (the side-exit stub's fixup covers them uniformly).
  emitter_.EmitPushReg(X86Emitter::RAX);
  // Load obj->listData into R11 (reserved scratch): the operand registers
  // stay untouched.
  emitter_.EmitMovRegMem(X86Emitter::R11, entityReg, static_cast<int32_t>(offs.listDataOff));
  // Guard: listData != null
  emitter_.EmitCmpRegImm32(X86Emitter::R11, 0);
  size_t patchOffset2 = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x04, 0);
  guardPatches_.push_back({patchOffset2, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }

  // R10 = vector end, R11 = elements.data().
  emitter_.EmitMovRegMem(X86Emitter::R10, X86Emitter::R11, static_cast<int32_t>(offs.elementsSizeOff));
  emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::R11, static_cast<int32_t>(offs.elementsDataOff));

  // Compute the element address in RAX. If RAX aliases the index operand the
  // original value is on the stack and restored at the end.
  emitter_.EmitMovRegReg(X86Emitter::RAX, indexReg);
  emitter_.EmitShlRegImm8(X86Emitter::RAX, 3);
  emitter_.EmitAddRegReg(X86Emitter::RAX, X86Emitter::R11);
  // Bounds guard (see CompileLoadSubscriptInt): an element address at or
  // past the vector's end pointer side-exits; the unsigned compare also
  // catches wrapped negative offsets. RAX is already pushed, so the side
  // exit's stack fixup covers this branch too.
  emitter_.EmitCmpRegReg(X86Emitter::RAX, X86Emitter::R10);
  size_t boundsPatch2 = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x03, 0);
  guardPatches_.push_back({boundsPatch2, node.exitId});
  // Lower bound: see CompileLoadSubscriptInt.
  emitter_.EmitCmpRegReg(X86Emitter::RAX, X86Emitter::R11);
  boundsPatch2 = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x02, 0);
  guardPatches_.push_back({boundsPatch2, node.exitId});
  emitter_.EmitAddRegImm32(X86Emitter::RAX, static_cast<int32_t>(offs.slotDataOff));

  // Element type guard: the raw 64-bit slot must actually be a double.
  // top16 >= 0xFFF0 means a NaN-boxed non-float; top16 == 0x7FFC is the
  // heap-boxed int64 encoding - reading either as raw double bits returns
  // garbage. Deopt to the interpreter instead.
  emitter_.EmitMovRegMem(X86Emitter::R10, X86Emitter::RAX, 0);
  emitter_.EmitShrRegImm8(X86Emitter::R10, 48);
  emitter_.EmitCmpRegImm32(X86Emitter::R10, static_cast<int32_t>(lang::vm::Slot::kTagHigh >> 48));
  size_t typePatch = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x03, 0);
  guardPatches_.push_back({typePatch, node.exitId});
  emitter_.EmitCmpRegImm32(X86Emitter::R10, static_cast<int32_t>(lang::vm::Slot::kTagInt64Box >> 48));
  typePatch = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x04, 0);
  guardPatches_.push_back({typePatch, node.exitId});
  // Every guard in this sequence fires with the single RAX push still live;
  // the side-exit stub discards it before its register pops.
  exitStackFixup_[node.exitId] = 8;

  // Load float value from NaN-boxed slot at computed address
  EmitMovsdXmmMem(resultXmm, X86Emitter::RAX, 0);
  emitter_.EmitPopReg(X86Emitter::RAX);
}

// Pure-int list subscript: reads List::intElements directly. Mirrors
// CompileLoadSubscriptInt with three differences: an intMode-byte guard
// (a flush since recording moved the elements into the generic vector and
// the interpreter re-runs the load there), a smaller element stride (raw
// int64 instead of the NaN-boxed Slot) and no tag decode (intElements hold
// unboxed values). The operand registers are only ever read; R10/R11 are
// emitter-reserved scratch.
void TraceCompiler::CompileLoadSubscriptIntMode(const IrNode &node, IrRef result) {
  X86Emitter::Reg entityReg = GetGpReg(node.operandA);
  X86Emitter::Reg indexReg = GetGpReg(node.operandB);
  X86Emitter::Reg resultReg = AllocGpReg(result);

  auto &offs = GetJitObjectOffsets();

  // Load obj->listData into R11 (emitter-reserved scratch, never an IR reg).
  emitter_.EmitMovRegMem(X86Emitter::R11, entityReg, static_cast<int32_t>(offs.listDataOff));
  // Guard: listData != null (side exit if null)
  emitter_.EmitCmpRegImm32(X86Emitter::R11, 0);
  size_t patchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x04, 0);
  guardPatches_.push_back({patchOffset, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }
  // Guard: intMode still true. The 4-byte compare stays inside the object:
  // the bool is the last List member followed by struct padding.
  EmitCmpDwordMemImm(X86Emitter::R11, static_cast<int32_t>(offs.intModeOff), 1);
  size_t modePatch = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
  guardPatches_.push_back({modePatch, node.exitId});

  // R10 = intElements end, R11 = intElements data. Both read listData, so
  // the second load overwrites the first scratch register.
  emitter_.EmitMovRegMem(X86Emitter::R10, X86Emitter::R11, static_cast<int32_t>(offs.intElementsSizeOff));
  emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::R11, static_cast<int32_t>(offs.intElementsDataOff));

  // Compute address: intElements.data() + index * sizeof(int64_t).
  emitter_.EmitMovRegReg(resultReg, indexReg);
  emitter_.EmitShlRegImm8(resultReg, 3);
  emitter_.EmitAddRegReg(resultReg, X86Emitter::R11);
  // Bounds guards (see CompileLoadSubscriptInt): the unsigned end compare
  // also catches wrapped negative offsets; the lower bound guards a
  // replay-time negative index reading before data().
  emitter_.EmitCmpRegReg(resultReg, X86Emitter::R10);
  size_t boundsPatch = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x03, 0);
  guardPatches_.push_back({boundsPatch, node.exitId});
  emitter_.EmitCmpRegReg(resultReg, X86Emitter::R11);
  boundsPatch = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x02, 0);
  guardPatches_.push_back({boundsPatch, node.exitId});

  // Raw int64 load: no NaN-box tag decode.
  emitter_.EmitMovRegMem(resultReg, resultReg, 0);
}

// String ASCII subscript via the runtime helper (mirrors the arm64 version):
// the helper validates the ASCII shape and bounds and returns the borrowed
// intern-pool char pointer, or null -> side exit. The result is a BARE
// GcString pointer; stores of this ref build a kTagInternedString slot
// without refcount adoption (see CompileStoreLocal's borrow branch).
// Stack-slot offset of a caller-saved register inside the 9-push save block
// that the runtime-helper call sequences build (RAX pushed first = highest
// address). `scratch` is the per-ABI reserved frame above the pushes (Win64
// shadow space 0x28, SysV alignment 8). Returns -1 for callee-saved registers,
// which stay live in the register across the call.
static int32_t PushedRegSlotOffset(X86Emitter::Reg reg, int32_t scratch) {
  int32_t idx;
  switch (reg) {
    case X86Emitter::RAX:
      idx = 8;
      break;
    case X86Emitter::RCX:
      idx = 7;
      break;
    case X86Emitter::RDX:
      idx = 6;
      break;
    case X86Emitter::RSI:
      idx = 5;
      break;
    case X86Emitter::RDI:
      idx = 4;
      break;
    case X86Emitter::R8:
      idx = 3;
      break;
    case X86Emitter::R9:
      idx = 2;
      break;
    case X86Emitter::R10:
      idx = 1;
      break;
    case X86Emitter::R11:
      idx = 0;
      break;
    default:
      return -1;  // callee-saved: still live in the register
  }
  return scratch + idx * 8;
}

void TraceCompiler::CompileLoadSubscriptString(const IrNode &node, IrRef result) {
  X86Emitter::Reg entityReg = GetGpReg(node.operandA);
  X86Emitter::Reg indexReg = GetGpReg(node.operandB);

  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::RSI);
  emitter_.EmitPushReg(X86Emitter::RDI);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  emitter_.EmitPushReg(X86Emitter::R10);
  emitter_.EmitPushReg(X86Emitter::R11);
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 0x28);

  // LangJitSubscriptString(gsPtr, index): the args live in caller-saved pool
  // registers whose values were just pushed - read them from the push slots
  // (same discipline as CompileCallMethodRuntime) so clobbering during arg
  // setup cannot corrupt them. Push order RAX..R11 puts RAX at the highest
  // address; entityReg/indexReg map to their slot offsets below.
  auto PushSlotOff = [](X86Emitter::Reg reg) -> int32_t { return PushedRegSlotOffset(reg, 0x28); };
  int32_t entityOff = PushSlotOff(entityReg);
  int32_t indexOff = PushSlotOff(indexReg);
#ifdef _WIN32
  if (entityOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RCX, X86Emitter::RSP, entityOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RCX, entityReg);
  }
  if (indexOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RDX, X86Emitter::RSP, indexOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RDX, indexReg);
  }
#else
  if (entityOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RDI, X86Emitter::RSP, entityOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RDI, entityReg);
  }
  if (indexOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RSI, X86Emitter::RSP, indexOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RSI, indexReg);
  }
#endif
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(LangJitSubscriptString));
  emitter_.EmitCallReg(X86Emitter::RAX);
  emitter_.EmitMovMemReg(X86Emitter::RSP, 0x20, X86Emitter::RAX);
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 0x28);

  emitter_.EmitPopReg(X86Emitter::R11);
  emitter_.EmitPopReg(X86Emitter::R10);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDI);
  emitter_.EmitPopReg(X86Emitter::RSI);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);

  X86Emitter::Reg resultReg = AllocGpReg(result);
  emitter_.EmitMovRegMem(resultReg, X86Emitter::RSP, -80);
  // Null result = shape/bounds mismatch: side exit, the interpreter re-runs
  // the subscript with full UTF-8/error semantics.
  emitter_.EmitCmpRegImm32(resultReg, 0);
  size_t patchOffset = emitter_.CurrentOffset() + 2;
  emitter_.EmitJcc(0x04, 0);
  guardPatches_.push_back({patchOffset, node.exitId});
  if (node.exitId >= sideExitOffsets_.size()) {
    sideExitOffsets_.resize(node.exitId + 1, 0);
  }
}

void TraceCompiler::CompileLoadConstPtr(const IrNode &node, IrRef result) {
  X86Emitter::Reg dst = AllocGpReg(result);
  emitter_.EmitMovRegImm64(dst, static_cast<uint64_t>(node.constIntVal));
}

// Dict subscript load via the runtime helper (see the arm64 version for the
// status contract).
void TraceCompiler::CompileLoadSubscriptDict(const IrNode &node, IrRef result) {
  X86Emitter::Reg entityReg = GetGpReg(node.operandA);
  X86Emitter::Reg indexReg = GetGpReg(node.operandB);

  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::RSI);
  emitter_.EmitPushReg(X86Emitter::RDI);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  emitter_.EmitPushReg(X86Emitter::R10);
  emitter_.EmitPushReg(X86Emitter::R11);
#ifdef _WIN32
  exitStackFixup_[node.exitId] = 9 * 8 + 0x28;
#else
  exitStackFixup_[node.exitId] = 9 * 8 + 8;
#endif
#ifdef _WIN32
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 0x28);
#else
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
#endif
  // Stage the args from the push slots (see CompileLoadSubscriptString):
  // when the index source lives in the register a previous arg mov writes
  // (RCX/RDX on Win64, RDI/RSI on SysV), the direct register read would
  // observe the clobbered value - on Win64's smaller pool this hit for real
  // and stored/loaded with the entity pointer in place of the index.
  const int32_t loadScratch =
#ifdef _WIN32
    0x28;
#else
    8;
#endif
  int32_t entityOff = PushedRegSlotOffset(entityReg, loadScratch);
  int32_t indexOff = PushedRegSlotOffset(indexReg, loadScratch);
#ifdef _WIN32
  if (entityOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RCX, X86Emitter::RSP, entityOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RCX, entityReg);
  }
  if (indexOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RDX, X86Emitter::RSP, indexOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RDX, indexReg);
  }
  emitter_.EmitLeaRegRegImm8(X86Emitter::R8, X86Emitter::RSP, 0x20);
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitLoadSubscriptDict));
  emitter_.EmitCallReg(X86Emitter::RAX);
  EmitCmpDwordMemImm(X86Emitter::RSP, 0x20, 0);
#else
  if (entityOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RDI, X86Emitter::RSP, entityOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RDI, entityReg);
  }
  if (indexOff >= 0) {
    emitter_.EmitMovRegMem(X86Emitter::RSI, X86Emitter::RSP, indexOff);
  } else {
    emitter_.EmitMovRegReg(X86Emitter::RSI, indexReg);
  }
  emitter_.EmitLeaRegRegImm8(X86Emitter::RDX, X86Emitter::RSP, 0);
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitLoadSubscriptDict));
  emitter_.EmitCallReg(X86Emitter::RAX);
  EmitCmpDwordMemImm(X86Emitter::RSP, 0, 0);
#endif
  {
    size_t statusPatch = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
    guardPatches_.push_back({statusPatch, node.exitId});
    if (node.exitId >= sideExitOffsets_.size()) {
      sideExitOffsets_.resize(node.exitId + 1, 0);
    }
  }
  emitter_.EmitMovMemReg(X86Emitter::RSP, 0, X86Emitter::RAX);
#ifdef _WIN32
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 0x28);
#else
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#endif
  emitter_.EmitPopReg(X86Emitter::R11);
  emitter_.EmitPopReg(X86Emitter::R10);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDI);
  emitter_.EmitPopReg(X86Emitter::RSI);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);

  X86Emitter::Reg resultReg = AllocGpReg(result);
#ifdef _WIN32
  // The helper stages the 64-bit result at [rsp+0] of the pre-teardown
  // frame (the status dword lives at [rsp+0x20]); after the 0x28 release
  // and the nine pops that slot sits at rsp-112. rsp-80 is the STATUS slot
  // - reading it there returned the zero status plus stale bytes as the
  // loaded value (silent wrong ints on Win64). The SysV frame stages both
  // at [rsp+0], so rsp-80 is correct there.
  emitter_.EmitMovRegMem(resultReg, X86Emitter::RSP, -112);
#else
  emitter_.EmitMovRegMem(resultReg, X86Emitter::RSP, -80);
#endif
}

// Dict subscript store via the runtime helper (may rehash inside the
// container guard).
void TraceCompiler::CompileStoreSubscriptDict(const IrNode &node) {
  X86Emitter::Reg entityReg = GetGpReg(node.operandA);
  X86Emitter::Reg keyReg = GetGpReg(node.operandB);
  X86Emitter::Reg valueReg = GetGpReg(node.argRefs[0]);

  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::RSI);
  emitter_.EmitPushReg(X86Emitter::RDI);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  emitter_.EmitPushReg(X86Emitter::R10);
  emitter_.EmitPushReg(X86Emitter::R11);
#ifdef _WIN32
  exitStackFixup_[node.exitId] = 9 * 8 + 0x28;
#else
  exitStackFixup_[node.exitId] = 9 * 8 + 8;
#endif
  // Stage the args from the push slots (see CompileLoadSubscriptDict): the
  // entity mov would clobber a key/value source living in RCX/RDX (Win64)
  // or RDI/RSI (SysV) before their mov reads it.
#ifdef _WIN32
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 0x28);
  {
    int32_t entityOff = PushedRegSlotOffset(entityReg, 0x28);
    int32_t keyOff = PushedRegSlotOffset(keyReg, 0x28);
    int32_t valueOff = PushedRegSlotOffset(valueReg, 0x28);
    if (entityOff >= 0) {
      emitter_.EmitMovRegMem(X86Emitter::RCX, X86Emitter::RSP, entityOff);
    } else {
      emitter_.EmitMovRegReg(X86Emitter::RCX, entityReg);
    }
    if (keyOff >= 0) {
      emitter_.EmitMovRegMem(X86Emitter::RDX, X86Emitter::RSP, keyOff);
    } else {
      emitter_.EmitMovRegReg(X86Emitter::RDX, keyReg);
    }
    if (valueOff >= 0) {
      emitter_.EmitMovRegMem(X86Emitter::R8, X86Emitter::RSP, valueOff);
    } else {
      emitter_.EmitMovRegReg(X86Emitter::R8, valueReg);
    }
  }
  emitter_.EmitLeaRegRegImm8(X86Emitter::R9, X86Emitter::RSP, 0x20);
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitStoreSubscriptDict));
  emitter_.EmitCallReg(X86Emitter::RAX);
  EmitCmpDwordMemImm(X86Emitter::RSP, 0x20, 0);
#else
  emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
  {
    int32_t entityOff = PushedRegSlotOffset(entityReg, 8);
    int32_t keyOff = PushedRegSlotOffset(keyReg, 8);
    int32_t valueOff = PushedRegSlotOffset(valueReg, 8);
    if (entityOff >= 0) {
      emitter_.EmitMovRegMem(X86Emitter::RDI, X86Emitter::RSP, entityOff);
    } else {
      emitter_.EmitMovRegReg(X86Emitter::RDI, entityReg);
    }
    if (keyOff >= 0) {
      emitter_.EmitMovRegMem(X86Emitter::RSI, X86Emitter::RSP, keyOff);
    } else {
      emitter_.EmitMovRegReg(X86Emitter::RSI, keyReg);
    }
    if (valueOff >= 0) {
      emitter_.EmitMovRegMem(X86Emitter::RDX, X86Emitter::RSP, valueOff);
    } else {
      emitter_.EmitMovRegReg(X86Emitter::RDX, valueReg);
    }
  }
  emitter_.EmitLeaRegRegImm8(X86Emitter::RCX, X86Emitter::RSP, 0);
  emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitStoreSubscriptDict));
  emitter_.EmitCallReg(X86Emitter::RAX);
  EmitCmpDwordMemImm(X86Emitter::RSP, 0, 0);
#endif
  {
    size_t statusPatch = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
    guardPatches_.push_back({statusPatch, node.exitId});
    if (node.exitId >= sideExitOffsets_.size()) {
      sideExitOffsets_.resize(node.exitId + 1, 0);
    }
  }
#ifdef _WIN32
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 0x28);
#else
  emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#endif
  emitter_.EmitPopReg(X86Emitter::R11);
  emitter_.EmitPopReg(X86Emitter::R10);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDI);
  emitter_.EmitPopReg(X86Emitter::RSI);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);
}

void TraceCompiler::CompileLoadAttr(const IrNode &node, IrRef result) {
  X86Emitter::Reg objReg = GetGpReg(node.operandA);
  ssize_t flatIdx = node.constIntVal;
  if (node.resultType == IR_FLOAT) {
    // Float attr load - save GP + XMM caller-saved regs
    emitter_.EmitPushReg(X86Emitter::RAX);
    emitter_.EmitPushReg(X86Emitter::RCX);
    emitter_.EmitPushReg(X86Emitter::RDX);
    emitter_.EmitPushReg(X86Emitter::RSI);
    emitter_.EmitPushReg(X86Emitter::RDI);
    emitter_.EmitPushReg(X86Emitter::R8);
    emitter_.EmitPushReg(X86Emitter::R9);
    emitter_.EmitPushReg(X86Emitter::R10);
    emitter_.EmitPushReg(X86Emitter::R11);
    static const int kXmmSaveOff = 0;
    static const int kResultOff = 48;
    static const int kTotalSub = 56;
    emitter_.EmitSubRegImm32(X86Emitter::RSP, kTotalSub);
    EmitMovsdMemXmm(X86Emitter::RSP, kXmmSaveOff + 0, X86Emitter::XMM0);
    EmitMovsdMemXmm(X86Emitter::RSP, kXmmSaveOff + 8, X86Emitter::XMM1);
    EmitMovsdMemXmm(X86Emitter::RSP, kXmmSaveOff + 16, X86Emitter::XMM2);
    EmitMovsdMemXmm(X86Emitter::RSP, kXmmSaveOff + 24, X86Emitter::XMM3);
    EmitMovsdMemXmm(X86Emitter::RSP, kXmmSaveOff + 32, X86Emitter::XMM4);
    EmitMovsdMemXmm(X86Emitter::RSP, kXmmSaveOff + 40, X86Emitter::XMM5);
#ifdef _WIN32
    // The object ref can be a fallback call's raw result (tag still on) -
    // strip it at the load, on both ABIs.
    StageObjectArg(X86Emitter::RCX, objReg);
    emitter_.EmitMovRegImm64(X86Emitter::RDX, static_cast<uint64_t>(flatIdx));
    emitter_.EmitMovRegImm64(X86Emitter::R8, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitLeaRegRegImm8(X86Emitter::R9, X86Emitter::RSP, kResultOff);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitLoadAttrFloat));
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 32);
    emitter_.EmitCallReg(X86Emitter::RAX);
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 32);
#else
    StageObjectArg(X86Emitter::RDI, objReg);
    emitter_.EmitMovRegImm64(X86Emitter::RSI, static_cast<uint64_t>(flatIdx));
    emitter_.EmitMovRegImm64(X86Emitter::RDX, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitLeaRegRegImm8(X86Emitter::RCX, X86Emitter::RSP, kResultOff);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitLoadAttrFloat));
    emitter_.EmitCallReg(X86Emitter::RAX);
#endif
    // Non-double attribute (e.g. it became a heap-boxed int64 since
    // recording): the helper flags *status (full 64-bit write) - side exit
    // instead of using the meaningless 0.0 return. Check BEFORE staging
    // XMM0 over kResultOff.
    // The status guard runs after Win64 shadow space has been released.
    // Only the saved GP registers and the XMM save frame remain.
    exitStackFixup_[node.exitId] = 9 * 8 + kTotalSub;
    emitter_.EmitMovRegMem(X86Emitter::R11, X86Emitter::RSP, kResultOff);
    emitter_.EmitCmpRegImm32(X86Emitter::R11, 0);
    size_t statusPatch = emitter_.CurrentOffset() + 2;
    emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
    guardPatches_.push_back({statusPatch, node.exitId});
    if (node.exitId >= sideExitOffsets_.size()) {
      sideExitOffsets_.resize(node.exitId + 1, 0);
    }
    EmitMovsdMemXmm(X86Emitter::RSP, kResultOff, X86Emitter::XMM0);
    EmitMovsdXmmMem(X86Emitter::XMM0, X86Emitter::RSP, kXmmSaveOff + 0);
    EmitMovsdXmmMem(X86Emitter::XMM1, X86Emitter::RSP, kXmmSaveOff + 8);
    EmitMovsdXmmMem(X86Emitter::XMM2, X86Emitter::RSP, kXmmSaveOff + 16);
    EmitMovsdXmmMem(X86Emitter::XMM3, X86Emitter::RSP, kXmmSaveOff + 24);
    EmitMovsdXmmMem(X86Emitter::XMM4, X86Emitter::RSP, kXmmSaveOff + 32);
    EmitMovsdXmmMem(X86Emitter::XMM5, X86Emitter::RSP, kXmmSaveOff + 40);
    emitter_.EmitAddRegImm32(X86Emitter::RSP, kTotalSub);
    emitter_.EmitPopReg(X86Emitter::R11);
    emitter_.EmitPopReg(X86Emitter::R10);
    emitter_.EmitPopReg(X86Emitter::R9);
    emitter_.EmitPopReg(X86Emitter::R8);
    emitter_.EmitPopReg(X86Emitter::RDI);
    emitter_.EmitPopReg(X86Emitter::RSI);
    emitter_.EmitPopReg(X86Emitter::RDX);
    emitter_.EmitPopReg(X86Emitter::RCX);
    emitter_.EmitPopReg(X86Emitter::RAX);
    X86Emitter::XmmReg resultXmm = AllocXmmReg(result);
    EmitMovsdXmmMem(resultXmm, X86Emitter::RSP, -80);
  } else {
    // Int attr load
    emitter_.EmitPushReg(X86Emitter::RAX);
    emitter_.EmitPushReg(X86Emitter::RCX);
    emitter_.EmitPushReg(X86Emitter::RDX);
    emitter_.EmitPushReg(X86Emitter::RSI);
    emitter_.EmitPushReg(X86Emitter::RDI);
    emitter_.EmitPushReg(X86Emitter::R8);
    emitter_.EmitPushReg(X86Emitter::R9);
    emitter_.EmitPushReg(X86Emitter::R10);
    emitter_.EmitPushReg(X86Emitter::R11);
    // The status-check Jcc below fires with these 9 pushes (+ the per-arch
    // helper frame) still on the stack - the side-exit stub must discard
    // them before its register pops. Win64: shadow space; SysV: alignment.
#ifdef _WIN32
    exitStackFixup_[node.exitId] = 9 * 8 + 0x28;
#else
    exitStackFixup_[node.exitId] = 9 * 8 + 8;
#endif
#ifdef _WIN32
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 0x28);
    StageObjectArg(X86Emitter::RCX, objReg);
    emitter_.EmitMovRegImm64(X86Emitter::RDX, static_cast<uint64_t>(flatIdx));
    emitter_.EmitMovRegImm64(X86Emitter::R8, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitLeaRegRegImm8(X86Emitter::R9, X86Emitter::RSP, 0x20);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitLoadAttrInt));
    emitter_.EmitCallReg(X86Emitter::RAX);
    // Non-int attribute (slot became a double since recording) or bad flat
    // index: the helper flags *status (an int32_t - only the low 4 bytes of
    // the slot are written) - side exit instead of using the meaningless 0
    // return. Compare the status DWORD in memory directly: loading the full
    // 64-bit slot (the old EmitMovRegMem + EmitCmpRegImm32 shape) pulled the
    // stale high 4 bytes from the previous iteration's result into the
    // comparison and spuriously side-exited; the arm64
    // equivalent needed the same fix. Check BEFORE staging the result, which lands on the same
    // slot as the status dword.
    // The Jcc fires with the 9 pushes + shadow space still on the stack -
    // the side-exit stub must discard them before its register pops.
    EmitCmpDwordMemImm(X86Emitter::RSP, 0x20, 0);
    {
      size_t statusPatch = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
      guardPatches_.push_back({statusPatch, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
    }
    emitter_.EmitMovMemReg(X86Emitter::RSP, 0x20, X86Emitter::RAX);
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 0x28);
#else
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
    StageObjectArg(X86Emitter::RDI, objReg);
    emitter_.EmitMovRegImm64(X86Emitter::RSI, static_cast<uint64_t>(flatIdx));
    emitter_.EmitMovRegImm64(X86Emitter::RDX, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitLeaRegRegImm8(X86Emitter::RCX, X86Emitter::RSP, 0);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitLoadAttrInt));
    emitter_.EmitCallReg(X86Emitter::RAX);
    // Same status check as the _WIN32 branch above (32-bit in-memory compare:
    // the helper writes only the low 4 bytes), before the result is staged
    // over the status slot.
    EmitCmpDwordMemImm(X86Emitter::RSP, 0, 0);
    {
      size_t statusPatch = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x05, 0);  // JNE -> side exit
      guardPatches_.push_back({statusPatch, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
    }
    emitter_.EmitMovMemReg(X86Emitter::RSP, 0, X86Emitter::RAX);
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#endif
    emitter_.EmitPopReg(X86Emitter::R11);
    emitter_.EmitPopReg(X86Emitter::R10);
    emitter_.EmitPopReg(X86Emitter::R9);
    emitter_.EmitPopReg(X86Emitter::R8);
    emitter_.EmitPopReg(X86Emitter::RDI);
    emitter_.EmitPopReg(X86Emitter::RSI);
    emitter_.EmitPopReg(X86Emitter::RDX);
    emitter_.EmitPopReg(X86Emitter::RCX);
    emitter_.EmitPopReg(X86Emitter::RAX);
    X86Emitter::Reg resultReg = AllocGpReg(result);
    emitter_.EmitMovRegMem(resultReg, X86Emitter::RSP, -80);
  }
}

void TraceCompiler::CompileStoreAttr(const IrNode &node) {
  X86Emitter::Reg objReg = GetGpReg(node.operandA);
  ssize_t flatIdx = node.constIntVal;

  // Save caller-saved registers
  emitter_.EmitPushReg(X86Emitter::RAX);
  emitter_.EmitPushReg(X86Emitter::RCX);
  emitter_.EmitPushReg(X86Emitter::RDX);
  emitter_.EmitPushReg(X86Emitter::RSI);
  emitter_.EmitPushReg(X86Emitter::RDI);
  emitter_.EmitPushReg(X86Emitter::R8);
  emitter_.EmitPushReg(X86Emitter::R9);
  emitter_.EmitPushReg(X86Emitter::R10);
  emitter_.EmitPushReg(X86Emitter::R11);

  // Offset (relative to RSP after `sub rsp, subBytes`) of the stack slot holding
  // the register's value pushed above. The 9-register push sequence spills every
  // caller-saved register; reading the value operand from its slot makes the stub
  // immune to register/argument-register aliasing (e.g. valReg == RCX being
  // clobbered by `mov rcx, objReg` before the value is read).
  auto pushedGpSlotOffset = [](X86Emitter::Reg reg, int32_t subBytes) -> int32_t {
    switch (reg) {
      case X86Emitter::R11:
        return subBytes + 0x00;
      case X86Emitter::R10:
        return subBytes + 0x08;
      case X86Emitter::R9:
        return subBytes + 0x10;
      case X86Emitter::R8:
        return subBytes + 0x18;
      case X86Emitter::RDI:
        return subBytes + 0x20;
      case X86Emitter::RSI:
        return subBytes + 0x28;
      case X86Emitter::RDX:
        return subBytes + 0x30;
      case X86Emitter::RCX:
        return subBytes + 0x38;
      case X86Emitter::RAX:
        return subBytes + 0x40;
      default:
        return -1;  // callee-saved; the register survives the helper call
    }
  };

  // Status-failure bookkeeping for this store: the operands' in-flight
  // locations, refined by the branch below (the float branch stages its
  // value into the fixed [rsp+0] slot, int stores keep it in the spill
  // area or a callee-saved register). Nodes without a redo exit (inlined
  // method-body stores) keep the old shape: the helper's status was never
  // checked there and the loop-head replay on failure would double their
  // callee-side effects.
  AttrRedoStub redo{};
  redo.exitId = node.exitId;
  redo.valIsFloat = node.operandB.type == IR_FLOAT;
  redo.pushObj = node.jumpTarget == 0;  // 1 marks the fused load-local-store form
  redo.objReg = static_cast<uint8_t>(objReg);
  redo.objSpillOff = pushedGpSlotOffset(objReg, 0);
  redo.valReg = 0;
  redo.valSpillOff = -1;
  if (!redo.valIsFloat) {
    redo.valReg = static_cast<uint8_t>(GetGpReg(node.operandB));
    redo.valSpillOff = pushedGpSlotOffset(static_cast<X86Emitter::Reg>(redo.valReg), 0);
  }
  const bool checkStatus = node.exitId != 0;

  if (node.operandB.type == IR_INT) {
    // Int store: value in GP register
    X86Emitter::Reg valReg = GetGpReg(node.operandB);
    bool valSpilled = valReg == X86Emitter::RAX || valReg == X86Emitter::RCX || valReg == X86Emitter::RDX ||
                      valReg == X86Emitter::RSI || valReg == X86Emitter::RDI || valReg == X86Emitter::R8 ||
                      valReg == X86Emitter::R9 || valReg == X86Emitter::R10 || valReg == X86Emitter::R11;
#ifdef _WIN32
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 0x38);
    StageObjectArg(X86Emitter::RCX, objReg);
    emitter_.EmitMovRegImm64(X86Emitter::RDX, static_cast<uint64_t>(flatIdx));
    if (valSpilled) {
      emitter_.EmitMovRegMem(X86Emitter::R8, X86Emitter::RSP, pushedGpSlotOffset(valReg, 0x38));
    } else {
      emitter_.EmitMovRegReg(X86Emitter::R8, valReg);
    }
    emitter_.EmitMovRegImm64(X86Emitter::R9, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitLeaRegRegImm8(X86Emitter::RAX, X86Emitter::RSP, 0x28);
    emitter_.EmitMovMemReg(X86Emitter::RSP, 0x20, X86Emitter::RAX);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitStoreAttrInt));
    emitter_.EmitCallReg(X86Emitter::RAX);
    redo.objSpillOff = pushedGpSlotOffset(objReg, 0x38);
    redo.valSpillOff = pushedGpSlotOffset(valReg, 0x38);
    if (checkStatus) {
      // Status check while the in-flight frame is still up: a failed store
      // (out-of-range flat index or a different-class receiver) must not
      // silently drop or misdirect the write - the redo stub re-arms the
      // operands and the interpreter re-executes the store with its full
      // semantics.
      EmitCmpDwordMemImm(X86Emitter::RSP, 0x28, 0);
      size_t statusPatch = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x05, 0);  // JNE -> redo stub
      attrRedoPatches_.push_back({statusPatch, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
      exitStackFixup_[node.exitId] = 9 * 8 + 0x38;
    }
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 0x38);
#else
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
    StageObjectArg(X86Emitter::RDI, objReg);
    emitter_.EmitMovRegImm64(X86Emitter::RSI, static_cast<uint64_t>(flatIdx));
    if (valSpilled) {
      emitter_.EmitMovRegMem(X86Emitter::RDX, X86Emitter::RSP, pushedGpSlotOffset(valReg, 8));
    } else {
      emitter_.EmitMovRegReg(X86Emitter::RDX, valReg);
    }
    emitter_.EmitMovRegImm64(X86Emitter::RCX, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitLeaRegRegImm8(X86Emitter::R8, X86Emitter::RSP, 0);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitStoreAttrInt));
    emitter_.EmitCallReg(X86Emitter::RAX);
    redo.objSpillOff = pushedGpSlotOffset(objReg, 8);
    redo.valSpillOff = pushedGpSlotOffset(valReg, 8);
    if (checkStatus) {
      EmitCmpDwordMemImm(X86Emitter::RSP, 0, 0);
      size_t statusPatch = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x05, 0);  // JNE -> redo stub
      attrRedoPatches_.push_back({statusPatch, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
      exitStackFixup_[node.exitId] = 9 * 8 + 8;
    }
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#endif
  } else {
    // Float store: value in XMM register, staged through [rsp+0]
    X86Emitter::XmmReg valXmm = GetXmmReg(node.operandB);
    redo.valSpillOff = 0;  // the staged double bits at [rsp+0]
#ifdef _WIN32
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 0x38);
    EmitMovsdMemXmm(X86Emitter::RSP, 0, valXmm);
    StageObjectArg(X86Emitter::RCX, objReg);
    emitter_.EmitMovRegImm64(X86Emitter::RDX, static_cast<uint64_t>(flatIdx));
    EmitMovsdXmmMem(X86Emitter::XMM2, X86Emitter::RSP, 0);
    emitter_.EmitMovRegImm64(X86Emitter::R9, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitLeaRegRegImm8(X86Emitter::RAX, X86Emitter::RSP, 0x28);
    emitter_.EmitMovMemReg(X86Emitter::RSP, 0x20, X86Emitter::RAX);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitStoreAttrFloat));
    emitter_.EmitCallReg(X86Emitter::RAX);
    redo.objSpillOff = pushedGpSlotOffset(objReg, 0x38);
    if (checkStatus) {
      EmitCmpDwordMemImm(X86Emitter::RSP, 0x28, 0);
      size_t statusPatch = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x05, 0);  // JNE -> redo stub
      attrRedoPatches_.push_back({statusPatch, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
      exitStackFixup_[node.exitId] = 9 * 8 + 0x38;
    }
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 0x38);
#else
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 24);
    EmitMovsdMemXmm(X86Emitter::RSP, 0, valXmm);
    StageObjectArg(X86Emitter::RDI, objReg);
    emitter_.EmitMovRegImm64(X86Emitter::RSI, static_cast<uint64_t>(flatIdx));
    EmitMovsdXmmMem(X86Emitter::XMM0, X86Emitter::RSP, 0);
    // SysV: the double argument takes XMM0 without shifting the integer
    // slots - after objPtr (RDI) and flatIdx (RSI) the helper's
    // recordedClassCodeIndex lands in RDX and its status pointer in RCX,
    // the same order the arm64 backend emits (X2/X3) and the Win64 path
    // (R9/[rsp+0x20]). Putting the class index in RCX made the helper
    // dereference it as the status pointer (a fault at the small index
    // value); putting the status in R8 left it unread.
    emitter_.EmitMovRegImm64(X86Emitter::RDX, static_cast<uint64_t>(node.runtimeFuncId));
    emitter_.EmitLeaRegRegImm8(X86Emitter::RCX, X86Emitter::RSP, 8);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitStoreAttrFloat));
    emitter_.EmitCallReg(X86Emitter::RAX);
    redo.objSpillOff = pushedGpSlotOffset(objReg, 24);
    if (checkStatus) {
      EmitCmpDwordMemImm(X86Emitter::RSP, 8, 0);
      size_t statusPatch = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x05, 0);  // JNE -> redo stub
      attrRedoPatches_.push_back({statusPatch, node.exitId});
      if (node.exitId >= sideExitOffsets_.size()) {
        sideExitOffsets_.resize(node.exitId + 1, 0);
      }
      exitStackFixup_[node.exitId] = 9 * 8 + 24;
    }
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 24);
#endif
  }
  if (checkStatus) {
    attrRedoStubs_.push_back(redo);
  }

  emitter_.EmitPopReg(X86Emitter::R11);
  emitter_.EmitPopReg(X86Emitter::R10);
  emitter_.EmitPopReg(X86Emitter::R9);
  emitter_.EmitPopReg(X86Emitter::R8);
  emitter_.EmitPopReg(X86Emitter::RDI);
  emitter_.EmitPopReg(X86Emitter::RSI);
  emitter_.EmitPopReg(X86Emitter::RDX);
  emitter_.EmitPopReg(X86Emitter::RCX);
  emitter_.EmitPopReg(X86Emitter::RAX);
}

void TraceCompiler::EmitAttrRedoStubs() {
  for (const AttrRedoStub &stub : attrRedoStubs_) {
    size_t stubStart = emitter_.CurrentOffset();
    // Args: RDI = raw tagged object slot (0 when the store reads its object
    // from a local), RSI = raw value bits, EDX = isFloat. Every caller-saved
    // register is spilled at this point (the in-flight frame is still up), so
    // using them as argument registers is safe; the generic stub's restore
    // sequence reads everything from the stack.
    if (stub.pushObj) {
      if (stub.objSpillOff >= 0) {
        emitter_.EmitMovRegMem(X86Emitter::RDI, X86Emitter::RSP, stub.objSpillOff);
      } else {
        emitter_.EmitMovRegReg(X86Emitter::RDI, static_cast<X86Emitter::Reg>(stub.objReg));
      }
      // The IR register may hold the tag-stripped receiver (object loads
      // strip at the load), while the replay contract re-arms a tagged slot
      // (FromRawAdoptRef decodes the tag). Rebuild the object tag; a null
      // receiver stays null so the re-executed store reports it itself.
      emitter_.EmitMovRegImm64(X86Emitter::R11, lang::vm::Slot::kPtrMask);
      emitter_.EmitAndRegReg(X86Emitter::RDI, X86Emitter::R11);
      emitter_.EmitTestRegReg(X86Emitter::RDI, X86Emitter::RDI);
      size_t nullPatch = emitter_.CurrentOffset() + 2;
      emitter_.EmitJcc(0x04, 0);  // JE -> skip retag (null receiver)
      emitter_.EmitMovRegImm64(X86Emitter::R11, lang::vm::Slot::kTagObject);
      emitter_.EmitOrRegReg(X86Emitter::RDI, X86Emitter::R11);
      emitter_.PatchJccOffset(nullPatch,
                              static_cast<int32_t>(emitter_.CurrentOffset()) - static_cast<int32_t>(nullPatch) - 4);
    } else {
      emitter_.EmitMovRegImm64(X86Emitter::RDI, 0);
    }
    if (stub.valSpillOff >= 0) {
      emitter_.EmitMovRegMem(X86Emitter::RSI, X86Emitter::RSP, stub.valSpillOff);
    } else {
      emitter_.EmitMovRegReg(X86Emitter::RSI, static_cast<X86Emitter::Reg>(stub.valReg));
    }
    emitter_.EmitMovRegImm32(X86Emitter::RDX, stub.valIsFloat ? 1 : 0);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitReplayStoreAttr));
    emitter_.EmitCallReg(X86Emitter::RAX);
    // Join the generic side-exit stub: it discards the in-flight frame
    // (exitStackFixup_), restores the prologue-saved registers and calls the
    // handler with this exit's resume pc (the store's own pc).
    size_t jmpField = emitter_.CurrentOffset() + 1;
    emitter_.EmitJmp(0);
    int32_t target = sideExitOffsets_[stub.exitId] != 0 ? static_cast<int32_t>(sideExitOffsets_[stub.exitId]) : 0;
    emitter_.PatchJmpOffset(jmpField, target - static_cast<int32_t>(jmpField) - 4);
    for (auto &p : attrRedoPatches_) {
      if (p.second == stub.exitId) {
        emitter_.PatchJccOffset(p.first, static_cast<int32_t>(stubStart) - static_cast<int32_t>(p.first) - 4);
      }
    }
  }
  attrRedoStubs_.clear();
  attrRedoPatches_.clear();
}

void TraceCompiler::EmitSideExitStubs() {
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

    // Discard in-flight helper-frame bytes first (see exitStackFixup_): the
    // guard fired mid-instruction with the instruction's caller-saved pushes
    // still live, and the restore sequence below assumes the prologue stack
    // state.
    auto fixup = exitStackFixup_.find(exitId);
    if (fixup != exitStackFixup_.end() && fixup->second != 0) {
      emitter_.EmitAddRegImm32(X86Emitter::RSP, fixup->second);
    }

    // Store-overflow commits run BEFORE the register restore sequence: the
    // interpreter resumes past the store instruction, so the boxed value must
    // be committed here while the full int64 is still live in its IR register
    // and RBX still holds the vars base. Nothing below depends on the
    // caller-saved registers this trampoline clobbers (the restore sequence
    // pops from the stack, and the handler args are set fresh afterwards).
    const StoreCommitInfo *commit = nullptr;
    for (const auto &ci : storeCommits_) {
      if (ci.exitId == exitId) {
        commit = &ci;
        break;
      }
    }
    if (commit != nullptr) {
#ifdef _WIN32
      // Win64 args: RCX = varsBase, RDX = localIndex, R8 = value.
      emitter_.EmitMovRegReg(X86Emitter::R8, static_cast<X86Emitter::Reg>(commit->valueReg));
      emitter_.EmitMovRegReg(X86Emitter::RCX, X86Emitter::RBX);
      emitter_.EmitMovRegImm32(X86Emitter::RDX, static_cast<int32_t>(commit->localIndex));
#else
      // SysV args: RDI = varsBase, RSI = localIndex, RDX = value. The value is
      // captured into RDX first: its source register may be RDI/RSI/RAX, which
      // the following arg setup overwrites.
      emitter_.EmitMovRegReg(X86Emitter::RDX, static_cast<X86Emitter::Reg>(commit->valueReg));
      emitter_.EmitMovRegReg(X86Emitter::RDI, X86Emitter::RBX);
      emitter_.EmitMovRegImm32(X86Emitter::RSI, static_cast<int32_t>(commit->localIndex));
#endif
      emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitCommitBoxedLocalAt));
      emitter_.EmitCallReg(X86Emitter::RAX);
    }

#ifdef _WIN32
    EmitMovsdXmmMem(X86Emitter::XMM15, X86Emitter::RSP, 56);
    EmitMovsdXmmMem(X86Emitter::XMM14, X86Emitter::RSP, 48);
    EmitMovsdXmmMem(X86Emitter::XMM13, X86Emitter::RSP, 40);
    EmitMovsdXmmMem(X86Emitter::XMM12, X86Emitter::RSP, 32);
    EmitMovsdXmmMem(X86Emitter::XMM11, X86Emitter::RSP, 24);
    EmitMovsdXmmMem(X86Emitter::XMM10, X86Emitter::RSP, 16);
    EmitMovsdXmmMem(X86Emitter::XMM9, X86Emitter::RSP, 8);
    EmitMovsdXmmMem(X86Emitter::XMM8, X86Emitter::RSP, 0);
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 64);
    emitter_.EmitPopReg(X86Emitter::RAX);
#else
    // The Linux prologue ends with an alignment `sub rsp, 8`, so the stack sits
    // 8 bytes above the saved register slots here. Skip that gap so the register
    // pops below restore exactly what the prologue pushed.
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#endif
    emitter_.EmitPopReg(X86Emitter::R15);
    emitter_.EmitPopReg(X86Emitter::R14);
    emitter_.EmitPopReg(X86Emitter::R13);
    emitter_.EmitPopReg(X86Emitter::R12);
    emitter_.EmitPopReg(X86Emitter::RBP);
    emitter_.EmitPopReg(X86Emitter::RBX);

#ifdef _WIN32
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
#endif

#ifdef _WIN32
    emitter_.EmitMovRegImm64(X86Emitter::RCX, static_cast<uint64_t>(exit.codeIndex));
    emitter_.EmitMovRegImm32(X86Emitter::RDX, exit.pc);
    emitter_.EmitMovRegImm32(X86Emitter::R8, static_cast<uint32_t>(exit.exitId));
    emitter_.EmitMovRegImm32(X86Emitter::R9, exit.tracePc);
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 32);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitSideExitHandler));
    emitter_.EmitCallReg(X86Emitter::RAX);
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 32);
#else
    // With the prologue's alignment gap already skipped above, the six pops have
    // restored the entry rsp. Reserve 8 bytes so the call site is 16-byte aligned,
    // then add them back before the final `ret`.
    emitter_.EmitMovRegImm64(X86Emitter::RDI, static_cast<uint64_t>(exit.codeIndex));
    emitter_.EmitMovRegImm32(X86Emitter::RSI, exit.pc);
    emitter_.EmitMovRegImm32(X86Emitter::RDX, static_cast<uint32_t>(exit.exitId));
    emitter_.EmitMovRegImm32(X86Emitter::RCX, exit.tracePc);
    emitter_.EmitMovRegImm64(X86Emitter::RAX, reinterpret_cast<uint64_t>(JitSideExitHandler));
    emitter_.EmitSubRegImm32(X86Emitter::RSP, 8);
    emitter_.EmitCallReg(X86Emitter::RAX);
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#endif

#ifdef _WIN32
    emitter_.EmitAddRegImm32(X86Emitter::RSP, 8);
#endif
    emitter_.EmitRet();
  }
}

void TraceCompiler::PatchGuardJumps() {
  for (size_t guardIdx = 0; guardIdx < guardPatches_.size(); ++guardIdx) {
    const GuardPatchInfo &info = guardPatches_[guardIdx];
    size_t patchOff = info.patchOffset;
    uint32_t exitId = info.exitId;
    if (exitId < sideExitOffsets_.size() && sideExitOffsets_[exitId] != 0) {
      int32_t targetOffset = static_cast<int32_t>(sideExitOffsets_[exitId]) - static_cast<int32_t>(patchOff) - 4;
      emitter_.PatchJccOffset(patchOff, targetOffset);
    }
  }
}

}  // namespace jit
}  // namespace lang
