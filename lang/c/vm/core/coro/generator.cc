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

// Generator objects: fault rethrow, creation from a call, the step
// driver and method dispatch, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "vm/core/coro/coro_internal.h"

#include <vector>

namespace lang {
namespace vm {

void VM::ThrowGeneratorFault(HeapFrame *hf) {
  // the generator body's uncaught exception rethrows from every
  // next() in its original shape - the same class and message the first
  // observation delivered. A typed throw stores its ExceptionInfo slot in
  // result: rebuild the original exception from it instead of degrading to
  // the coroutine RuntimeError wrap. Raw-value faults (throw "str") keep the
  // recorded fault message so the repeat matches the first delivery.
  if (hf->result.Type() == SlotException && hf->result.GetException() != nullptr) {
    auto *info = hf->result.GetException();
    Exception rethrow(info->message, info->lineno, info->colStart, info->colLen, hf->result);
    rethrow.setClassName(info->className);
    rethrow.setPanic(info->panic);
    // The embedded ExceptionInfo already carries the faulting frames; stamp
    // them so the observer's handler search keeps the original chain.
    if (info->stack.frameCount != 0) {
      rethrow.setCapturedFrames(info->stack);
    }
    for (const auto &attr : info->extAttrs) {
      rethrow.setExtAttr(attr.first, attr.second);
    }
    throw rethrow;
  }
  RuntimeError rethrow(!hf->faultMessage.empty() ? hf->faultMessage : ToString(hf->result),
                       !hf->faultFilename.empty() ? hf->faultFilename : GetCurrentFileName(),
                       hf->faultLineno != 0 ? hf->faultLineno : GetCurrentLineno(),
                       hf->faultColStart != 0 ? hf->faultColStart : GetCurrentColStart(), hf->faultColLen);
  if (!hf->faultClassName.empty()) {
    rethrow.setClassName(hf->faultClassName);
  }
  if (hf->faultStack.frameCount != 0) {
    rethrow.setCapturedFrames(hf->faultStack);
  }
  throw rethrow;
}

bool VM::IsGeneratorObject(const Slot &slot) {
  if (slot.Type() != SlotObject || slot.GetPtr() == nullptr) {
    return false;
  }
  return static_cast<Object *>(slot.GetPtr())->generatorHf != nullptr;
}

Slot VM::MakeGeneratorFromCall(size_t codeIndex, Object *moduleObject, Upvalue **upvalues, Object *selfObj,
                               std::vector<Slot> &&callArgs, Slot closureAnchor) {
  const auto &callCode = codes()[codeIndex];
  HeapFrame *hf = GcNew<HeapFrame>();
  GcRef(reinterpret_cast<GcHeader *>(hf));

  Frame root = MakeCoroRootFrame(moduleObject);

  Frame funcFrame;
  funcFrame.type = CodeFunction;
  funcFrame.code = codeIndex;
  funcFrame.pc = 0;
  funcFrame.instsBase = callCode.insts.data();
  funcFrame.instsCount = callCode.insts.size();
  funcFrame.numVars = callCode.symbols.size();
  funcFrame.numArgs = callCode.argNames.size();
  funcFrame.moduleObject = moduleObject;
  funcFrame.upvalues = upvalues;
  // Anchor the called closure: the frame above borrows the closure's upvalue
  // array, and the call sites that reach here popped the last operand-stack
  // reference (temporary generator closures). Without the anchor, ~CallableExt
  // deletes the array under the suspended generator and the resume reads freed
  // memory (InstLoadUpvalue heap-use-after-free).
  funcFrame.retainedCallable = std::move(closureAnchor);
  funcFrame.vars.assign(callCode.symbols.size(), Slot());

  const size_t paramsSize = callCode.argNames.size();
  const size_t thisOffset = selfObj != nullptr ? 1 : 0;
  if (callArgs.size() + thisOffset > paramsSize) {
    GcUnref(reinterpret_cast<GcHeader *>(hf));
    throw TypeError("generator arguments size(" + std::to_string(callArgs.size()) +
                      ") should not exceed parameters size(" + std::to_string(paramsSize) + ").",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (selfObj != nullptr) {
    funcFrame.vars[0] = Slot::MakeObject(selfObj);
  }
  for (size_t i = 0; i < callArgs.size(); ++i) {
    funcFrame.vars[i + thisOffset] = std::move(callArgs[i]);
  }
  // Fill defaults for omitted arguments (mirrors CallCode).
  for (size_t i = callArgs.size() + thisOffset; i < paramsSize; ++i) {
    const auto &defaultValue = callCode.argDefaults[i];
    if (!HasArgDefault(defaultValue)) {
      GcUnref(reinterpret_cast<GcHeader *>(hf));
      throw TypeError("missing required argument '" + callCode.argNames[i] + "' for " + callCode.name + ".",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    funcFrame.vars[i] = ConvertConstType(defaultValue);
  }
  ValidateParamTypes(callCode, funcFrame, callArgs.size() + thisOffset, GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());

  hf->ForceState(CORO_SUSPENDED);  // Not runnable by the scheduler until next()
  hf->isGenerator = true;
  hf->stack.push_back(std::move(root));
  hf->stack.push_back(std::move(funcFrame));
  hf->stack.resize(32);
  hf->stackDepth = 2;
  if (memdbg::MemDebugOn()) {
    hf->suspendPc = hf->stack[hf->stackDepth - 1].pc;
    hf->suspendCode = hf->stack[hf->stackDepth - 1].code;
  }

  // Wrap in a generator object. The HeapFrame is pinned by generatorHf
  // (released when the object dies); the TempRootGuard keeps the fresh
  // object alive if a sweep fires during construction.
  Object *genObj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(genObj));
  GcCollector::TempRootGuard genGuard(reinterpret_cast<GcHeader *>(genObj));
  genObj->className = "generator";
  genObj->classCodeIndex = 0;
  genObj->generatorHf = hf;
  RegisterSyncPayload(genObj);
  GcRef(reinterpret_cast<GcHeader *>(hf));  // generatorHf's own reference
  // Release the construction anchor: rooted by generatorHf now.
  GcUnref(reinterpret_cast<GcHeader *>(hf));

  Slot result = Slot::MakeObject(genObj);
  GcUnref(reinterpret_cast<GcHeader *>(genObj));
  return result;
}

Slot VM::DriveGeneratorStep(HeapFrame *hf) {
  if (hf->state == CORO_DONE) {
    if (hf->faulted) {
      ThrowGeneratorFault(hf);
    }
    // Python-style: the generator's return value rides on StopIteration.
    std::string msg = "generator exhausted";
    if (!hf->result.IsVoid()) {
      try {
        msg += "; return value: " + ToString(hf->result);
      } catch (...) {
        // ToString on exotic values must not mask the StopIteration itself.
      }
    }
    throw StopIteration(msg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (hf->faulted) {
    ThrowGeneratorFault(hf);
  }
  // Nested steps (next() called from inside a coroutine) must restore the
  // caller's coroutine context on every exit path.
  HeapFrame *savedCoro = E().currentCoro_;
  // Step re-entrancy gate (Python's "generator already executing"): two
  // drivers claiming the same generator interleave slices on this frame and
  // both observe the same yielded value - the second driver is refused for
  // the whole step.
  if (hf->generatorExecuting.exchange(true, std::memory_order_acq_rel)) {
    throw ValueError("generator already executing", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
  }
  try {
    hf->generatorYielded = false;
    while (true) {
      if (sysmonActive_) {
        sysmon_.Heartbeat();
      }
      if (fatalPanicPending_.load(std::memory_order_acquire)) {
        // A worker hit an unrecovered panic: no further user code
        // may run - tear down and exit here (only the coordinator may).
        RunFatalPanicExit();
      }
      // The drive loop is an observer context: the generator's fault (and
      // any exception) must unwind into the driver's dispatch, so the
      // worker-loop no-observer suppression is disabled here. The guard
      // restores both markers even when the slice escapes via a rethrow.
      SliceFaultClassifyGuard classifyGuard(E(), hf, false);
      RunCoroSlice(hf, StressSliceSize());
      if (hf->state == CORO_DONE) {
        break;
      }
      if (hf->generatorYielded) {
        break;
      }
      if (hf->state == CORO_WAITING) {
        // Generator body blocked on I/O: pump the event loop (bounded wait)
        // until the completion is delivered, then keep slicing.
        if (mnParallel_ && E().currentCoro_ != nullptr && E().currentCoro_ != mainCoro_) {
          // The event loop runs on the main thread only; pumping it from a
          // worker would race the coordinator's epoll/kqueue state.
          throw RuntimeError(
            "a generator whose body blocks on I/O must be driven from the main coroutine when "
            "AL_CO_MAXPROCS > 1",
            GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        if (eventLoop_ != nullptr) {
          lang::RunEventLoop(eventLoop_);
          LangEventLoopProcessPosts(eventLoop_);
          LangEventLoopFireExpiredTimers(eventLoop_);
        }
        continue;
      }
      // SUSPENDED by slice deadline: keep driving until a yield or DONE.
    }
  } catch (...) {
    E().currentCoro_ = savedCoro;
    hf->generatorExecuting.store(false, std::memory_order_release);
    throw;
  }
  E().currentCoro_ = savedCoro;
  hf->generatorExecuting.store(false, std::memory_order_release);
  if (hf->state == CORO_DONE) {
    if (hf->faulted) {
      ThrowCoroFault(hf);
    }
    std::string msg = "generator exhausted";
    if (!hf->result.IsVoid()) {
      try {
        msg += "; return value: " + ToString(hf->result);
      } catch (...) {
      }
    }
    throw StopIteration(msg, GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  return hf->result;
}

Slot VM::HandleGeneratorMethod(Object *gen, const std::string &method, const SlotArgsView &args) {
  if (method == "next") {
    if (!args.empty()) {
      throw TypeError("next() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    return DriveGeneratorStep(gen->generatorHf);
  }
  if (method == "iter") {
    if (!args.empty()) {
      throw TypeError("iter() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    // Identity: the generator object is its own iterator (Python semantics).
    return Slot::MakeObject(gen);
  }
  throw AttributeError("generator has no method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
}

Slot VM::MakeGeneratorIteratorSlot(Object *genObj) {
  Iterator *it = CreateIterator(IteratorGenerator, reinterpret_cast<GcHeader *>(genObj->generatorHf), nullptr);
  GcRef(reinterpret_cast<GcHeader *>(it));
  Slot result = Slot::MakeIterator(it);
  GcUnref(reinterpret_cast<GcHeader *>(it));
  return result;
}

}  // namespace vm
}  // namespace lang
