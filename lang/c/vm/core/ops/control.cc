/**
 * Copyright 2024 ZQH
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// Control-flow and exception instructions: jumps and the try/throw
// machinery, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "jit/ir.h"
#include "jit/trace_recorder.h"
#include "jit/trace_compiler_arch.h"
#include "jit/jit_runtime.h"
#include "jit/jit_stats.h"

#include <cstring>
#include <utility>
#include <vector>

namespace lang {
namespace vm {

namespace {
// Nonzero setjmp return tag distinguishing a fast-transport landing from the
// initial arm of the jmp buffer.
constexpr int kFastThrowTag = 1;
}  // namespace

void VM::InstJumpTrue(ssize_t offset) {
  LOG_D << "offset: " << offset;
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty for JumpTrue", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  bool condition;
  // Shared truth table with JumpFalse/unary-not (vm.h): keeps every
  // truthiness site in sync (strings/bytes via carried byte length,
  // containers rejected).
  if (!SlotConditionTruth(CurrentStack().Back(), condition)) {
    throw TypeError("the condition type is not usable as boolean: '" + ToString(CurrentStack().Back()) + "'.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (condition) {
    LOG_D << "Jump from " << E().frame_->pc << " to " << offset;
    E().frame_->pc = offset;
    E().AnchorIP();
  }
  CurrentStack().PopBack();
}

// Change the pc to offset if the condition is false.
void VM::InstJumpFalse(ssize_t offset) {
  LOG_D << "offset: " << offset;
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty for JumpFalse", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  bool condition;
  // Shared truth table with JumpTrue/unary-not (vm.h): keeps every
  // truthiness site in sync (strings/bytes via carried byte length,
  // containers rejected).
  if (!SlotConditionTruth(CurrentStack().Back(), condition)) {
    throw TypeError("the condition type is not usable as boolean: '" + ToString(CurrentStack().Back()) + "'.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  LOG_D << "condition: " << condition;
  if (!condition) {
    LOG_D << "Jump from " << E().frame_->pc << " to " << offset;
    E().frame_->pc = offset;
    E().AnchorIP();
  }
  CurrentStack().PopBack();
}

// Change the pc unconditionally.
bool VM::IsJitTraceableLoop(size_t codeIndex, size_t loopPc) {
  if (debugActive_) {
    // A debug callback with breakpoints or step mode must see every line:
    // CheckDebugBreak fires per instruction in the interpreter only, and a
    // compiled trace bypasses it entirely (a breakpoint inside a traced loop
    // would never trigger). Debug-attached loops stay interpreted.
    return false;
  }
  if (E().untraceable_.Contains(JitHotKey(codeIndex, loopPc)) > 0) {
    return false;
  }
  const auto &code = codes_[codeIndex];
  if (loopPc >= code.insts.size()) {
    return false;
  }
  // Module-frame loops must stay interpreted: every named var of a module
  // frame is a module global, and compiled traces write the vars array
  // directly, bypassing SyncModuleAttr. Function-frame LoadGlobal readers
  // resolve through the module namespace attrs and would see a stale value
  // (test_http_post_streaming_large.al: the http handler read the pre-loop
  // bigBody). All benchmark hot loops live in function frames, so this gate
  // does not affect JIT coverage there.
  if (code.type == CodeModule) {
    return false;
  }
  static const std::unordered_set<Inst> traceableInsts = {Inst_LoadConst,
                                                          Inst_ClearSlot,
                                                          Inst_LoadLocal,
                                                          Inst_StoreLocal,
                                                          Inst_StoreLocalFast,
                                                          Inst_BinaryAdd,
                                                          Inst_BinarySub,
                                                          Inst_BinaryMul,
                                                          Inst_BinaryDiv,
                                                          Inst_BinaryMod,
                                                          Inst_BinaryAddConst,
                                                          Inst_BinarySubConst,
                                                          Inst_BinaryMulConst,
                                                          Inst_BinaryDivConst,
                                                          Inst_BinaryAddInt,
                                                          Inst_BinarySubInt,
                                                          Inst_BinaryMulInt,
                                                          Inst_BinaryModInt,
                                                          Inst_BinaryMulConstInt,
                                                          Inst_BinaryDivConstInt,
                                                          Inst_CompareJumpFalse,
                                                          Inst_CompareLocalConstJumpFalse,
                                                          Inst_CompareLocalLocalJumpFalse,
                                                          Inst_IncLocal,
                                                          Inst_IncLocalInt,
                                                          Inst_IncLocalFloat,
                                                          Inst_DecLocalInt,
                                                          Inst_MulLocalInt,
                                                          Inst_DivLocalInt,
                                                          Inst_ArithAddLocal,
                                                          Inst_ArithSubLocal,
                                                          Inst_ArithMulLocal,
                                                          Inst_ArithDivLocal,
                                                          Inst_LoadSubscript,
                                                          Inst_StoreSubscript,
                                                          Inst_LoadAttr,
                                                          Inst_LoadAttrImm,
                                                          Inst_LoadLocalAttrImm,
                                                          Inst_LoadAttrReturn,
                                                          Inst_StoreAttr,
                                                          Inst_StoreAttrImm,
                                                          Inst_LoadLocalStoreAttrImm,
                                                          Inst_PopTop,
                                                          Inst_CallMethodImm,
                                                          Inst_LoadLocalCallMethodImm,
                                                          Inst_LoadGlobal,
                                                          Inst_NewObject};
  for (size_t pc = loopPc; pc < code.insts.size(); pc++) {
    auto instType = code.insts[pc].inst;
    if (instType == Inst_Jump) {
      ssize_t jumpOffset = code.insts[pc].offset;
      if (jumpOffset == static_cast<ssize_t>(loopPc)) {
        break;
      }
      if (jumpOffset < static_cast<ssize_t>(pc)) {
        continue;
      }
      continue;
    }
    if (instType == Inst_LoadIntrin) {
      // Only the pure int() conversion is recordable (identity on int,
      // guarded truncation on float - see TraceRecorder's Inst_CallIntrin).
      // Every other intrinsic is side-effecting or shape-unknown and keeps
      // the loop untraceable.
      if (static_cast<ssize_t>(code.insts[pc].offset) == static_cast<ssize_t>(intrinsic::IntrinsicType_int)) {
        continue;
      }
      return false;
    }
    if (instType == Inst_CallIntrin) {
      // The recorder decides per shape (the intrinsic slot is identified
      // from the marker the LoadIntrin recording pushed).
      continue;
    }
    // Iteration-start resets mark body bindings as unassigned; a compiled
    // trace must never serve the previous iteration's value across a reset.
    if (instType == Inst_ResetSlot) {
      return false;
    }
    // Property accessor accesses stay interpreted: the generic handlers
    // dispatch into user getter/setter code, which a compiled trace cannot
    // represent. The generic symIdx forms carry the name; fused Imm forms
    // never occur for accessor names outside the accessor's own body (whose
    // direct slot reads are plain Imm and stay recordable).
    if (instType == Inst_LoadAttr || instType == Inst_StoreAttr) {
      const ssize_t sym = code.insts[pc].offset;
      const size_t pcc = code.parentClassCodeIndex;
      if (sym >= 0 && static_cast<size_t>(sym) < code.symbols.size() && pcc > 0 && pcc < codes_.size() &&
          (codes_[pcc].classGetterNames.count(code.symbols[static_cast<size_t>(sym)]) > 0 ||
           codes_[pcc].classSetterNames.count(code.symbols[static_cast<size_t>(sym)]) > 0)) {
        return false;
      }
    }
    if (traceableInsts.count(instType) > 0) {
      continue;
    }
    return false;
  }
  return true;
}

void VM::InstCloseSlotUpvalue(ssize_t offset) {
  if (offset < 0) {
    return;
  }
  const size_t slotIdx = static_cast<size_t>(offset);
  if (slotIdx >= LocalVars().size()) {
    throw IndexError("CloseSlotUpvalue local index out of bounds", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }
  CloseUpvalueForSlot(&LocalVars()[slotIdx]);
}

void VM::InstClearSlot(ssize_t offset) {
  if (offset < 0) {
    return;
  }
  const size_t slotIdx = static_cast<size_t>(offset);
  // Grow like InstStoreLocal: a module frame's vars array can be shorter
  // than the compile-time pool (eval-appended globals); growing closes the
  // frame's open upvalues first so they never point at freed storage.
  GrowFrameVars(slotIdx);
  LocalVars()[slotIdx] = Slot::Void();
}

void VM::InstResetSlot(ssize_t offset) {
  if (offset < 0) {
    return;
  }
  const size_t slotIdx = static_cast<size_t>(offset);
  // Same growth discipline as InstClearSlot: the frame vars array can be
  // shorter than the compile-time pool.
  GrowFrameVars(slotIdx);
  // SlotInvalid marks the binding as not-yet-assigned in this iteration. The
  // load paths (LoadLocal / LoadName / the coroutine interpreter's hot forms)
  // consult IsResetSlot and raise NameError instead of falling through to an
  // outer frame's same-name binding or serving the previous iteration's
  // stale value.
  LocalVars()[slotIdx] = Slot();
}

bool VM::IsResetSlot(ssize_t offset) {
  if (offset < 0 || E().frame_ == nullptr) {
    return false;
  }
  const size_t codeIndex = E().frame_->code;
  {
    std::lock_guard<std::mutex> lock(resetSlotsMutex_);
    auto it = resetSlotsByCode_.find(codeIndex);
    if (it != resetSlotsByCode_.end()) {
      return it->second.count(offset) > 0;
    }
  }
  std::unordered_set<ssize_t> slots;
  if (codeIndex < codes_.size()) {
    for (const auto &inst : codes_[codeIndex].insts) {
      if (inst.inst == Inst_ResetSlot && inst.offset >= 0) {
        slots.insert(inst.offset);
      }
    }
  }
  std::lock_guard<std::mutex> lock(resetSlotsMutex_);
  auto [it, inserted] = resetSlotsByCode_.emplace(codeIndex, std::move(slots));
  return it->second.count(offset) > 0;
}

void VM::ThrowResetSlotReadError(ssize_t offset) {
  const auto &syms = LocalSyms();
  const std::string name =
    (offset >= 0 && static_cast<size_t>(offset) < syms.size()) ? syms[static_cast<size_t>(offset)] : "?";
  throw NameError("not defined symbol: '" + name + "'.", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                  GetCurrentColLen());
}

bool VM::IsBlockScopedSym(ssize_t offset) {
  if (offset < 0 || E().frame_ == nullptr) {
    return false;
  }
  const size_t codeIndex = E().frame_->code;
  if (codeIndex >= codes_.size()) {
    return false;
  }
  const auto &blockScoped = codes_[codeIndex].blockScopedSyms;
  return blockScoped.count(offset) > 0;
}

void VM::InstJump(ssize_t offset) {
  LOG_D << "offset: " << offset;

  size_t prevPc = E().frame_->pc;
  LOG_D << "Jump from " << E().frame_->pc << " to " << offset;
  E().frame_->pc = offset;
  E().AnchorIP();

  if (jitEnabled_ && offset < static_cast<ssize_t>(prevPc)) {
    uint64_t key = JitHotKey(E().frame_->code, static_cast<size_t>(offset));

    auto *tracePtr = E().jitTraceCache_.Find(key);
    if (tracePtr != nullptr) {
      // An eviction requested from another thread is applied here, before
      // the cached trace can run.
      JitSyncEviction();
      tracePtr = E().jitTraceCache_.Find(key);
    }
    if (tracePtr != nullptr) {
      auto *trace = *tracePtr;
      if (trace != nullptr && trace->isCompiled && trace->nativeCode != nullptr) {
        // Ensure E().frameStack_ has capacity for nested method calls during JIT execution
        if (E().frameStack_.size() <= E().frameDepth_ + 16) {
          E().frameStack_.reserve(E().frameDepth_ + 64);
          E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
        }
        currentVmForJit_ = this;
        ReclaimOrphanedTracesIfSafe();
        Slot *varsBase = E().frame_->vars.data();
        Frame *framePtr = E().frame_;
        auto traceEntry = reinterpret_cast<void (*)(Slot *, Frame *)>(trace->nativeCode + trace->nativeEntryOffset);
        E().jitExecDepth_.fetch_add(1, std::memory_order_relaxed);
        traceEntry(varsBase, framePtr);
        E().jitExecDepth_.fetch_sub(1, std::memory_order_relaxed);
        E().AnchorIP();
        if (jit::JitStatsEnabled()) {
          jit::JitStatsInstance().traceEntries.fetch_add(1, std::memory_order_relaxed);
          jit::JitStatsInstance().LoopBump(key, 6);
        }
        E().jitTraceFitness_[key].first++;
        return;
      }
      return;
    }

    if (E().untraceable_.Contains(key) > 0) {
      return;
    }
    if (JitDisabled()) {
      return;
    }

    uint64_t hotKey = JitHotKey(E().frame_->code, static_cast<size_t>(offset));
    auto &counter = E().hotCounters_[hotKey];
    ++counter;
    if (counter == kHotThreshold && !E().jitRecording_) {
      if (!IsJitTraceableLoop(E().frame_->code, static_cast<size_t>(offset))) {
        E().untraceable_.Insert(key);
        E().hotCounters_.erase(hotKey);
        if (jit::JitStatsEnabled()) {
          jit::JitStatsInstance().whitelistRejects.fetch_add(1, std::memory_order_relaxed);
          jit::JitStatsInstance().LoopBump(key, 3);
        }
        return;
      }
      E().jitRecording_ = true;
      E().jitTraceFitness_.erase(key);
      if (E().jitRecorder_ == nullptr) {
        E().jitRecorder_ = new jit::TraceRecorder(*this);
      }
      E().jitRecorder_->Start(E().frame_->code, static_cast<size_t>(offset));
    }
  }
}

// Eviction request (debug attach, a container becoming observed). Debug
// attach needs every line to run interpreted (CheckDebugBreak fires per
// instruction in the interpreter only); compiled traces bypass the container
// observation layer. The request is published by bumping the epoch; the
// calling executor drops its own caches here and every other executor drops
// its own in JitSyncEviction, on the thread that owns the caches. The caches
// are plain containers, so clearing another executor's from here raced that
// thread's own inserts (a freed hash node read by its owner). Park instead
// of delete: another worker may be executing a trace right now and the mmap
// cannot go away under it - the same protocol the side-exit eviction uses.
void VM::EvictJitTracesOnExec(VMExec *exec) {
  if (exec == nullptr) {
    return;
  }
  exec->jitTraceCache_.ForEach([&](const uint64_t &key, jit::Trace *&trace) {
    if (trace != nullptr) {
      trace->isCompiled = false;
      {
        std::lock_guard<std::mutex> orphanLock(jitOrphanMutex_);
        orphanedTraces_.push_back(trace);
      }
      trace = nullptr;
      if (jit::JitStatsEnabled()) {
        jit::JitStatsInstance().evictions.fetch_add(1, std::memory_order_relaxed);
      }
    }
  });
  exec->jitTraceCache_.Clear();
  exec->hotCounters_.clear();
  exec->jitTraceFitness_.clear();
}

void VM::EvictJitTracesForDebug() {
  jitEvictEpoch_.fetch_add(1, std::memory_order_release);
  VMExec &exec = E();
  EvictJitTracesOnExec(&exec);
  exec.jitEvictEpochSeen_ = jitEvictEpoch_.load(std::memory_order_relaxed);
}

void VM::JitSyncEviction() {
  VMExec &exec = E();
  const uint64_t epoch = jitEvictEpoch_.load(std::memory_order_acquire);
  if (exec.jitEvictEpochSeen_ == epoch) {
    return;
  }
  EvictJitTracesOnExec(&exec);
  exec.jitEvictEpochSeen_ = epoch;
}

// Re-arm a failed compiled attr store (JitReplayStoreAttr): pushes the
// value - and, for stack-operand stores, the raw object slot - onto the
// operand stack so the interpreter can re-execute the store instruction at
// its own pc. The compiled trace held both operands as aliases (registers,
// no owning reference); the stack slots take their own references, so the
// object reconstructs with an adopted reference released by the stack
// teardown. Push order mirrors the bytecode model at the store's pc: value
// below, object on top (the store pops object first, then value). A null
// object slot marks the fused load-local-store form, which reads its object
// from the local and needs only the value re-armed.
void VM::JitReplayStoreAttrFromJit(uint64_t objRawSlot, uint64_t valueRawSlot, int32_t isFloat) {
  using lang::vm::Slot;
  Slot val;
  if (isFloat != 0) {
    double d;
    memcpy(&d, &valueRawSlot, sizeof(double));
    val = Slot::Float(d);
  } else {
    val = Slot::Int(static_cast<int64_t>(valueRawSlot));
  }
  CurrentStack().PushBack(std::move(val));
  if (objRawSlot != 0) {
    Slot obj = Slot::FromRawAdoptRef(objRawSlot);
    CurrentStack().PushBack(std::move(obj));
  }
}

// Free parked orphaned traces once their count approaches the cap, but only
// when no executor is inside JIT code: a depth > 0 means that thread may be
// executing a trace's native code - possibly an evicted (orphaned) one - and
// munmapping it would pull the code out from under the running thread.
// Orphans are unreachable (their cache entries are erased), so a worker
// entering JIT code concurrently enters a LIVE trace whose mapping is not
// touched here; the atomic per-executor depth scan therefore cannot race a
// free into a running trace. The pressure counter is bumped by the side-exit
// eviction (which always runs from inside JIT code) and only checked at the
// trace-entry sites, where this thread's own depth is zero.
void VM::ReclaimOrphanedTracesIfSafe() {
  if (jitOrphanPressure_.load(std::memory_order_relaxed) < kMaxOrphanedTraces) {
    return;
  }
  auto depthIsZero = [](VMExec *exec) {
    return exec == nullptr || exec->jitExecDepth_.load(std::memory_order_relaxed) == 0;
  };
  if (!depthIsZero(&E())) {
    return;
  }
  for (VMExec *exec : RegisteredExecs()) {
    if (!depthIsZero(exec)) {
      return;
    }
  }
  std::lock_guard<std::mutex> orphanLock(jitOrphanMutex_);
  for (auto *t : orphanedTraces_) {
    delete t;  // ~Trace releases the native mmap
  }
  orphanedTraces_.clear();
  jitOrphanPressure_.store(0, std::memory_order_relaxed);
  if (jit::JitStatsEnabled()) {
    jit::JitStatsInstance().orphanFrees.fetch_add(1, std::memory_order_relaxed);
  }
}

void VM::HandleJitSideExit(size_t codeIndex, uint32_t pc, uint32_t exitId, uint32_t tracePc) {
  E().jitRecording_ = false;
  if (exitId == jit::kJitParkYieldExitId) {
    // Park inside a fallback method call: the callee frames stay pushed with
    // the continuation pc inside them and E().frame_ points at the callee -
    // rewriting frame_->pc here would overwrite the parked continuation. The
    // interpreter continues the callee from its own pc and the coroutine
    // re-dispatches the yielding call. Keep the trace cached (a park is not
    // a trace-invalidating event; the resumePc/tracePc arguments are unused
    // for this id).
    return;
  }
  if (exitId == jit::kJitExceptionExitId) {
    // A fallback method call raised: the callee's frames were unwound by the
    // throw, so frame_ is the traced loop's frame again - point it past the
    // call (resumePc argument), then re-raise the stashed exception so the
    // script's handlers run with the callee's side effects executed exactly
    // once. TrThrow routes through the fast transport landing pad from here
    // (the stub already tore the JIT frame down before calling this).
    E().frame_->pc = pc;
    E().AnchorIP();
    TrThrow(jit::TakeStashedJitException());
  }
  E().frame_->pc = pc;
  E().AnchorIP();
  if (exitId == jit::kJitLoopTickYieldExitId) {
    // Back-edge tick yield (LangJitLoopTick returned nonzero): the scheduler
    // must run sibling coroutines. Keep the trace cached - unlike guard
    // exits this is not a trace-invalidating event; the hot loop re-enters
    // the still-compiled trace on its next back-jump after the slice
    // resumes. Do not touch E().hotCounters_ either.
    if (jit::JitStatsEnabled()) {
      jit::JitStatsInstance().tickYields.fetch_add(1, std::memory_order_relaxed);
    }
    return;
  }
  if (jit::JitStatsEnabled()) {
    jit::JitStatsInstance().guardExits.fetch_add(1, std::memory_order_relaxed);
  }
  uint64_t key = JitHotKey(codeIndex, static_cast<size_t>(tracePc));
  // Guard-exit fitness: classify the exit via the trace's own SideExit
  // kind (read from the still-cached trace - no stub ABI change).
  // kLoopEnd: the loop's own condition failed after a full native run -
  // healthy, keep the trace cached so the next invocation of the loop
  // re-enters it directly (a function called in an outer loop would
  // otherwise re-record every kHotThreshold back-edges).
  // kFlipResume: the recorded branch direction flipped. The exit costs one
  // interpreted iteration plus a re-entry - comparable to just running that
  // iteration interpreted - so the trace is still a net win for every
  // traced iteration between flips. Counting these toward churn evicts
  // healthy traces whose flip interval is short (a flip every 10 iterations
  // produces entries and exits at the same rate, a 1:1 churn ratio), and
  // re-recording cannot fix the direction anyway (the recording always
  // starts at the same threshold-aligned arrival). Keep cached.
  // kNormal: persistent-shape suspects (type guards, range checks, mid-body
  // resume points) - the only churn signal: evict when normal exits
  // approach entries (every-iteration deopts make the trace useless).
  auto *tracePtr = E().jitTraceCache_.Find(key);
  uint32_t exitKind = jit::SideExit::kNormal;
  if (tracePtr != nullptr && *tracePtr != nullptr) {
    const auto &exits = (*tracePtr)->exits;
    // SideExit ids are 1-based (0 is the "no exit" sentinel); vector
    // position = exitId - 1.
    if (exitId >= 1 && exitId <= exits.size()) {
      exitKind = exits[exitId - 1].kind;
    }
  }
  if (exitKind != jit::SideExit::kNormal) {
    if (jit::JitStatsEnabled()) {
      jit::JitStatsInstance().healthyExits.fetch_add(1, std::memory_order_relaxed);
    }
    return;  // healthy exit: keep cached, resume interpreted for this exit
  }
  auto &fitness = E().jitTraceFitness_[key];
  fitness.second++;
  if (fitness.second * 4 < fitness.first) {
    return;  // under the churn ratio: keep cached, resume interpreted
  }
  // The trace is cached under its loop-start pc (JitHotKey(codeIndex,
  // loopStartPc)) - NOT under this exit's own resume pc. Evicting with the
  // exit pc would miss every exit whose pc differs from the loop head
  // (mid-body type guards, store overflow, branch targets), leaving the
  // trace installed: the next back-jump would re-enter it, the same guard
  // would fire again, and the interpreter would never re-run the loop
  // condition - an infinite loop. The compiler passes the trace's
  // loopStartPc as tracePc so eviction and counter reset hit the real key.
  if (tracePtr != nullptr) {
    // The trace is being evicted from the cache (a guard failed / side exit).
    // We cannot `delete` it here: HandleJitSideExit is called from inside the
    // trace's own nativeCode (the side-exit stub), and deleting would munmap
    // the code we are returning into (use-after-free / SEGV). Park it in
    // orphanedTraces_ instead; it is freed at VM shutdown (~VM /
    // EmergencyReleaseAll) when no JIT code is executing. Without parking,
    // ~VM()'s ForEach(delete) - which only visits entries still in the cache -
    // would never free it, and ASan would report it as a leak at exit.
    if (*tracePtr != nullptr) {
      (*tracePtr)->isCompiled = false;
      {
        // Executors of different threads may side-exit concurrently; the
        // shutdown consumer runs after all workers joined.
        std::lock_guard<std::mutex> orphanLock(jitOrphanMutex_);
        orphanedTraces_.push_back(*tracePtr);
      }
      jitOrphanPressure_.fetch_add(1, std::memory_order_relaxed);
      *tracePtr = nullptr;
      if (jit::JitStatsEnabled()) {
        jit::JitStatsInstance().evictions.fetch_add(1, std::memory_order_relaxed);
      }
    }
    E().jitTraceCache_.Erase(key);
  }
  E().hotCounters_.erase(key);
  E().jitTraceFitness_.erase(key);
}

void VM::InstTryEnter(ssize_t offset) {
  const auto catchPc = static_cast<ssize_t>(static_cast<uint64_t>(offset) >> 32);
  const auto catchVarIndex = static_cast<ssize_t>(static_cast<int32_t>(offset & 0xFFFFFFFFLL));
  ExceptionHandler handler;
  handler.catchPc = catchPc;
  handler.catchVarIndex = catchVarIndex;
  handler.isFinally = (catchVarIndex == -2);
  handler.stackDepth = CurrentStack().Size();
  handler.frameDepth = E().frameDepth_;
  handler.codeIndex = E().frame_->code;
  E().exceptionHandlers_.push_back(handler);
  LOG_D << "TryEnter: catchPc=" << catchPc << ", catchVarIndex=" << catchVarIndex
        << ", stackDepth=" << handler.stackDepth << ", frameDepth=" << handler.frameDepth
        << (handler.isFinally ? " (finally)" : "");
}

void VM::InstTryExit(ssize_t offset) {
  if (!E().exceptionHandlers_.empty()) {
    E().exceptionHandlers_.pop_back();
  }
  LOG_D << "TryExit: popped exception handler";
}

bool VM::IsStaleExceptionHandler(const ExceptionHandler &handler) const {
  // A handler records the frame depth AND code index of the frame that pushed
  // it. If that frame has since returned (leaked handler) or been replaced by
  // a call to a different function at the same depth, the handler's catchPc is
  // meaningless for the current frame: applying it would resume execution at
  // a pc valid only in the original function's bytecode - i.e. garbage inside
  // a foreign frame (observed as silent control-flow hijack, heap corruption,
  // or SIGABRT "double free or corruption" in Frame::~Frame). Such handlers
  // are skipped by the exception search instead of being applied.
  if (handler.frameDepth == 0 || handler.frameDepth > E().frameDepth_) {
    return true;
  }
  return E().frameStack_[handler.frameDepth - 1].code != handler.codeIndex;
}

// Feature switch: AL_EXC_TRANSPORT=legacy falls back to the C++-exception
// transport for every throw site (the longjmp machinery stays inert). Any
// other value - unset included - enables the fast transport.
bool VM::FastTransportEnabled() {
  static const bool enabled = [] {
    const char *v = std::getenv("AL_EXC_TRANSPORT");
    return v == nullptr || v[0] == '\0' || std::strcmp(v, "legacy") != 0;
  }();
  return enabled;
}

void VM::ClearLocksAbove(size_t base) {
  VMExec &e = E();
  auto &ledger = e.lockLedger_;
  if (ledger.size() <= base) {
    return;
  }
  for (size_t i = base; i < ledger.size(); ++i) {
    ledger[i]->unlock();
  }
  ledger.resize(base);
}

void VM::TrThrow(Exception &&ex) {
  VMExec &e = E();
  if (e.fastArmed_ && e.cppRegionDepth_ == 0 && FastTransportEnabled()) {
    // Stage the exception in the executor record (survives the longjmp; its
    // value slot is a traced GC root) and jump to the dispatch landing pad.
    // Release the record's previous strings first: a direct move-assign
    // performs a buffer swap on libstdc++, handing the record's old message
    // buffer to ex, and the longjmp below then skips ex's destructor - one
    // leaked buffer per throw under repeated throw/catch. The swap partner's
    // destructor releases the retained buffer before the jump. The landing
    // pad's own clear keeps the record's current buffer allocated by design;
    // this swap is what retires it per throw.
    {
      Exception previous;
      std::swap(e.transportedException_, previous);
    }
    e.transportedException_ = std::move(ex);
    longjmp(e.fastJmp_, kFastThrowTag);
  }
  // Cpp-transport region (or fast transport disabled): the C++ exception
  // unwinds with full RAII and lands at the enclosing region's own catch -
  // ultimately converted to the dispatch landing by the conversion catch.
  // The static type widens to Exception; every consumer discriminates through
  // className()/isPanic()/value() members, which the base move preserves.
  throw std::move(ex);
}

bool VM::ExceptionHandlerSearch(Exception *ex, HeapFrame *hf) {
  VMExec &e = E();
  // Capture the ALang call chain before any frame is popped: the frames are
  // intact here and gone by the time the catch body runs. An exception that
  // already carries a chain (a rethrow, a redelivered coroutine fault) keeps
  // it; the first search stamps the live chain on the exception so later
  // searches reuse it.
  ExceptionCallStack frames;
  TakeExceptionCallStack(*ex, frames);
  // Trace hook: "exception" event (fires for both transport paths).
  if (traceActive_) {
    Slot exValue = ex->value();
    CallTraceHook("exception", exValue);
  }
  bool handled = false;
  ssize_t handledCatchPc = -1;
  while (!e.exceptionHandlers_.empty()) {
    auto handler = e.exceptionHandlers_.back();
    e.exceptionHandlers_.pop_back();
    // Skip stale handlers first: applying one would resume execution
    // at its catchPc inside a foreign frame (see IsStaleExceptionHandler).
    if (IsStaleExceptionHandler(handler)) {
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] dispatch-catch stale handler skip fd=%d code=%d curDepth=%d\n",
                     (int)handler.frameDepth, (int)handler.codeIndex, (int)e.frameStack_.size());
      }
      continue;
    }
    // Panic unwinding skips catch handlers; finally blocks run.
    if ((ex->isPanic() || ex->isUncatchable()) && !handler.isFinally) {
      continue;
    }
    if (e.frameDepth_ > handler.frameDepth) {
      while (e.frameDepth_ > handler.frameDepth) {
        PopFrame(true);
      }
      e.frame_ = &e.frameStack_[e.frameDepth_ - 1];
      e.AnchorIP();
    }
    if (e.frameDepth_ > 0) {
      while (CurrentStack().Size() > handler.stackDepth) {
        CurrentStack().PopBack();
      }
    }
    e.thrownValue_ = ex->value();
    if ((e.thrownValue_.Type() == SlotVoid || ex->isPanic()) && (ex->isRuntimeError() || !ex->className().empty())) {
      auto *info = GcNew<ExceptionInfo>();
      // Root info before any allocation that may trigger Collect: SweepPhase
      // frees non-string/bytes objects regardless of refcount, so the GcRef
      // performed by Slot::Exception alone cannot protect info. The Intern()
      // calls below may allocate GcStrings and fire Collect while info is
      // still unreferenced from E().thrownValue_ (which holds the prior
      // SlotVoid).
      GcCollector::TempRootGuard infoGuard(reinterpret_cast<GcHeader *>(info));
      // filename/lineno/col must describe the throw site, not the catch site:
      // unwinding popped the throwing frame, so filename() here names the
      // catching frame's module. The transport record carries the throw-site
      // file captured at construction time.
      info->filename = stringPool_.Intern(!ex->filename().empty() ? ex->filename() : filename())->data.c_str();
      info->message = stringPool_.Intern(ex->what())->data.c_str();
      info->className = ex->className().empty() ? std::string("RuntimeError") : ex->className();
      info->lineno = ex->lineno();
      info->colStart = ex->colStart();
      info->colLen = ex->colLen();
      info->extAttrs = ex->extAttrs();
      info->panic = ex->isPanic();
      info->payload = ex->value();
      info->stack = frames;
      e.thrownValue_ = Slot::Exception(info);
    } else if (e.thrownValue_.Type() == SlotException) {
      // A user-constructed exception instance (throw Exception("...")) keeps
      // its shape; record the chain on it once so a rethrow keeps the
      // original frames.
      auto *passInfo = static_cast<ExceptionInfo *>(e.thrownValue_.GetPtr());
      if (passInfo != nullptr && passInfo->stack.frameCount == 0 && frames.frameCount != 0) {
        passInfo->stack = frames;
      }
    } else if (frames.frameCount != 0) {
      // A raw thrown value (throw "str" / 42 / container) has no exception
      // object to carry the chain: keep it on the catching coroutine,
      // matched by value identity, for traceback(e) inside the catch body.
      // The record lives on the frame, so it survives the coroutine's
      // migration between executors.
      if (hf != nullptr) {
        hf->rawExceptionValue = e.thrownValue_;
        hf->rawExceptionStack = frames;
        hf->rawExceptionStackValid = true;
      }
    }
    if (handler.catchPc != 0 && e.frameDepth_ > 0) {
      if (!handler.isFinally && handler.catchVarIndex != -1) {
        CurrentStack().EmplaceBack(e.thrownValue_);
      }
      e.frame_->pc = handler.catchPc;
      e.AnchorIP();
      handled = true;
      handledCatchPc = handler.catchPc;
      break;
    }
  }
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] dispatch-catch hf=%p id=%llu main=%d handlers=%zu msg=%.40s\n", (void *)hf,
                 (unsigned long long)hf->logCoroId, (int)(hf == mainCoro_), e.exceptionHandlers_.size(), ex->what());
    if (handled) {
      std::fprintf(stderr, "[COROTRACE] dispatch-catch HANDLED hf=%p id=%llu catchPc=%zd\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, handledCatchPc);
    } else {
      std::fprintf(stderr, "[COROTRACE] dispatch-catch UNHANDLED hf=%p id=%llu main=%d\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)(hf == mainCoro_));
    }
  }
  return handled;
}

void VM::InstThrow(ssize_t offset) {
  if (offset == -1) {
    // Bare re-throw: re-raise the live current exception. The handler search
    // persists it in E().thrownValue_; when that is a SlotException the embedded
    // ExceptionInfo carries the full metadata (class name, message, ext
    // attrs), so the re-thrown C++ Exception is rebuilt with them instead of
    // degrading to an empty unnamed error. That metadata is what the process
    // boundary relies on: `try { sys.exit(N) } catch { ...; throw }` must
    // relay exit code N at the uncaught-report layer, not collapse into
    // exit 1 with an empty RuntimeError.
    if (E().thrownValue_.Type() == SlotException) {
      auto *info = E().thrownValue_.GetException();
      if (info != nullptr) {
        Exception rethrow(info->message, GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(),
                          E().thrownValue_);
        rethrow.setClassName(info->className);
        // Preserve the throw-site file: the catch-site rebuild in the handler
        // search falls back to filename() when the C++ exception has no file,
        // and unwinding has already popped the original throwing frame.
        rethrow.setFilename(info->filename);
        rethrow.setPanic(info->panic);
        // Preserve the captured call chain: the rethrown exception's next
        // handler search must keep the original frames instead of recording
        // the rethrow site.
        if (info->stack.frameCount != 0) {
          rethrow.setCapturedFrames(info->stack);
        }
        for (const auto &attr : info->extAttrs) {
          rethrow.setExtAttr(attr.first, attr.second);
        }
        TrThrow(std::move(rethrow));
      }
    }
    if (E().thrownValue_.Type() == SlotInvalid) {
      if (E().panicRecovered_) {
        // recover() consumed the panic inside the finally body: the landing
        // pad's bare re-throw becomes a no-op and normal flow resumes at the
        // instruction after the try/finally construct.
        E().panicRecovered_ = false;
        return;
      }
      // No exception was ever caught in this context.
      TrThrow(RuntimeError("rethrow: no active exception", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen()));
    }
    // Raw user-thrown value (e.g. a caught `throw "str"`): rethrow with the
    // same message shape a direct throw of that value would produce. The
    // captured call chain rides along so the next handler search keeps the
    // original frames instead of recording the rethrow site.
    {
      Exception rethrow(ToString(E().thrownValue_), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(),
                        E().thrownValue_);
      HeapFrame *owner = E().currentCoro_;
      if (owner != nullptr && owner->rawExceptionStackValid &&
          RawExceptionValueMatches(owner->rawExceptionValue, E().thrownValue_)) {
        rethrow.setCapturedFrames(owner->rawExceptionStack);
      }
      TrThrow(std::move(rethrow));
    }
  }
  // Throw value from stack
  if (CurrentStack().Empty()) {
    TrThrow(RuntimeError("throw with no value on stack", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen()));
  }
  auto thrown = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  {
    Exception ex(ToString(thrown), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(), thrown);
    // The fast transport longjmps to the dispatch landing pad, skipping this
    // frame's destructors - the local's refcount unit would leak per throw
    // (the exception-churn retention family: every thrown value carried one
    // unreturned unit from this copy). Release it before the jump; the
    // Exception holds its own copy and TrThrow move-assigns that into the
    // traced transport record.
    thrown = Slot();
    TrThrow(std::move(ex));
  }
}

void VM::InstTypeCheck(ssize_t offset) {
  // offset = constant pool index for expected type name string
  if (CurrentStack().Empty()) {
    Slot s;
    s = Slot::Bool(false);
    CurrentStack().EmplaceBack(std::move(s));
    return;
  }
  auto val = std::move(CurrentStack().Back());

  // Get expected type name from constant pool
  std::string expectedType;
  if (offset >= 0 && static_cast<size_t>(offset) < consts().size() && consts()[offset].value.str != nullptr) {
    expectedType = consts()[offset].value.str;
  }

  bool match = false;
  if (val.IsException()) {
    // For SlotException, use MRO-based class hierarchy matching
    auto *info = val.GetException();
    std::string className = (info != nullptr && !info->className.empty()) ? info->className : std::string("exception");
    // First try MRO matching (e.g. catch e : FileNotFoundError matches FileNotFoundError)
    match = IsExceptionSubclassOf(className, expectedType);
    // Also match lowercase "exception"
    if (!match && expectedType == "exception") {
      match = true;
    }
  } else if (val.Type() == SlotObject) {
    // SlotObject carries containers and user-class instances; resolve the
    // user-visible type name exactly like type() does (sec.18.6) so the
    // filter matches the names users see ("object" from GetSlotTypeStr never
    // equals "list"/"dict"/"set"/<ClassName>).
    match = ObjectTypeMatchesCatchFilter(static_cast<Object *>(val.GetPtr()), expectedType);
  } else if (val.Type() == SlotNativeFunc) {
    // Native function values report type(e).name == "function" (sec.18.6);
    // keep the filter consistent with that instead of GetSlotTypeStr's "native".
    match = (expectedType == "function");
  } else {
    // For non-exception types, use exact string match on slot type name
    const std::string actualType = GetSlotTypeStr(val);
    match = (actualType == expectedType);
  }

  Slot s_bool;
  s_bool = Slot::Bool(match);
  CurrentStack().Back() = std::move(s_bool);
  LOG_D << "TypeCheck: match=" << match << ", expected=" << expectedType;
}

}  // namespace vm
}  // namespace lang