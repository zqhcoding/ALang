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

// eval/exec: the recursive-add fast path, the exec-bound bootstrap, the
// nested call driver (CallFunctionAndReturn with its own dispatch loop),
// the EvalOrExec interpreter loop and the graph-mode plumbing, extracted
// verbatim from vm.cc.
#include "vm/vm.h"
#include "common/logger.h"
#include "vm/core/coro/coro_internal.h"
#include "common/crash_stack.h"
#include "common/env_limits.h"

#include <vector>

#if defined(__SANITIZE_ADDRESS__)
#define AL_ASAN_BUILD 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define AL_ASAN_BUILD 1
#endif
#endif
#if defined(AL_ASAN_BUILD) && __has_include(<sanitizer/lsan_interface.h>)
#include <sanitizer/lsan_interface.h>
#define AL_LSAN_ANNOTATE 1
#endif

namespace lang {
namespace vm {

bool VM::TryRunRecursiveAddSub(size_t codeIndex, const Slot &arg, Slot &result) {
  if (arg.Type() != SlotInt || codeIndex >= codes_.size()) {
    return false;
  }
  const auto &target = codes_[codeIndex];
  if (target.type != CodeFunction || !target.returnType.empty() || target.argNames.size() != 1 ||
      target.symbols.size() != 1 || target.insts.size() != 5 || target.constants.size() < 2) {
    return false;
  }
  const auto &cmp = target.insts[0];
  const auto &baseRet = target.insts[1];
  const auto &leftCall = target.insts[2];
  const auto &rightCall = target.insts[3];
  const auto &addRet = target.insts[4];
  if (cmp.inst != Inst_CompareLocalConstJumpFalse || baseRet.inst != Inst_LoadLocalReturn ||
      leftCall.inst != Inst_CallDirectLocalConstSub || rightCall.inst != Inst_CallDirectLocalConstSub ||
      addRet.inst != Inst_BinaryAddReturn || baseRet.offset != 0) {
    return false;
  }

  const auto cmpPacked = static_cast<uint64_t>(cmp.offset);
  const auto cmpOp = static_cast<ssize_t>(cmpPacked >> 56);
  const auto cmpLocal = static_cast<size_t>((cmpPacked >> 40) & 0xFFFFULL);
  const auto cmpConstIndex = static_cast<size_t>((cmpPacked >> 24) & 0xFFFFULL);
  const auto cmpJump = static_cast<size_t>(cmpPacked & 0xFFFFFFULL);
  if (cmpOp != OpId_LessEqual || cmpLocal != 0 || cmpJump != 2 || cmpConstIndex >= target.constants.size() ||
      target.constants[cmpConstIndex].type != ConstType_int) {
    return false;
  }

  auto unpackCall = [codeIndex, &target](const InstCall &inst, ssize_t &delta) -> bool {
    const auto packed = static_cast<uint64_t>(inst.offset);
    const auto targetCode = static_cast<size_t>(packed >> 32);
    const auto localIndex = static_cast<size_t>((packed >> 16) & 0xFFFFULL);
    const auto constIndex = static_cast<size_t>(packed & 0xFFFFULL);
    if (targetCode != codeIndex || localIndex != 0 || constIndex >= target.constants.size() ||
        target.constants[constIndex].type != ConstType_int) {
      return false;
    }
    delta = target.constants[constIndex].value.int_;
    return true;
  };

  ssize_t leftDelta = 0;
  ssize_t rightDelta = 0;
  if (!unpackCall(leftCall, leftDelta) || !unpackCall(rightCall, rightDelta)) {
    return false;
  }
  // Non-terminating shapes must fall back to the interpreter: with a
  // non-positive delta the recursion argument never decreases, and the
  // native lambda below would spin until the native stack overflows
  // (SIGSEGV) instead of looping in the frame-reuse interpreter path.
  // With deltas >= 1 the SubWrap64 below cannot overflow either: n > base
  // implies n >= INT64_MIN + 1, so n - delta > INT64_MIN.
  if (leftDelta < 1 || rightDelta < 1) {
    return false;
  }

  const auto baseValue = target.constants[cmpConstIndex].value.int_;
  auto eval = [&](auto &&self, ssize_t n) -> ssize_t {
    if (n <= baseValue) {
      return n;
    }
    // Same wrap semantics as the interpreter paths (InstBinaryAdd's unsigned
    // add, InstCallDirectLocalConstSub's SubWrap64): signed + / - would be UB
    // (no -fwrapv) and could diverge from the interpreter on overflow.
    return AddWrap64(self(self, SubWrap64(n, leftDelta)), self(self, SubWrap64(n, rightDelta)));
  };

  result = Slot::Int(eval(eval, arg.GetInt()));
  return true;
}

// Call a function and collect its return value using a local execution loop.
// PushFrame for the function, execute instructions until InstReturnVal pops the frame,
// then collect the result from the caller frame's stack.
// Lazily bind a private exec for non-main threads that execute VM code
// (module-API hosts and native-module callbacks on their own threads;
// in-tree pool completions are marshalled to the event loop, but the module
// API contract allows any thread to drive ALang): without their own exec
// they would share the coordinator's frame stack and race it. Each pool exec
// is registered for GC-root tracing and freed at VM teardown. The exec also
// joins the GC safepoint quorum for the duration of each outermost call
// (PoolQuorumGuard in CallFunctionAndReturn): a pool thread executing ALang
// must be fenced by the stop-the-world mark exactly like an executor.
void VM::EnsureExecBound() {
  if (t_exec != nullptr || std::this_thread::get_id() == mainThreadId_) {
    return;
  }
  // Alternate signal stack for pool threads (sigaltstack is per-thread; see
  // MnWorkerLoop).
  lang::RegisterSignalAltStack();
  auto *exec = new VMExec();
  BindExec(exec);
  // Synthetic base frame. CallFunctionAndReturn's nested dispatch loop treats
  // frameDepth_ > savedFrameDepth as "the called function is still running"
  // and InstReturnVal only pops a frame above depth 1 (a depth-1 return takes
  // the module-return branch, which does NOT pop). A fresh exec starts with
  // an empty frame stack, so the first call's frame would sit at depth 1,
  // return without popping, and spin the loop condition forever. The base
  // frame is never dispatched (instsBase stays null; every real call pushes
  // above it), and it doubles as the landing pad for return values: the
  // normal return path moves the value into the parent frame's operand
  // stack, and CallFunctionAndReturn then reads it off exactly that frame.
  E().frameStack_.resize(1);
  E().frameDepth_ = 1;
  E().frame_ = &E().frameStack_[0];
  E().frame_->type = CodeModule;
  E().frame_->code = 0;
  // Register LAST, fully initialized: from the push onwards GcMarkRoots may
  // trace this exec's frameStack_ on the collector thread (under
  // poolExecMutex_, which serializes the list but NOT the frame stack). The
  // registration-then-resize order raced the first collection that saw the
  // exec: the marker walked a frame stack the pool thread was still building.
  {
    std::lock_guard<std::mutex> lock(poolExecMutex_);
    poolExecs_.push_back(exec);
  }
}

Slot VM::CallFunctionAndReturn(size_t codeIndex, Object *moduleObject, Upvalue **upvalues,
                               const std::vector<Slot> &callArgs, Slot closureAnchor) {
  // Generator function call: build the suspended generator frame (self, when
  // present, is callArgs[0] exactly like the inline path binds it) and return
  // the generator object without executing the body.
  if (codeIndex < codes_.size() && codes_[codeIndex].isGenerator) {
    std::vector<Slot> argsCopy = callArgs;
    return MakeGeneratorFromCall(codeIndex, moduleObject, upvalues, nullptr, std::move(argsCopy),
                                 std::move(closureAnchor));
  }
  // Pool threads running ALang callbacks need their own exec before any
  // E() access below (see EnsureExecBound).
  EnsureExecBound();

  // Cpp-transport region: nested ALang
  // execution under a native callback. TrThrow sites running under this loop
  // must keep the C++ unwind - the region-limited handler search in the catch
  // below owns the callee-region semantics (a fast longjmp to the enclosing
  // dispatch would skip it and resume inside an abandoned frame).
  CppRegionGuard cppRegion{E()};

  // Safepoint quorum membership for the whole call (pool execs only; the
  // guard joins before the first heap-touching op below and leaves on every
  // exit path - return, yield early-return, exception unwind). Must be
  // constructed AFTER EnsureExecBound (the exec identity decides membership)
  // and BEFORE PushFrame.
  PoolQuorumGuard quorumGuard(this);

  // Arrive BEFORE the first frame push: a collection already in flight
  // consumed this round's quorum before the join above was counted, so the
  // marker is NOT waiting for this thread. Parking here (the Go
  // block-on-exit-syscall shape) keeps the frame stack untouched until the
  // round completes; pushing frames or copying GC-referencing arguments
  // first would race the concurrent TraceFrameStack and could leave this
  // call's fresh frame entirely outside the mark snapshot.
  MnEnterSafepointIfRequested();

  // Track nested execution: this call runs ALang while an outer native
  // invocation (this very call's caller) is still on the stack. A CoroBlock
  // at this depth would overwrite the coroutine's single (retryPc,
  // coroNativeContext) wait slot and corrupt both waits' resumes, so blocking
  // is refused at depth > 0 (the cooperative-stdout parks spin synchronously
  // instead; every other block throws a clear RuntimeError).
  ++E().nestedNativeDepth_;
  struct DepthGuard {
    int &d;
    ~DepthGuard() { --d; }
  } depthGuard{E().nestedNativeDepth_};

  size_t savedFrameDepth = E().frameDepth_;

  // Push a new frame for the function
  E().frame_ = PushFrame(codeIndex);
  E().frame_->type = CodeFunction;
  E().frame_->moduleObject = moduleObject;
  E().frame_->upvalues = upvalues;
  // The frame carries the callee's closure identity (an independent
  // reference): an own-name read inside the body compiles to LoadSelf, which
  // reads it off this field. The generator branch above consumed the anchor
  // into the suspended frame instead.
  E().frame_->retainedCallable = std::move(closureAnchor);

  // Copy arguments into the new frame's vars
  for (size_t i = 0; i < callArgs.size() && i < E().frame_->numVars; ++i) {
    E().frame_->vars[i] = callArgs[i];
  }
  E().AnchorIP();

  // Local execution loop: run instructions until E().frameDepth_ drops back
  // to savedFrameDepth, which means the function has returned. Exit on
  // E().coroYieldRequested_ too: a nested native blocking call (async I/O) sets it
  // and rewinds the current frame's pc to re-dispatch on resume. These callers
  // must not consume a real result below - returning early prevents an
  // infinite re-execution loop of the yielding native call.
  //
  // A try/catch INSIDE the called function must be resolved HERE. If the
  // exception escaped to the enclosing dispatch loop's handler search instead,
  // that search would accept the callee's own handler as valid (its frame is
  // still pushed) and resume execution inside this abandoned frame after the
  // native caller has already unwound - the callee's eventual return value
  // then lands where the native call's result belongs (observed as
  // [1,2,3].map(cb) returning the first callback return value, and http.post
  // with a chunkCb that catches internally returning the callback's bool
  // instead of the Response object).
  // Per-call executor pin (same reasoning as RunCoroSlice): EnsureExecBound
  // above has fixed this thread's executor identity, so the dispatch loop
  // reads through the cached pointer instead of paying a TLS indirection
  // on every access.
  VMExec *const e = &E();
  for (;;) {
    try {
      // Nested-loop deadline watch: this local execution loop has no
      // instruction budget (it serves native callbacks like sorted/map
      // comparators), so a slow callback could starve sibling coroutines
      // indefinitely. Force-yielding here is NOT an option - the native
      // caller would observe a bogus Void result (same contract as the
      // "no async I/O in callbacks" rule) - so an overstayed deadline only
      // sets E().coroDeadlineBlown_ and the enclosing slice yields at its next
      // instruction check, right after the callback completes. The same
      // cadence also polls the GC safepoint request (see the cadence gate
      // below): pool execs have no slice boundaries, so this poll is their
      // only barrier arrival point while executing ALang.
      uint64_t nestedDeadlineChecks = 0;
      while (e->frameDepth_ > savedFrameDepth && !e->coroYieldRequested_) {
        e->frame_ = &e->frameStack_[e->frameDepth_ - 1];
        e->AnchorIP();
        while (e->ip_ < e->ipEnd_ && !e->coroYieldRequested_) {
          ssize_t offset = e->ip_->offset;
          int instType = e->ip_->inst;
          ++e->ip_;
          e->frame_->pc = e->ip_ - e->frame_->instsBase;
          // SysMon dispatch tick (see RunCoroSlice's main loop): callbacks
          // dispatched through this nested loop are compute too - a frozen
          // tick must mean "parked in a native call", not "running a
          // comparator".
          e->dispatchTick_.fetch_add(1, std::memory_order_relaxed);
          // Cadence gate (first instruction, then every
          // kCoroSliceTimeCheckInterval): safepoint arrival + deadline check.
          // The safepoint check makes pool execs participate in the GC
          // barrier from inside their callback execution - without it, a
          // pool thread mutates the heap freely while a barrier round marks
          // it. Executor threads arriving here park mid-callback, which is
          // invisible to the blocked native caller (pure latency) and safe:
          // the check runs between instructions with no locks held. The
          // deadline half only marks coroDeadlineBlown_ (callbacks must not
          // be interrupted mid-flight - the native caller would observe a
          // bogus Void result).
          if ((nestedDeadlineChecks++ & (kCoroSliceTimeCheckInterval - 1)) == 0) {
            MnEnterSafepointIfRequested();
            if (!e->coroDeadlineBlown_ && e->sliceDeadline_ != std::chrono::steady_clock::time_point{} &&
                std::chrono::steady_clock::now() >= e->sliceDeadline_) {
              e->coroDeadlineBlown_ = true;
            }
          }

          // Trace hook: "line" event in local execution loop
          if (traceActive_) {
            int curLineno = (e->ip_ - 1)->lineno;
            if (curLineno != e->lastTraceLineno_ && curLineno > 0) {
              e->lastTraceLineno_ = curLineno;
              CallTraceHook("line", Slot());
            }
          }

          // Debug breakpoint/step check in local execution loop
          if (debugActive_) {
            CheckDebugBreak();
          }

          switch (instType) {
#define INSTRUCTION(I) \
  case Inst_##I:       \
    Inst##I(offset);   \
    break;
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION
            case Inst_End:
              break;
            default:
              throw RuntimeError("internal VM error", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                                 GetCurrentColLen());
          }

          // If the function returned (E().frameDepth_ dropped), break inner loop
          if (e->frameDepth_ <= savedFrameDepth) {
            break;
          }

          // Re-anchor if frame changed (e.g., after PushFrame or PopFrame from nested calls)
          e->frame_ = &e->frameStack_[e->frameDepth_ - 1];
          e->AnchorIP();
        }
      }
      break;  // function returned, or yielded to the scheduler
    } catch (Exception &ex) {
      // Fire "exception" trace event in local execution loop
      if (traceActive_) {
        CallTraceHook("exception", ex.value());
      }
      // Capture the ALang call chain before any frame is popped (the same
      // contract as the dispatch landing's search). Stamping the chain on
      // the exception keeps it across the rethrow below when no handler in
      // this callee region matches.
      ExceptionCallStack frames;
      TakeExceptionCallStack(ex, frames);
      // Search handlers pushed by frames of THIS callee region only
      // (frameDepth > savedFrameDepth). Handlers at or below savedFrameDepth
      // belong to the caller context and must stay on the handler stack for
      // the enclosing dispatch loop's own search after we re-throw.
      bool handled = false;
      while (!E().exceptionHandlers_.empty()) {
        auto handler = E().exceptionHandlers_.back();
        if (handler.frameDepth <= savedFrameDepth) {
          break;  // caller-region handler - leave it for the outer search
        }
        E().exceptionHandlers_.pop_back();
        if (IsStaleExceptionHandler(handler)) {
          continue;
        }
        // Panic unwinding skips catch handlers entirely; only finally
        // landing pads run (their bare re-throw continues the panic).
        if ((ex.isPanic() || ex.isUncatchable()) && !handler.isFinally) {
          continue;
        }
        while (E().frameDepth_ > handler.frameDepth) {
          PopFrame(true);
        }
        E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
        E().AnchorIP();
        while (CurrentStack().Size() > handler.stackDepth) {
          CurrentStack().PopBack();
        }
        E().thrownValue_ = ex.value();
        if ((E().thrownValue_.Type() == SlotVoid || ex.isPanic()) && (ex.isRuntimeError() || !ex.className().empty())) {
          auto *info = GcNew<ExceptionInfo>();
          // Root info before any allocation that may trigger Collect: the
          // Intern() calls below may fire GC while info is still unreferenced
          // from E().thrownValue_ (same reasoning as the RunCoroSlice search).
          GcCollector::TempRootGuard infoGuard(reinterpret_cast<GcHeader *>(info));
          // filename/lineno/col must describe the throw site, not the catch
          // site: unwinding popped the throwing frame, so filename() here
          // names the catching frame's module. The C++ exception carries the
          // throw-site file it captured at construction time.
          info->filename = stringPool_.Intern(!ex.filename().empty() ? ex.filename() : filename())->data.c_str();
          info->message = stringPool_.Intern(ex.what())->data.c_str();
          info->className = ex.className().empty() ? std::string("RuntimeError") : ex.className();
          info->lineno = ex.lineno();
          info->colStart = ex.colStart();
          info->colLen = ex.colLen();
          info->extAttrs = ex.extAttrs();
          info->panic = ex.isPanic();
          info->payload = ex.value();
          info->stack = frames;
          E().thrownValue_ = Slot::Exception(info);
        } else if (E().thrownValue_.Type() == SlotException) {
          auto *passInfo = static_cast<ExceptionInfo *>(E().thrownValue_.GetPtr());
          if (passInfo != nullptr && passInfo->stack.frameCount == 0 && frames.frameCount != 0) {
            passInfo->stack = frames;
          }
        } else if (frames.frameCount != 0) {
          // Raw thrown value: the chain is recorded on the catching
          // coroutine (matched by value identity for traceback(e)); skip
          // when no coroutine frame drives this call.
          HeapFrame *owner = E().currentCoro_;
          if (owner != nullptr) {
            owner->rawExceptionValue = E().thrownValue_;
            owner->rawExceptionStack = frames;
            owner->rawExceptionStackValid = true;
          }
        }
        if (handler.catchPc != 0) {
          if (!handler.isFinally && handler.catchVarIndex != -1) {
            CurrentStack().EmplaceBack(E().thrownValue_);
          }
          E().frame_->pc = handler.catchPc;
          E().AnchorIP();
          handled = true;
          break;
        }
      }
      if (!handled) {
        // No handler inside the callee region: pop the callee frames so the
        // enclosing handler search never sees (and resumes inside) an
        // abandoned frame, then let the exception propagate to the caller.
        while (E().frameDepth_ > savedFrameDepth) {
          PopFrame(true);
        }
        E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
        E().AnchorIP();
        throw;
      }
      // handled: loop back and keep executing the callee at the catch pc
    }
  }

  // A nested native blocking call yielded (async I/O) inside the function.
  // The current frame's pc was already rewound to the yielding native call so
  // the coroutine can re-dispatch it on resume. CallFunction callers must not
  // pass functions that perform async I/O (use RunFunctionToCompletion for
  // those); return Void so control unwinds without consuming a bogus result
  // or spinning the dispatch loop.
  if (E().coroYieldRequested_) {
    E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
    E().AnchorIP();
    return Slot::Void();
  }

  // The result was pushed onto the caller frame's stack by InstReturnVal
  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
  if (CurrentStack().Empty()) {
    throw TypeError("function returned no value", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  Slot result = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  E().AnchorIP();

  LOG_D << "CallFunctionAndReturn: result = " << ToString(result);
  return result;
}

void VM::RunMethodFinalizer(Object *obj, ssize_t codeIndex, Object *module, Upvalue **upvalues) {
  if (codeIndex < 0 || static_cast<size_t>(codeIndex) >= codes_.size()) {
    return;
  }
  // The finalize queue drains at mutator safe points, and the slice-entry
  // point runs before the coroutine's frames are swapped in: frameDepth_ is
  // zero there. CallFunctionAndReturn needs a caller frame below the callee
  // both for the return-value landing slot and for InstReturnVal's depth-1
  // module-return branch, so install a throwaway base frame for the call.
  // Pool execs get the same base frame permanently from EnsureExecBound; the
  // main exec has none between slices.
  bool pushedBase = false;
  if (E().frameDepth_ == 0) {
    if (E().frameStack_.empty()) {
      E().frameStack_.resize(1);
    }
    E().frameStack_[0] = Frame();
    Frame &base = E().frameStack_[0];
    base.type = CodeModule;
    base.code = 0;
    base.instsBase = nullptr;
    base.instsCount = 0;
    base.pc = 0;
    E().frameDepth_ = 1;
    E().frame_ = &base;
    E().ip_ = nullptr;
    E().ipEnd_ = nullptr;
    pushedBase = true;
  }
  struct FinalizerBaseGuard {
    VMExec *e;
    bool active;
    size_t entryDepth;
    ~FinalizerBaseGuard() {
      if (active) {
        // Drop the whole temporary stack: the base and the callee frame are
        // both synthetic to this depth-0 call, and the callee's vars still hold
        // the dying object as self. Leaving that stale frame in the stack would
        // keep a dangling reference alive after the finalize queue frees the
        // object.
        e->frameStack_.clear();
        e->frameDepth_ = 0;
        e->frame_ = nullptr;
        e->ip_ = nullptr;
        e->ipEnd_ = nullptr;
        return;
      }
      // Popping only rewinds the depth: the frames the finalizer call pushed
      // keep their vars until a later call reuses the same index, and the
      // finalizer frame's self slot goes on holding the finalized object as
      // a root. An object the finalizer revived then survives its second
      // death for as long as no call reaches that depth. Release the residue
      // of every frame above the entry depth here.
      for (size_t i = entryDepth; i < e->frameStack_.size(); ++i) {
        VM::ClearDeadFrame(e->frameStack_[i]);
      }
    }
  } baseGuard{&E(), pushedBase, E().frameDepth_};
  std::vector<Slot> callArgs;
  // Class-declared method code receives the dying object as self in
  // vars[0] (the same binding the inline method dispatch does); a closure
  // assigned to the attribute runs without a receiver.
  if (codes_[static_cast<size_t>(codeIndex)].parentClassCodeIndex != 0) {
    callArgs.push_back(Slot::MakeObject(obj));
  }
  // No closure anchor here: a closure-form __finalize stays alive through the
  // object's attr slot for the duration of the call, and a generator-form
  // finalizer is inert by contract (the call returns an unconsumed generator
  // object and the body never runs - a finalizer must run to completion).
  CallFunctionAndReturn(static_cast<size_t>(codeIndex), module, upvalues, callArgs, Slot());
}

// Run a function to completion as a fresh child coroutine. Mirrors the
// coroutine construction in InstCo (root module frame + function frame) but
// synchronously drives the child to completion via RunCoroUntilDone, which
// pumps the event loop whenever the function blocks on async I/O. This makes
// ALang functions that use blocking natives (e.g. fs.readFile) callable from
// native code without the re-entrant native frame problem caused by yielding
// on the caller's own stack.
Slot VM::RunFunctionToCompletion(size_t codeIndex, Object *moduleObject, Upvalue **upvalues,
                                 const std::vector<Slot> &callArgs) {
  auto &codesRef = codes();
  if (codeIndex >= codesRef.size()) {
    throw RuntimeError("RunFunctionToCompletion: invalid code index", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &callCode = codesRef[codeIndex];
  if (callCode.type != CodeFunction) {
    throw TypeError("RunFunctionToCompletion requires a function, not a graph", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Pool threads driving a child coroutine need their own exec before any
  // E() access below (module-API hosts may call this directly), plus the
  // safepoint quorum membership for the whole drive - the drive's wait loop
  // (PoolThreadWaitDone) parks at GC safepoints and the child's completion
  // must not be lost to an uncounted arrival. Same join-then-arrive shape as
  // CallFunctionAndReturn.
  EnsureExecBound();
  PoolQuorumGuard quorumGuard(this);
  MnEnterSafepointIfRequested();

  HeapFrame *hf = GcNew<HeapFrame>();
  // Held-during-run reference: RunCoroUntilDone's nested loop GcUnref's DONE
  // coroutines it finds in readyQueue_, which may include hf (removing it from
  // the queue) while this RunCoroUntilDone call still needs it. GcUnref below
  // balances this reference after the result has been captured.
  GcRef(reinterpret_cast<GcHeader *>(hf));

  // Find the module-level code for global variable access within the child
  // coroutine. The root frame must point to module code so GlobalVars()/
  // GlobalSyms() (which use E().frameStack_.front().code) resolve correctly.
  size_t moduleCodeIndex = 0;  // Default: top-level module code
  if (moduleObject != nullptr) {
    moduleCodeIndex = moduleObject->classCodeIndex;
  }
  const auto &moduleCode = codesRef[moduleCodeIndex];

  // Root frame: acts as caller to receive the return value and provides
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
  for (size_t i = 0; i < moduleCode.symbols.size(); ++i) {
    root.SymbolIndex()[moduleCode.symbols[i]] = static_cast<ssize_t>(i);
  }
  // Copy global variable values so the child coroutine can access
  // already-defined module-level variables. Executor threads snapshot the
  // driving frame's root vars; a pool exec's base frame carries none, so the
  // authoritative module attrs (every StoreGlobal writes there) is the
  // source instead.
  if (E().schedWorkerId_ >= 0 && !E().frameStack_.empty()) {
    const auto &mainModuleVars = E().frameStack_.front().vars;
    size_t copySize = std::min(root.vars.size(), mainModuleVars.size());
    for (size_t i = 0; i < copySize; ++i) {
      if (mainModuleVars[i].Type() != SlotInvalid && mainModuleVars[i].Type() != SlotEnd) {
        root.vars[i] = mainModuleVars[i];
      }
    }
  } else if (moduleObject != nullptr) {
    // Same lock discipline as InstLoadGlobal/InstStoreGlobal: the module
    // attrs are mutated cross-thread (parallel stores, the sync-back paths),
    // so the snapshot read below must not race an Insert.
    auto globalLock = LockGlobalVars();
    for (size_t i = 0; i < root.vars.size() && i < moduleCode.symbols.size(); ++i) {
      uint32_t nameId = SymInternId(moduleCodeIndex, static_cast<ssize_t>(i));
      auto *found = moduleObject->attrs.Find(nameId);
      if (found != nullptr && found->Type() != SlotInvalid && found->Type() != SlotEnd) {
        root.vars[i] = *found;
      }
    }
  }

  // Function frame with args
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
  funcFrame.vars.assign(callCode.symbols.size(), Slot());
  for (auto &v : funcFrame.vars) {
    v = Slot();
  }

  size_t paramsSize = callCode.argNames.size();
  if (callArgs.size() > paramsSize) {
    GcUnref(reinterpret_cast<GcHeader *>(hf));
    throw TypeError("RunFunctionToCompletion arguments size(" + std::to_string(callArgs.size()) +
                      ") should not exceed parameters size(" + std::to_string(paramsSize) + ").",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  for (size_t i = 0; i < callArgs.size() && i < paramsSize; ++i) {
    funcFrame.vars[i] = callArgs[i];
  }

  hf->ForceState(CORO_READY);
  hf->stack.push_back(std::move(root));
  hf->stack.push_back(std::move(funcFrame));
  hf->stack.resize(32);  // Pre-allocate to avoid reallocation during nested calls
  hf->stackDepth = 2;
  if (memdbg::MemDebugOn()) {
    hf->suspendPc = hf->stack[hf->stackDepth - 1].pc;
    hf->suspendCode = hf->stack[hf->stackDepth - 1].code;
  }

  // Refcount balance:
  //   - GcRef at line 3119  : held-during-run anchor (covers hf across the
  //                          nested RunCoroUntilDone loop, which GcUnref's DONE
  //                          coroutines it pops from readyQueue_ - including
  //                          potentially hf itself if a sibling frees it).
  //   - GcRef below         : readyQueue_ ownership slot.
  //   - RunCoroUntilDone cleanup : GcUnref's hf once it reaches CORO_DONE
  //                          (releases the readyQueue_ ref, refcount back to 1).
  //   - GcUnref after the call : releases the held-during-run anchor
  //                          (refcount 0, frees hf). The result Slot was
  //                          copied out of hf->result before the free.
  // Unlike InstCo, there is no Slot::Coro user handle to keep hf alive
  // after this function returns, so the held-during-run anchor MUST stay
  // pinned until RunCoroUntilDone returns - releasing it early (as a prior
  // commit did) makes the cleanup GcUnref free hf, then the trailing
  // GcUnref writes through freed slab memory and corrupts the freelist.
  GcRef(reinterpret_cast<GcHeader *>(hf));
  // The reference above backs the queue/mailbox entry this frame is handed to
  // below (scheduler queue, readyQueue_ or externalSubmitCoros_). Marking
  // queuePinned here makes CoroScheduler::Enqueue reuse it instead of stacking
  // a second entry reference; FinishCoro consumes it at completion.
  hf->queuePinned.store(true, std::memory_order_relaxed);
  // Parallel runtime: the child goes to the scheduler queue (schedOwned) so
  // the calling worker's RunCoroUntilDone assist loop can pull and run it
  // locally; a readyQueue_ push would make it invisible to the assist loop
  // (readyQueue_ is main-thread territory) and the serving request would be
  // lost when the caller parks.
  if (mnParallel_) {
    hf->schedOwned = true;
    sched_->Enqueue(hf);
  } else if (E().schedWorkerId_ >= 0) {
    readyQueue_.push_back(hf);
  } else {
    // Single-worker pool-exec drive: readyQueue_ is coordinator-only, so the
    // handoff goes through the external-submit mailbox. The coordinator
    // merges it at its next drive-loop top (slice boundary); the stop-fd poke
    // bounds the wait when it is parked inside the event-loop pump.
    {
      std::lock_guard<std::mutex> lock(externalSubmitMutex_);
      externalSubmitCoros_.push_back(hf);
    }
    if (eventLoop_ != nullptr) {
      lang::StopEventLoop(eventLoop_);
    }
  }

  LOG_D << "RunFunctionToCompletion: codeIndex=" << codeIndex << ", name=" << callCode.name;
  Slot rfcResult = RunCoroUntilDone(hf);
  // Release the held-during-run anchor. RunCoroUntilDone's cleanup has already
  // released the readyQueue_ reference (hf is no longer in readyQueue_), so
  // this is the last reference and frees hf.
  GcUnref(reinterpret_cast<GcHeader *>(hf));
  return rfcResult;
}

// Run all registered exit handlers (registerExitHandler) in LIFO order. Called
// from VM::Run's exit paths (normal return, SystemExit, unhandled exception)
// BEFORE EmergencyReleaseAll, so module objects are still alive and the main
// module frame (pinned by mainCoroSlot_) still holds the global variables.
// Handlers run as fresh child coroutines (like RunFunctionToCompletion) so they
// may await on async I/O; their result is discarded. An exception in one
// handler is reported to stderr and later handlers still run.

Slot VM::EvalOrExec(const char *codeStr, Object *globalDict, Object *localDict, bool isEval) {
  // Cpp-transport region: eval/exec compiles and dispatches its own code
  // below; keep every throw inside it on the C++ unwind path.
  CppRegionGuard cppRegion{E()};
  // Step 0: Try the resident-code cache (keyed by string content)
  std::string cacheKey(codeStr);
  size_t baseIdx = 0;
  bool fromCache = false;
  {
    std::lock_guard<std::recursive_mutex> cacheLock(lazyCacheMutex_);
    auto iter = evalCache_.find(cacheKey);
    if (iter != evalCache_.end()) {
      baseIdx = iter->second.baseIdx;
      fromCache = true;
    }
  }

  std::vector<Code> evalCodes;
  if (!fromCache) {
    // Step 1: Lex + Parse + Compile. A malformed string must throw a
    // RuntimeError (survivable, catchable by the evaluator's caller), never
    // exit() the whole VM. FrontendFatal (a runtime_error subclass) is the
    // containerized fatal path from every lexer/parser/compiler defect.
    auto *evalLexer = new lexer::Lexer(codeStr, "<eval>");
    auto *evalParser = new parser::Parser(evalLexer);
    try {
      evalParser->ParseCode();
    } catch (std::exception &ex) {
      delete evalParser;
      delete evalLexer;
      throw RuntimeError(std::string(isEval ? "eval" : "exec") + std::string(": syntax error: ") + ex.what(),
                         filename(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    auto *evalCompiler = new compiler::Compiler(evalParser);
    // Module imports inside eval must anchor at the same root entry dir the
    // main compile used: "<eval>" has no parent, so the loader fell back to
    // the cwd and the canonical module ids diverged from the ones the
    // runtime import probe resolves (ImportError on every eval import).
    std::string evalEntryDir = nativeModuleLoader_.GetEntryDirectory();
    if (!evalEntryDir.empty()) {
      evalCompiler->SetEntryDirectory(evalEntryDir);
      evalCompiler->AddModuleImportPath(evalEntryDir);
    }
    evalCompiler->ImportSymbols(codes_[0].symbols);
    // Classes defined before this string (the host module, earlier eval and
    // exec strings) are visible for inheritance: a class this string
    // defines with one of them as its base gets the base's attributes,
    // methods and attribute initializers.
    {
      std::vector<Code> residentClasses;
      for (const auto &existing : codes_) {
        if (existing.type == CodeClass) {
          residentClasses.push_back(existing);
        }
      }
      evalCompiler->RegisterResidentClasses(std::move(residentClasses));
    }
    evalCompiler->setUseDictAccess(true);
    try {
      evalCompiler->Compile();
    } catch (std::exception &ex) {
      // A compile-stage failure (e.g. the expression-depth limit on a huge
      // runtime-built chain) must stay survivable: convert to a catchable
      // RuntimeError, mirroring the parse-stage policy above.
      delete evalCompiler;
      delete evalParser;
      delete evalLexer;
      throw RuntimeError(std::string(isEval ? "eval" : "exec") + std::string(": compile error: ") + ex.what(),
                         filename(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }

    // Strip trailing PopTop for eval (keep for exec: expression result discarded)
    if (isEval) {
      auto &codesRef = const_cast<vm::StableVector<Code> &>(evalCompiler->codes());
      for (size_t ci = 0; ci < codesRef.size(); ++ci) {
        auto &code = codesRef[ci];
        while (!code.insts.empty() && code.insts.back().inst == Inst_PopTop) {
          code.insts.pop_back();
        }
      }
    }

    // Intern all string constants so the cached codes survive compiler deletion
    evalCodes = std::vector<Code>(evalCompiler->codes().begin(), evalCompiler->codes().end());
    for (auto &code : evalCodes) {
      StabilizeConstants(code.constants);
    }

    delete evalCompiler;
    delete evalParser;
    delete evalLexer;

    // Publish under the cache lock. A concurrent eval of the same source
    // may have appended its own copy between our miss and our compile:
    // the winner's base index stands and our codes are discarded (memory
    // only, no correctness impact). The append mutex comes FIRST here and
    // the cache lock nests inside it - InternCodeSymbols (which Interns
    // into the lazy caches) re-enters the append mutex recursively, and
    // keeping one global order (append -> cache) is what keeps the import
    // writer from deadlocking against this one.
    {
      std::lock_guard<std::recursive_mutex> appendLock(codesAppendMutex_);
      std::lock_guard<std::recursive_mutex> cacheLock(lazyCacheMutex_);
      auto iter = evalCache_.find(cacheKey);
      if (iter != evalCache_.end()) {
        baseIdx = iter->second.baseIdx;
        fromCache = true;
      } else {
        // Step 2: Append compiled codes to VM codes_ (resident, once).
        baseIdx = codes_.size();
        for (auto &c : evalCodes) {
          codes_.push_back(std::move(c));
        }
        // Adjust code-table references from the eval compiler's own numbering
        // to the merged table. Instruction offsets shift exactly like the
        // module-import path; a class's methodTable and a method code's
        // parentClassCodeIndex also hold code indices, and method dispatch
        // reads them - an eval-defined class otherwise calls into the stale
        // numbering and lands on an unrelated callable. This must run before
        // the intern pass below, which builds the flat dispatch mirrors from
        // these values. The whole merge and adjustment run under the append
        // mutex: the loop's range re-reads codes_.size(), so a concurrent
        // import or reload appending between the publish above and this loop
        // would extend the range past this eval's own codes and add this
        // eval's base a second time to the importer's already remapped
        // operands (the DefineFunc operand corruption behind the eval+reload
        // crash). The unlocked growth of code 0's pool below would equally
        // race a concurrent InternCodeSymbols reader that reallocates the
        // same vector.
        size_t numEval = codes_.size() - baseIdx;
        for (size_t i = 0; i < numEval; ++i) {
          auto &code = codes_[baseIdx + i];
          for (auto &methodEntry : code.methodTable) {
            methodEntry.second += baseIdx;
          }
          if (code.parentClassCodeIndex != 0) {
            code.parentClassCodeIndex += baseIdx;
          }
          for (auto &inst : code.insts) {
            if (inst.inst == Inst_DefineFunc || inst.inst == Inst_DefineGraph || inst.inst == Inst_DefineClass ||
                inst.inst == Inst_EnterBlock) {
              inst.offset += baseIdx;
            } else if (inst.inst == Inst_CallDirect) {
              uint64_t packed = static_cast<uint64_t>(inst.offset);
              size_t codeIdx = static_cast<size_t>(packed >> 32);
              int argc = static_cast<int>(packed & 0xFFFFFFFFULL);
              inst.offset =
                static_cast<ssize_t>((static_cast<uint64_t>(codeIdx + baseIdx) << 32) | static_cast<uint64_t>(argc));
            } else if (inst.inst == Inst_CallDirectLocalConstSub) {
              uint64_t packed = static_cast<uint64_t>(inst.offset);
              size_t codeIdx = static_cast<size_t>(packed >> 32);
              size_t localIdx = static_cast<size_t>((packed >> 16) & 0xFFFFULL);
              size_t constIdx = static_cast<size_t>(packed & 0xFFFFULL);
              inst.offset =
                static_cast<ssize_t>((static_cast<uint64_t>(codeIdx + baseIdx) << 32) |
                                     (static_cast<uint64_t>(localIdx) << 16) | static_cast<uint64_t>(constIdx));
            }
          }
        }
        InternCodeSymbols(baseIdx);
        evalCache_[cacheKey] = {baseIdx};

        // Step 3: Merge all eval symbols into main module's symbol table.
        // Use name-based merging (not index-based) so cached codes work
        // correctly even when the module's symbol pool has grown since the
        // cache was created.
        {
          auto &mainSyms = codes_[0].symbols;
          auto &mainSymIdx = codes_[0].symbolIndex;
          const auto &evalSyms = codes_[baseIdx].symbols;
          for (const auto &sym : evalSyms) {
            if (mainSymIdx.find(sym) == mainSymIdx.end()) {
              ssize_t idx = static_cast<ssize_t>(mainSyms.size());
              mainSyms.push_back(sym);
              mainSymIdx[sym] = idx;
              E().frameStack_[0].SymbolIndex()[sym] = idx;
            }
          }
          if (mainSyms.size() > GlobalVars().size()) {
            GlobalVars().resize(mainSyms.size());
          }
          // The merge grew code 0's compiler-side pool; rebuild its flat
          // tables so name resolution finds the new symbols. InternCodeSymbols
          // skips codes whose pool has not grown, so an eval that defines no
          // new globals leaves code 0's tables untouched (workers read them on
          // every name resolution). It re-enters the append mutex held here.
          InternCodeSymbols(0);
        }
      }
    }
  }

  // Step 5: Create a new eval frame with dict-based resolution
  size_t savedDepth = E().frameDepth_;
  Slot result;
  result = Slot::Void();
  E().frame_ = PushFrame(baseIdx);

  // Pre-populate the new frame's names dict from custom namespace dicts
  if (globalDict != nullptr || localDict != nullptr) {
    Frame *evalFrame = E().frame_;
    auto addDictEntries = [](Frame *f, Object *dict) {
      if (dict == nullptr || dict->dictData == nullptr) {
        return;
      }
      dict->dictData->entries.ForEach([&](const Slot &key, Slot &val) {
        if (key.Type() == SlotString) {
          // Length-carrying key copy: a c_str hop truncates keys at the first
          // NUL, collapsing distinct NUL-prefixed env names onto one shadow
          // entry inside the eval frame.
          f->Names()[std::string(key.GetString()->data.data(), key.GetString()->data.size())] = val;
        }
      });
    };
    if (localDict != nullptr) {
      addDictEntries(evalFrame, localDict);
    }
    if (globalDict != nullptr && localDict != globalDict) {
      addDictEntries(evalFrame, globalDict);
    }
  }

  // Lambda to route exceptions through the eval code's try/catch handlers.
  // Returns true if handler found (dispatch should continue at catchPc).
  // If no handler found, syncs names to GlobalVars and returns false (caller re-throws).
  auto routeEvalException = [&](Exception &ex) -> bool {
    // Capture the ALang call chain before any frame is popped (the same
    // contract as the dispatch landing's search); stamping keeps it across
    // the caller's rethrow when no eval-local handler matches.
    ExceptionCallStack frames;
    TakeExceptionCallStack(ex, frames);
    while (!E().exceptionHandlers_.empty()) {
      auto handler = E().exceptionHandlers_.back();
      E().exceptionHandlers_.pop_back();
      // Skip stale handlers (see IsStaleExceptionHandler / RunCoroSlice search).
      if (IsStaleExceptionHandler(handler)) {
        continue;
      }
      // Panic unwinding skips catch handlers; finally blocks run.
      if ((ex.isPanic() || ex.isUncatchable()) && !handler.isFinally) {
        continue;
      }
      if (E().frameDepth_ > handler.frameDepth) {
        while (E().frameDepth_ > handler.frameDepth) {
          PopFrame(true);
        }
        E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
        E().AnchorIP();
      }
      if (E().frameDepth_ > 0) {
        while (CurrentStack().Size() > handler.stackDepth) {
          CurrentStack().PopBack();
        }
      }
      E().thrownValue_ = ex.value();
      // Build an ExceptionInfo GC object so `catch e : Type` can match by
      // className and the handler can read .message/.className/.extAttrs.
      // Triggered whenever the thrown C++ Exception carries a className
      // (RuntimeError, AssertionError, OSError, JSONDecodeError, ...) or is a
      // RuntimeError (which always has className="RuntimeError"); user-thrown
      // values (throw "str"/42) keep their original value slot.
      if ((E().thrownValue_.Type() == SlotVoid || ex.isPanic()) && (ex.isRuntimeError() || !ex.className().empty())) {
        auto *info = GcNew<ExceptionInfo>();
        // Root info before any allocation that may trigger Collect: SweepPhase
        // frees non-string/bytes objects regardless of refcount, so the GcRef
        // performed by Slot::Exception alone cannot protect info. The Intern()
        // calls below may allocate GcStrings and fire Collect while info is
        // still unreferenced from E().thrownValue_ (which holds the prior SlotVoid).
        GcCollector::TempRootGuard infoGuard(reinterpret_cast<GcHeader *>(info));
        // filename/lineno/col must describe the throw site, not the catch
        // site: unwinding popped the throwing frame, so filename() here
        // names the catching frame's module. The C++ exception carries the
        // throw-site file it captured at construction time.
        info->filename = stringPool_.Intern(!ex.filename().empty() ? ex.filename() : filename())->data.c_str();
        info->message = stringPool_.Intern(ex.what())->data.c_str();
        info->className = ex.className().empty() ? std::string("RuntimeError") : ex.className();
        info->lineno = ex.lineno();
        info->colStart = ex.colStart();
        info->colLen = ex.colLen();
        info->extAttrs = ex.extAttrs();
        info->panic = ex.isPanic();
        info->payload = ex.value();
        info->stack = frames;
        E().thrownValue_ = Slot::Exception(info);
      } else if (E().thrownValue_.Type() == SlotException) {
        auto *passInfo = static_cast<ExceptionInfo *>(E().thrownValue_.GetPtr());
        if (passInfo != nullptr && passInfo->stack.frameCount == 0 && frames.frameCount != 0) {
          passInfo->stack = frames;
        }
      } else if (frames.frameCount != 0) {
        // Raw thrown value: the chain is recorded on the catching coroutine
        // (matched by value identity for traceback(e)); skip when no
        // coroutine frame drives this call.
        HeapFrame *owner = E().currentCoro_;
        if (owner != nullptr) {
          owner->rawExceptionValue = E().thrownValue_;
          owner->rawExceptionStack = frames;
          owner->rawExceptionStackValid = true;
        }
      }
      if (handler.catchPc != 0 && E().frameDepth_ > 0) {
        if (!handler.isFinally && handler.catchVarIndex != -1) {
          CurrentStack().EmplaceBack(E().thrownValue_);
        }
        E().frame_->pc = handler.catchPc;
        E().AnchorIP();
        return true;
      }
    }
    if (globalDict != nullptr || localDict != nullptr) {
      // exec writes assigned names back into the env dict (the exec
      // contract); eval's environment is read-only - the frame's names die
      // with the frame and nothing writes into the caller's dict.
      if (!isEval) {
        SyncNamesToDict(localDict ? localDict : globalDict);
      }
    } else {
      SyncNamesToGlobalVars(savedDepth);
    }
    return false;
  };

  // Step 6: Dispatch loop - run instructions until the eval frame returns
  // (E().frameDepth_ drops to savedDepth).  Exception routing stays within this
  // loop; if no handler is found, names are synced and the exception re-throws
  // to Run()'s handler for standard error output.
  //
  // The dispatch table is built once outside the loop (same layout as Run()).
#ifdef __GNUC__
#define INSTRUCTION(I) &&do_##I,
  static void *dispatch_table[] = {
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION
    &&do_End};

  while (E().frameDepth_ > savedDepth) {
    E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
    E().AnchorIP();
    uint64_t evalSafepointChecks = 0;
    while (E().ip_ < E().ipEnd_) {
      // Safepoint cadence (same shape as CallFunctionAndReturn's nested
      // loop): eval() executes arbitrary ALang on the calling thread - a
      // pool-exec member must be able to arrive at the GC barrier from
      // inside it, or the quorum stalls until the eval returns.
      if ((evalSafepointChecks++ & (kCoroSliceTimeCheckInterval - 1)) == 0) {
        MnEnterSafepointIfRequested();
      }
      try {
        ssize_t offset = E().ip_->offset;
        int instType = E().ip_->inst;
        ++E().ip_;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        goto *dispatch_table[instType];

#define INSTRUCTION(I)                                \
  do_##I : Inst##I(offset);                           \
  if (E().frameDepth_ <= savedDepth) goto eval_done;  \
  E().frame_ = &E().frameStack_[E().frameDepth_ - 1]; \
  E().AnchorIP();                                     \
  continue;
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION

      do_End:
        break;

      eval_done:
        break;
      } catch (Exception &ex) {
        if (routeEvalException(ex)) {
          continue;
        }
        throw;
      }
    }  // end while(E().ip_) GCC

    // Frame exhausted: capture last stack value, sync names, then pop
    if (E().frameDepth_ > savedDepth) {
      if (E().frame_->returnModuleToCaller && E().frame_->moduleObject != nullptr) {
        // An import/reload inside eval retires its module frame here. The
        // shared retire handler pushes the namespace to the caller's stack
        // (the eval fragment's import-binding store pops it next), re-homes
        // the body's globals into the namespace attrs, releases the
        // bookkeeping, and pops the frame - the generic capture below used
        // to eat the namespace, leaving the store on an empty stack.
        RetireModuleFrame();
        continue;
      }
      Slot frameResult;
      frameResult = Slot::Void();
      if (!E().frame_->slots.Empty()) {
        frameResult = std::move(E().frame_->slots.Back());
        E().frame_->slots.PopBack();
      }
      result = std::move(frameResult);
      if (globalDict != nullptr || localDict != nullptr) {
        // exec writes assigned names back into the env dict (the exec
        // contract); eval's environment is read-only - the frame's names
        // die with the frame and nothing writes into the caller's dict.
        if (!isEval) {
          SyncNamesToDict(localDict ? localDict : globalDict);
        }
      } else {
        SyncNamesToGlobalVars(savedDepth);
      }
      PopFrame();
    }
  }
#else  // !__GNUC__
  while (E().frameDepth_ > savedDepth) {
    E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
    E().AnchorIP();
    while (E().ip_ < E().ipEnd_) {
      try {
        ssize_t offset = E().ip_->offset;
        int instType = E().ip_->inst;
        ++E().ip_;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;

#include "vm/instruction_switch.inc"

        if (E().frameDepth_ <= savedDepth) {
          break;
        }
        E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
        E().AnchorIP();
      } catch (Exception &ex) {
        if (routeEvalException(ex)) {
          continue;
        }
        throw;
      }
    }  // end while(E().ip_) generic

    // Frame exhausted: capture last stack value, sync names, then pop
    if (E().frameDepth_ > savedDepth) {
      if (E().frame_->returnModuleToCaller && E().frame_->moduleObject != nullptr) {
        // Same module-return mirror as the GCC loop above: the import's or
        // reload's namespace must reach the eval stack, not the result slot.
        RetireModuleFrame();
        continue;
      }
      Slot frameResult;
      frameResult = Slot::Void();
      if (!E().frame_->slots.Empty()) {
        frameResult = std::move(E().frame_->slots.Back());
        E().frame_->slots.PopBack();
      }
      result = std::move(frameResult);
      if (globalDict != nullptr || localDict != nullptr) {
        // exec writes assigned names back into the env dict (the exec
        // contract); eval's environment is read-only - the frame's names
        // die with the frame and nothing writes into the caller's dict.
        if (!isEval) {
          SyncNamesToDict(localDict ? localDict : globalDict);
        }
      } else {
        SyncNamesToGlobalVars(savedDepth);
      }
      PopFrame();
    }
  }
#endif  // __GNUC__

  // Restore caller frame
  if (E().frameDepth_ > 0) {
    E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
  }
  E().AnchorIP();

  LOG_D << "EvalOrExec: result = " << ToString(result);
  return result;
}

Slot VM::EvalString(const char *codeStr) { return EvalOrExec(codeStr, nullptr, nullptr, true); }

void VM::ExecString(const char *codeStr, Object *globalDict, Object *localDict) {
  EvalOrExec(codeStr, globalDict, localDict, false);
}
// Find class code index by class name
size_t VM::FindClassCodeIndex(const std::string &className) {
  // Search backwards - most recently compiled class with this name is likely the correct one
  // This handles classes defined inside functions where there could be duplicate names
  for (size_t i = codes_.size(); i > 0; --i) {
    if (codes_[i - 1].type == CodeClass && codes_[i - 1].name == className) {
      return i - 1;
    }
  }
  return 0;  // Return 0 if not found (invalid class name)
}

// Scoped class lookup for explicit parent calls: the compiler prefixes the
// defining module on the target class so a same-named subclass in another
// module cannot steal the call by load order. The module's code range spans
// its registry base up to the next registered module's base; entries an
// eval/exec append slipped between module loads are inert here (only
// CodeClass entries match) and the caller falls back to the bare-name scan
// when this returns 0.
size_t VM::FindClassInModuleRange(const std::string &moduleName, const std::string &className) {
  const auto it = moduleRegistry_.find(moduleName);
  if (it == moduleRegistry_.end()) {
    return 0;
  }
  const size_t base = it->second;
  if (base >= codes_.size()) {
    return 0;
  }
  size_t end = codes_.size();
  for (const auto &kv : moduleRegistry_) {
    if (kv.second > base && kv.second < end) {
      end = kv.second;
    }
  }
  for (size_t i = end; i > base; --i) {
    if (codes_[i - 1].type == CodeClass && codes_[i - 1].name == className) {
      return i - 1;
    }
  }
  return 0;
}

// Resolve a class name to its GC class-counter id (false when the name is not
// a defined class). Cold path: the AL_GC_WATCH emitter (first round only) and
// the gc module's per-class liveCount. FindClassCodeIndex's 0-on-not-found
// convention is re-verified against the code entry.
bool VM::ResolveClassCounterId(const std::string &className, uint32_t &outId) {
  const size_t idx = FindClassCodeIndex(className);
  if (idx >= codes_.size() || codes_[idx].type != CodeClass || codes_[idx].name != className) {
    return false;
  }
  outId = codes_[idx].classCounterId_;
  return true;
}
Slot VM::ApplyModuleInitializerOverride(const std::string &name, Slot slot) {
  if (E().frame_->moduleObject == nullptr) {
    return slot;
  }
  auto *overrides = E().frame_->initializerOverrides.get();
  if (overrides == nullptr) {
    return slot;
  }
  auto iter = overrides->find(name);
  if (iter == overrides->end()) {
    return slot;
  }
  auto *used = E().frame_->usedInitializerOverrides.get();
  if (used != nullptr && used->find(name) != used->end()) {
    return slot;
  }
  E().frame_->UsedInitializerOverrides().insert(name);
  return iter->second;
}

bool VM::ModuleAttrLocksEngaged() const {
  // Parallel executors always contend for the module attrs; in single-worker
  // mode the "one thread" assumption no longer holds once a pool exec has
  // joined (module-API host threads run ALang concurrently with the main
  // drive loop), so the lock engages for the whole lifetime of any pool
  // membership. Pure single-worker runs keep the lock-free fast path.
  return mnParallel_ || (sched_ != nullptr && sched_->poolMembers_.load(std::memory_order_relaxed) > 0);
}

std::unique_lock<std::mutex> VM::LockGlobalVars() {
  std::unique_lock<std::mutex> lock(globalVarsMutex_, std::defer_lock);
  if (ModuleAttrLocksEngaged()) {
    lock.lock();
  }
  return lock;
}

// Per-thread shallow clone of a shared module api struct. The public table
// is a set of function pointers; the per-call mutable context fields
// (receiver/heapFrame/resumeContext) live in the VM-private ModuleApiState
// behind it. The clone shares the pointers with the original so module
// behavior is unchanged, while each worker mutates its own per-call fields.
// Clones are intentionally never freed: module cleanup callbacks may outlive
// the creating thread, and a freed clone would dangle; the bounded
// (thread x module) count is reclaimed by the OS at exit.
LangModuleApi *VM::CloneApiForThread(LangModuleApi *orig) {
  if (!mnParallel_ || orig == nullptr) {
    return orig;
  }
  struct CloneMap {
    std::unordered_map<LangModuleApi *, LangModuleApi *> map;
    std::mutex mu;
  };
  static thread_local CloneMap clones;
  {
    std::lock_guard<std::mutex> lock(clones.mu);
    auto it = clones.map.find(orig);
    if (it != clones.map.end()) {
      return it->second;
    }
  }
  auto *copy = new ModuleApiState(*ModuleApiState::From(orig));
#if defined(AL_LSAN_ANNOTATE)
  // The clone is intentionally retained for the whole process lifetime (see
  // the ownership note above): module cleanup callbacks may outlive the
  // creating thread, so there is no safe release point. Mark it ignored for
  // LeakSanitizer - this is an intentional retention, not a leak.
  __lsan_ignore_object(copy);
#endif
  std::lock_guard<std::mutex> lock(clones.mu);
  auto res = clones.map.emplace(orig, copy->Public());
  return res.first->second;
}

// Pull the authoritative module-global values (namespace attrs, updated by
// every worker's InstStoreGlobal under globalVarsMutex_) into the observer's
// module-root frame, so module-frame code observes cross-coroutine writes.
// Parallel runtime only; called at main coroutine slice starts and after
// waits. Only mainCoro runs module code, so only it is refreshed.
// liveInExecutor selects where the live frames are: callers in the middle of
// a slice have them in this executor's frameStack_ (the frame's own state is
// RUNNING then); slice-start callers run BEFORE the stack swap - the frames
// are still parked in hf->stack even though the slice claim already flipped
// the state to RUNNING, so they must not consult the state here.

bool VM::StartGraph(const Code &code) {  // If call a graph.
  if (code.type == CodeGraph) {
#ifdef SKIP_RUN_TENSOR
    throw RuntimeError(
      "tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on): " + code.name,
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
#else
    LOG_D << "Call ALGraph: " << code.name;
    if (graphExecutor().HasGraph()) {
      if (singleFunctionMode_) {
        // Embed-host re-entry (module-API compile-once, run-many): the
        // previous build's parameter nodes point at the previous call's
        // argument storage - scalar Slots were never tensors at all, and
        // host tensor buffers are dead after the call returns. Replaying
        // that build (RunGraph on the old node array) dereferences them on
        // the kernel threads. Each entry must therefore build a fresh
        // graph: drop the executor wholesale (the destructor frees the
        // kernels and the DA context arena, so per-call rebuilds do not
        // accumulate) and fall through to a new BeginGraph - the rebuilt
        // graph follows the exact first-entry flow (FinishGraph build +
        // optimize + kernel bind).
        graphExecutor_.reset();
        graphExecutor().BeginGraph(code.name);
        return false;
      }
      if (!EnableDummyRun()) {
        graphExecutor().RunGraph();
      }
      return true;
    } else {
      graphExecutor().BeginGraph(code.name);
    }
#endif
  }
  return false;
}

void VM::FinishGraph(const Frame &frame) {
  if (frame.type != CodeGraph) {
    return;
  }
#ifdef SKIP_RUN_TENSOR
  throw RuntimeError("tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on)",
                     GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
#else
  if (graphExecutor().HasGraph()) {
    graphExecutor().EndGraph();

    graphExecutor().DumpGraph();
    graphExecutor().OptGraph();
    if (!EnableDummyRun()) {
      graphExecutor().BuildKernels();
      graphExecutor().RecordTensorRefCount();
    }
    graphExecutor().DumpGraph();
  } else {
    throw RuntimeError("no graph building", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
#endif
}

void VM::AddGraphParameter(const Code &code, const Slot &arg) {
  // If call a graph.
  if (code.type == CodeGraph) {
#ifdef SKIP_RUN_TENSOR
    (void)arg;
    throw RuntimeError("tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on)",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
#else
    LOG_D << "Add parameter " << ToString(arg);
    graphExecutor().AddParameter((tensor::ALTensor *)arg.GetPtr());
#endif
  }
}

}  // namespace vm
}  // namespace lang
