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

// Coroutine spawn path: root-frame construction, stack/function spawn
// and the co/yield instructions, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include "common/logger.h"
#include "common/spell.h"

#include <vector>

namespace lang {
namespace vm {

// ========== Coroutine support ==========

Frame VM::MakeCoroRootFrame(Object *moduleObject) {
  // Find module-level code for global variable access within coroutine.
  // The root frame must point to module code so GlobalVars()/GlobalSyms()
  // (which use E().frameStack_.front().code) work correctly inside coroutine.
  size_t moduleCodeIndex = 0;  // Default: top-level module code
  if (moduleObject != nullptr) {
    // Imported module function - use that module's code
    moduleCodeIndex = moduleObject->classCodeIndex;
  }
  const auto &moduleCode = codes()[moduleCodeIndex];

  // Build root frame: acts as caller to receive return value and provides
  // module-level global variable access for the coroutine's frames.
  Frame root;
  root.type = CodeModule;
  root.code = moduleCodeIndex;
  root.instsBase = moduleCode.insts.data();
  root.instsCount = 0;  // Never executed - only provides global context
  root.numVars = moduleCode.symbols.size();
  root.numArgs = 0;
  root.upvalues = nullptr;
  root.moduleObject = moduleObject;
  root.returnModuleToCaller = false;
  root.cacheModule = false;
  root.vars.assign(moduleCode.symbols.size(), Slot());
  for (auto &v : root.vars) {
    v = Slot();
  }
  for (size_t i = 0; i < moduleCode.symbols.size(); ++i) {
    root.SymbolIndex()[moduleCode.symbols[i]] = static_cast<ssize_t>(i);
  }
  // Copy global variable values from the main VM's module frame so
  // the coroutine can access already-defined module-level variables.
  if (!E().frameStack_.empty()) {
    const auto &mainModuleVars = E().frameStack_.front().vars;
    size_t copySize = std::min(root.vars.size(), mainModuleVars.size());
    for (size_t i = 0; i < copySize; ++i) {
      if (mainModuleVars[i].Type() != SlotInvalid && mainModuleVars[i].Type() != SlotEnd) {
        root.vars[i] = mainModuleVars[i];
      }
    }
  }
  return root;
}

HeapFrame *VM::SpawnCoroFromStack(size_t offset) {
  // Lazy-form promotion trigger: every coroutine creation funnels through
  // this function (the spawn instruction family and coScope's run(fn)),
  // so the first call is the complete "concurrency exists" signal. Before
  // the promotion the runtime is single-executor - the spawning thread is
  // the only ALang runner - which is what makes the mid-slice promotion
  // quiescent (see MnPromote).
  MnPromote();
  // Live-coroutine ceiling (--max-coroutines and capability.setQuota): the
  // creation funnel is the single gate point; exceeding throws the same
  // catchable budget error the other soft quotas deliver, so hosts catch
  // one exception family for every resource ceiling (the message names the
  // flag form). The increment pairs atomically with the check and every
  // validation failure below gives the unit back (see the wrapper): a
  // failed spawn (non-function callee, arity, missing args, bad param
  // types) must not permanently burn quota, or repeated failed attempts
  // refuse every later spawn.
  const int64_t liveAfterAdd = liveCoroCount_.fetch_add(1, std::memory_order_relaxed) + 1;
  if (maxCoroutines_.load(std::memory_order_relaxed) > 0 &&
      liveAfterAdd > maxCoroutines_.load(std::memory_order_relaxed)) {
    liveCoroCount_.fetch_sub(1, std::memory_order_relaxed);
    EmitEvent("budget_exceeded", "{\"kind\":\"coroutines\",\"limit\":" + std::to_string(MaxCoroutines()) +
                                   ",\"observed\":" + std::to_string(liveAfterAdd) + ",\"file\":\"" +
                                   GetCurrentFileName() + "\",\"line\":" + std::to_string(GetCurrentLineno()) + "}");
    throw BudgetExceededError("coroutine limit exceeded (--max-coroutines)", GetCurrentFileName(), GetCurrentLineno(),
                              GetCurrentColStart(), GetCurrentColLen(), "coroutines");
  }
  try {
    return SpawnCoroFromStackImpl(offset);
  } catch (...) {
    liveCoroCount_.fetch_sub(1, std::memory_order_relaxed);
    throw;
  }
}

// The quota-unit holder: runs after the ceiling gate consumed one unit and
// before the coroutine is enqueued (from there on FinishCoro owns the
// decrement). The unit is released on every validation throw above.
HeapFrame *VM::SpawnCoroFromStackImpl(size_t offset) {
  auto &stack = CurrentStack();
  if (stack.Size() < 1) {
    throw RuntimeError("invalid coroutine call", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  const auto argsSize = static_cast<size_t>(offset);
  const auto &funcNameSlot = *(stack.crbegin() + argsSize);
  const size_t stackSize = stack.Size();
  // Early copy of the callee slot for the spawn-time closure anchor: the
  // crbegin reference is not guaranteed stable across the frame setup below.
  Slot closureAnchor;

  size_t codeIndex;
  const Code *callCode = nullptr;
  Object *moduleObject = nullptr;
  Upvalue **upvalues = nullptr;
  bool isMethod = false;
  // The SlotString form (`co obj.Method(...)`, `co mod.func(...)`) pushes
  // the receiver BELOW the name slot; a callee without a 'this' parameter
  // is resolved as a plain function but the receiver slot still needs its
  // pop, or every such spawn strands one slot (and pins the receiver
  // object, leaking the module namespace under a spawn loop).
  bool methodForm = funcNameSlot.Type() == SlotString;

  if (funcNameSlot.Type() == SlotString) {
    // Method coroutine: co obj.Method(args)
    // Stack: [obj, "MethodName", arg1, arg2, ...]
    isMethod = true;
    if (stackSize < argsSize + 2) {
      throw RuntimeError("invalid coroutine method call", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    const auto &objSlot = *(stack.crbegin() + argsSize + 1);
    if (objSlot.Type() != SlotObject) {
      throw TypeError("coroutine method call expects an object, got: " + std::string(GetSlotTypeStr(objSlot)),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    const std::string &methodName = funcNameSlot.GetString()->c_str() ? funcNameSlot.GetString()->c_str() : "";

    // Look up method in class methodTable
    size_t classCodeIndex = obj->classCodeIndex;
    const auto &methodTableFlat = codes_[classCodeIndex].methodTableFlat;
    uint32_t methodId = InternName(methodName);
    auto *methodVal = methodTableFlat.Find(methodId);
    if (methodVal == nullptr) {
      // Resolve an attribute-held callable through the same flat-first
      // lookup the reflection builtins use: declared slots are the
      // authoritative store (the attrs hash only mirrors them as of the
      // last populate and may predate the latest store), dynamic names
      // land in the hash. FindObjectAttr holds the container lock itself,
      // so a concurrent dynamic-attr Insert rehashing the map stays safe.
      Slot foundAttr;
      if (FindObjectAttr(obj, methodName.c_str(), foundAttr) && foundAttr.Type() == SlotFunction) {
        codeIndex = foundAttr.GetCallable()->codeIndex;
        moduleObject = static_cast<Object *>(foundAttr.GetCallable()->module);
        upvalues = foundAttr.GetCallable()->upvalues;
      } else {
        throw AttributeError(al::AppendSuggestion("class '" + obj->className + "' has no method '" + methodName + "'",
                                                  SuggestAttrName(obj, methodName)),
                             GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    } else {
      codeIndex = *methodVal;
      // Use the defining module of the class that owns the method (for
      // cross-module inherited methods this is the parent's module, whose
      // imports the body was compiled against).
      size_t methodOwner = codes_[codeIndex].parentClassCodeIndex;
      if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass &&
          codes_[methodOwner].definingModulePtr_ != 0) {
        moduleObject = reinterpret_cast<Object *>(codes_[methodOwner].definingModulePtr_);
      }
    }
    callCode = &codes()[codeIndex];
    if (callCode->type != CodeFunction) {
      throw TypeError("'co' requires a function, not a graph", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
  } else if (funcNameSlot.Type() == SlotFunction) {
    // Function coroutine: co func(args)
    codeIndex = funcNameSlot.GetCallable()->codeIndex;
    callCode = &codes()[codeIndex];
    if (callCode->type != CodeFunction) {
      throw TypeError("'co' requires a function, not a graph", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    if (callCode->isGenerator) {
      // Generator functions are consumed step-by-step (next()/for-in), not
      // scheduled - starting one with 'co' would never run the body.
      throw TypeError("cannot start a generator function with 'co'; call it directly and use next()",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    moduleObject = static_cast<Object *>(funcNameSlot.GetCallable()->module);
    upvalues = funcNameSlot.GetCallable()->upvalues;
    closureAnchor = funcNameSlot;  // keep the closure (and its upvalues) alive
  } else {
    throw TypeError("coroutine expects a function or method, got: " + std::string(GetSlotTypeStr(funcNameSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  HeapFrame *hf = GcNew<HeapFrame>();
  // Spawn-order scheduling id: assigned at creation so ids do not depend on
  // which executor slices the coroutine first (sys.coroId contract: main is
  // 1, ids increment per spawn).
  hf->logCoroId = coroLogIdSeq_.fetch_add(1, std::memory_order_relaxed) + 1;
  GcRef(reinterpret_cast<GcHeader *>(hf));

  Frame root = MakeCoroRootFrame(moduleObject);

  // Build function/method frame with args
  Frame funcFrame;
  funcFrame.type = CodeFunction;
  funcFrame.code = codeIndex;
  funcFrame.pc = 0;
  funcFrame.instsBase = callCode->insts.data();
  funcFrame.instsCount = callCode->insts.size();
  funcFrame.numVars = callCode->symbols.size();
  funcFrame.numArgs = callCode->argNames.size();
  funcFrame.moduleObject = moduleObject;
  funcFrame.upvalues = upvalues;
  // The frame carries the spawned closure's identity (an independent
  // reference alongside the HeapFrame's retainedClosure anchor): an
  // own-name read inside the body compiles to LoadSelf, which reads the
  // running closure off this field.
  funcFrame.retainedCallable = closureAnchor;
  funcFrame.vars.assign(callCode->symbols.size(), Slot());
  for (auto &v : funcFrame.vars) {
    v = Slot();
  }

  auto paramsSize = callCode->argNames.size();

  if (isMethod) {
    // Module functions called via module.func() go through the same SlotString path
    // but don't have 'this' in their argNames - treat them as regular functions.
    bool hasThis = !callCode->argNames.empty() && callCode->argNames[0] == "this";
    if (!hasThis) {
      isMethod = false;
    }
  }

  if (isMethod) {
    // Method: vars[0] = this (the object), vars[1..] = args
    if (argsSize + 1 > paramsSize) {
      GcUnref(reinterpret_cast<GcHeader *>(hf));
      throw TypeError("coroutine arguments size(" + std::to_string(argsSize) + ") should not exceed parameters size(" +
                        std::to_string(paramsSize) + ").",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    const auto &objSlot = *(stack.crbegin() + argsSize + 1);
    funcFrame.vars[0] = objSlot;  // 'this' binding
    for (size_t i = 0; i < argsSize; ++i) {
      funcFrame.vars[i + 1] = std::move(stack[stackSize - argsSize + i]);
    }
    // Pop obj + methodName + args
    stack.Resize(stackSize - argsSize - 2);
  } else {
    // Function: vars[0..] = args (no 'this')
    if (argsSize > paramsSize) {
      GcUnref(reinterpret_cast<GcHeader *>(hf));
      throw TypeError("coroutine arguments size(" + std::to_string(argsSize) + ") should not exceed parameters size(" +
                        std::to_string(paramsSize) + ").",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (argsSize > 0) {
      auto argStartIndex = stackSize - argsSize;
      for (size_t i = 0; i < argsSize; ++i) {
        funcFrame.vars[i] = std::move(stack[argStartIndex + i]);
      }
      stack.Resize(argStartIndex);
    }
    // Pop function slot
    if (!stack.Empty()) {
      stack.PopBack();
    }
    if (methodForm) {
      // `co mod.func(...)` / `co obj.attrFn(...)`: the callee resolved as a
      // plain function, but the receiver slot the compiler pushed below the
      // name slot is still on the operand stack - pop it too.
      if (!stack.Empty()) {
        stack.PopBack();
      }
    }
  }

  // Missing-argument direction: a plain call fills defaults (or throws
  // "missing required argument") before the body runs; the spawn must keep
  // the same contract, otherwise the fault surfaces later from the callee
  // body as "variable used before initialization" instead of pointing at
  // the spawn site. Methods bind 'this' at vars[0].
  const size_t boundArgs = isMethod ? argsSize + 1 : argsSize;
  for (size_t i = boundArgs; i < paramsSize; ++i) {
    const auto &defaultValue = callCode->argDefaults[i];
    if (!HasArgDefault(defaultValue)) {
      GcUnref(reinterpret_cast<GcHeader *>(hf));
      if (isMethod) {
        throw TypeError("missing required argument '" + callCode->argNames[i] + "' for method '" +
                          std::string(funcNameSlot.GetString()->c_str()) + "'",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      throw TypeError("missing required argument '" + callCode->argNames[i] + "' for function '" + callCode->name + "'",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    funcFrame.vars[i] = ConvertConstType(defaultValue);
  }
  ValidateParamTypes(*callCode, funcFrame, boundArgs, GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());

  hf->ForceState(CORO_READY);
  hf->stack.push_back(std::move(root));
  hf->stack.push_back(std::move(funcFrame));
  hf->stack.resize(32);  // Pre-allocate to avoid reallocation during nested calls
  hf->stackDepth = 2;
  if (memdbg::MemDebugOn()) {
    hf->suspendPc = hf->stack[hf->stackDepth - 1].pc;
    hf->suspendCode = hf->stack[hf->stackDepth - 1].code;
  }
  // Anchor the spawned closure (co on a function expression): the operand
  // stack slot is popped right after this returns, so the coroutine must
  // hold its own reference or its captured upvalues can be reaped while it
  // is parked. closureAnchor is an early COPY - the crbegin reference is not
  // guaranteed stable across the frame setup above.
  hf->retainedClosure = closureAnchor;

  GcRef(reinterpret_cast<GcHeader *>(hf));  // scheduler ownership slot
  // queuePinned marks the reference above as the scheduler queue entry
  // backing, so EnqueueRunnable reuses it instead of stacking a second
  // entry reference; FinishCoro consumes it at completion. Same contract
  // as SpawnFunctionCoro below - without the flag the queue entry and the
  // ownership ref above are TWO units for ONE entry, and the completion
  // release leaves the second unit on every completed frame (the per-spawn
  // HeapFrame leak).
  hf->queuePinned.store(true, std::memory_order_relaxed);
  if (mnParallel_) {
    hf->schedOwned = true;
  }
  EnqueueRunnable(hf);

  Slot coroSlot = Slot::Coro(hf);
  stack.EmplaceBack(std::move(coroSlot));
  // Refcount: 1 from the readyQueue_ slot + 1 from Slot::Coro (user handle) = 2.
  // readyQueue_ cleanup calls GcUnref; slot destruction also calls GcUnref to reach zero.
  // Release the construction anchor (the first GcRef above) now that the coroutine is
  // rooted both by readyQueue_ and by the returned slot - otherwise the HeapFrame
  // permanently leaks with a leftover refcount.
  LOG_D << "SpawnCoro: spawned coroutine codeIndex=" << codeIndex << ", name=" << callCode->name;
  return hf;
}

// Spawn a child coroutine directly from C++ (no ALang operand stack):
// builds the root frame (module globals) and the function frame with the
// given arguments, marks it scheduler-owned and enqueues it. The scheduler
// holds one reference; the completion callback fires exactly once at
// CORO_DONE with the result slot ('faulted' true on an uncaught exception).
// Used by native modules that need ALang callbacks executed as full
// coroutines (http.serve handler mode).
Slot VM::SpawnFunctionCoro(size_t codeIndex, Object *moduleObject, Upvalue **upvalues,
                           const std::vector<Slot> &callArgs, std::function<void(Slot &, bool)> onComplete,
                           Slot closureAnchor) {
  // Lazy-form promotion trigger: this is a coroutine-creation funnel just
  // like SpawnCoroFromStack (the native-module path - module API
  // SpawnFunctionCoro, http.serve handler mode), so the FIRST spawn through
  // it must promote the pool the same way. Without it, a program whose only
  // coroutines come from native modules stays single-executor forever and
  // the promotion contract ("promote at the first spawn, whichever funnel")
  // has a hole. Safe from any calling thread: the state flips are the same
  // pattern the spawn-instruction path already exercises from workers.
  MnPromote();
  // Same live-coroutine ceiling as SpawnCoroFromStack: handler-mode spawns
  // (http.serve) are unbounded by construction, so an uncounted funnel
  // would bypass --max-coroutines entirely. FinishCoro's exactly-once gate
  // owns the decrement for these frames like every other coroutine.
  const int64_t liveAfterAdd = liveCoroCount_.fetch_add(1, std::memory_order_relaxed) + 1;
  if (maxCoroutines_.load(std::memory_order_relaxed) > 0 &&
      liveAfterAdd > maxCoroutines_.load(std::memory_order_relaxed)) {
    liveCoroCount_.fetch_sub(1, std::memory_order_relaxed);
    EmitEvent("budget_exceeded", "{\"kind\":\"coroutines\",\"limit\":" + std::to_string(MaxCoroutines()) +
                                   ",\"observed\":" + std::to_string(liveAfterAdd) + ",\"file\":\"" +
                                   GetCurrentFileName() + "\",\"line\":" + std::to_string(GetCurrentLineno()) + "}");
    throw BudgetExceededError("coroutine limit exceeded (--max-coroutines)", GetCurrentFileName(), GetCurrentLineno(),
                              GetCurrentColStart(), GetCurrentColLen(), "coroutines");
  }
  const auto &callCode = codes()[codeIndex];
  HeapFrame *hf = GcNew<HeapFrame>();
  // Spawn-order scheduling id (see SpawnCoroFromFunction).
  hf->logCoroId = coroLogIdSeq_.fetch_add(1, std::memory_order_relaxed) + 1;
  // Construction anchor: released after the scheduler + completion refs are
  // established below (same balance as SpawnCoroFromStack).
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
  // The frame carries the spawned closure's identity (the caller's anchor
  // copy): an own-name read inside the body compiles to LoadSelf, which
  // reads the running closure off this field.
  funcFrame.retainedCallable = std::move(closureAnchor);
  funcFrame.vars.assign(callCode.symbols.size(), Slot());

  const size_t argCount = std::min(callArgs.size(), funcFrame.vars.size());
  for (size_t i = 0; i < argCount; ++i) {
    funcFrame.vars[i] = callArgs[i];
  }

  hf->ForceState(CORO_READY);
  hf->stack.push_back(std::move(root));
  hf->stack.push_back(std::move(funcFrame));
  hf->stack.resize(32);
  hf->stackDepth = 2;
  if (memdbg::MemDebugOn()) {
    hf->suspendPc = hf->stack[hf->stackDepth - 1].pc;
    hf->suspendCode = hf->stack[hf->stackDepth - 1].code;
  }
  hf->onComplete = std::move(onComplete);

  GcRef(reinterpret_cast<GcHeader *>(hf));  // scheduler ownership slot
  // queuePinned marks the reference above as the scheduler queue entry
  // backing, so CoroScheduler::Enqueue reuses it instead of stacking a
  // second entry reference; FinishCoro consumes it at completion.
  hf->queuePinned.store(true, std::memory_order_relaxed);
  if (mnParallel_) {
    hf->schedOwned = true;
  }
  EnqueueRunnable(hf);
  // Balance the construction anchor: rooted by the scheduler ref + the
  // completion path's release (FinishCoro / legacy cleanup) and, when the
  // caller keeps the returned handle slot, by that slot's reference.
  GcUnref(reinterpret_cast<GcHeader *>(hf));

  Slot coroSlot = Slot::Coro(hf);
  return coroSlot;
}

void VM::InstCo(ssize_t offset) {
  HeapFrame *hf = SpawnCoroFromStack(offset);
  // The handle slot on the stack and the readyQueue_ entry both root the
  // HeapFrame; balance the GcRef from SpawnCoroFromStack so it is exactly
  // rooted once.
  GcUnref(reinterpret_cast<GcHeader *>(hf));
  LOG_D << "InstCo: spawned coroutine codeIndex=" << hf->logCoroId;
}

void VM::InstYield(ssize_t offset) {
  HeapFrame *hf = E().currentCoro_;
  // Cancellation point: a pending cancel() delivered at the bare `yield`
  // surfaces as the yield's own exception, so the try region the body
  // wrapped around its yields catches it (the SPEC's catchable-delivery
  // contract). The instruction-boundary injection path cannot guarantee
  // that: a stress preemption parks the coroutine between iterations, and
  // the resume pc sits outside every try region. The slice-injection defer
  // hands delivery here; coroutines without a further yield fall back to
  // the instruction-boundary delivery within one extra slice.
  if (hf != nullptr && offset == 0 && hf->cancelRequested.exchange(false, std::memory_order_acq_rel)) {
    CancelDetachParkedState(hf);
    TrThrow(CancelledError("coroutine cancelled", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen()));
  }
  // Generator yield (`yield expr`, emitted with offset=1): the compiler left
  // the yielded value on the stack top - move it into the frame's result and
  // stop the step driver. Bare `yield` (offset=0) keeps the pure coroutine
  // semantics: flag only, no stack effect.
  if (hf != nullptr && hf->isGenerator && offset == 1) {
    auto &stack = CurrentStack();
    if (!stack.Empty()) {
      hf->result = std::move(stack.Back());
      stack.PopBack();
    } else {
      hf->result = Slot::Void();
    }
    hf->generatorYielded = true;
  }
  // Bare-yield park marker: the round-robin keeps a coroutine parked by its
  // own `yield` frozen (it must observe "suspended" until an observer drives
  // it), while budget-preempted slices stay rotation-eligible. Native-park
  // teardowns also request a slice yield, so the marker is set HERE - on the
  // user-level yield statement - not from the shared request flag. The
  // timestamp arms the starvation valve (see yieldParkedAtMs in vm.h).
  if (hf != nullptr && !hf->isGenerator) {
    hf->yieldParked = true;
    hf->yieldParkedAtMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
  }
  E().coroYieldRequested_ = true;
}

std::string VM::CoroTag() const {
  if (E().currentCoro_ == nullptr) {
    return " coro=nil";
  }
  char buf[32];
  std::snprintf(buf, sizeof(buf), "0x%p", (void *)E().currentCoro_);
  return std::string(" coro=") + buf + "(" + CoroStateStr(E().currentCoro_->state) + ")";
}

}  // namespace vm
}  // namespace lang
