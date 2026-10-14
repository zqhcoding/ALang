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

#include <vector>

namespace lang {
namespace vm {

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
                                                          Inst_LoadAttr,
                                                          Inst_LoadAttrImm,
                                                          Inst_StoreAttr,
                                                          Inst_StoreAttrImm,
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
    if (traceableInsts.count(instType) > 0) {
      continue;
    }
    return false;
  }
  return true;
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
      auto *trace = *tracePtr;
      if (trace != nullptr && trace->isCompiled && trace->nativeCode != nullptr) {
        // Ensure E().frameStack_ has capacity for nested method calls during JIT execution
        if (E().frameStack_.size() <= E().frameDepth_ + 16) {
          E().frameStack_.reserve(E().frameDepth_ + 64);
          E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
        }
        currentVmForJit_ = this;
        Slot *varsBase = E().frame_->vars.data();
        Frame *framePtr = E().frame_;
        auto traceEntry = reinterpret_cast<void (*)(Slot *, Frame *)>(trace->nativeCode + trace->nativeEntryOffset);
        traceEntry(varsBase, framePtr);
        E().AnchorIP();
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
        return;
      }
      E().jitRecording_ = true;
      if (E().jitRecorder_ == nullptr) {
        E().jitRecorder_ = new jit::TraceRecorder(*this);
      }
      E().jitRecorder_->Start(E().frame_->code, static_cast<size_t>(offset));
    }
  }
}

void VM::HandleJitSideExit(size_t codeIndex, uint32_t pc, uint32_t exitId, uint32_t tracePc) {
  E().frame_->pc = pc;
  E().AnchorIP();
  E().jitRecording_ = false;
  if (exitId == jit::kJitLoopTickYieldExitId) {
    // Back-edge tick yield (LangJitLoopTick returned nonzero): the scheduler
    // must run sibling coroutines. Keep the trace cached - unlike guard
    // exits this is not a trace-invalidating event; the hot loop re-enters
    // the still-compiled trace on its next back-jump after the slice
    // resumes. Do not touch E().hotCounters_ either.
    return;
  }
  // The trace is cached under its loop-start pc (JitHotKey(codeIndex,
  // loopStartPc)) - NOT under this exit's own resume pc. Evicting with the
  // exit pc would miss every exit whose pc differs from the loop head
  // (mid-body type guards, store overflow, branch targets), leaving the
  // trace installed: the next back-jump would re-enter it, the same guard
  // would fire again, and the interpreter would never re-run the loop
  // condition - an infinite loop. The compiler passes the trace's
  // loopStartPc as tracePc so eviction and counter reset hit the real key.
  uint64_t key = JitHotKey(codeIndex, static_cast<size_t>(tracePc));
  auto *tracePtr = E().jitTraceCache_.Find(key);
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
      *tracePtr = nullptr;
    }
    E().jitTraceCache_.Erase(key);
  }
  E().hotCounters_.erase(key);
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
        for (const auto &attr : info->extAttrs) {
          rethrow.setExtAttr(attr.first, attr.second);
        }
        throw rethrow;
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
      throw RuntimeError("rethrow: no active exception", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    // Raw user-thrown value (e.g. a caught `throw "str"`): rethrow with the
    // same message shape a direct throw of that value would produce.
    throw Exception(ToString(E().thrownValue_), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(),
                    E().thrownValue_);
  }
  // Throw value from stack
  if (CurrentStack().Empty()) {
    throw RuntimeError("throw with no value on stack", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  auto thrown = CurrentStack().Back();
  CurrentStack().PopBack();
  throw Exception(ToString(thrown), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(), thrown);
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
