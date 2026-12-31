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

// The coroutine slice interpreter: RunCoroSlice with its dispatch
// loop, the crash-forensics slice snapshot and the JIT back-edge
// yield check, extracted verbatim from vm.cc.

#include "vm/vm.h"
#include <cstdio>
#include <cstdlib>
namespace lang {
namespace vm {
static bool depthTraceOn() {
  static const bool on = std::getenv("AL_DEPTH_TRACE") != nullptr;
  return on;
}
}  // namespace vm
}  // namespace lang
#include "common/logger.h"
#include "vm/crash_dump.h"
#include "jit/ir.h"
#include "jit/trace_recorder.h"
#include "jit/trace_compiler_arch.h"
#include "jit/jit_runtime.h"
#include "jit/jit_stats.h"
#include "vm/core/coro/coro_internal.h"

#include <vector>

namespace lang {
namespace vm {

// Coroutine completion shape shared by the dispatch-loop exit checks and the
// slice-end DONE path: the stack is exhausted either plainly (depth 0) or
// down to a coroutine root shell - a CodeModule frame with instsCount=0 by
// design that carries the spawn result. Dispatching the shell is the
// zero-instruction redispatch loop (and busts the frame-code invariant,
// which requires instsCount to equal the code entry's real instruction
// count), so every completion judgment must treat the shell as exhausted.
bool CoroutineStackExhausted(const VMExec &e) {
  if (e.frameDepth_ == 0) {
    return true;
  }
  if (e.frameDepth_ != 1) {
    return false;
  }
  const Frame &only = e.frameStack_[0];
  return only.type == CodeModule && only.instsCount == 0;
}

// Crash forensics: the executing thread's active coroutine slice snapshot.
// Refreshed by RunCoroSlice at every claim; read by EmitVmFrameCrashTrace
// from the SEGV/abort handler on the faulting thread (plain TLS, coherent).
// Pointers into the StableVector code pool stay valid while the VM lives.
struct VmFrameTrace {
  uint64_t coroId{0};
  const void *hf{nullptr};
  uint64_t state{0};
  uint64_t stackDepth{0};
  uint64_t stackSize{0};
  uint64_t codeType{0};
  uint64_t codeIndex{0};
  uint64_t pc{0};
  const char *fnName{nullptr};
  const char *srcFile{nullptr};
};
static VmFrameTrace &VmFrameTraceTls() {
  static thread_local VmFrameTrace t;
  return t;
}

void EmitVmFrameCrashTrace() {
  auto &t = VmFrameTraceTls();
  if (t.coroId == 0) {
    lang::vm::CrashEmitStr("[CRASH] vm frame: (none - thread has not run a coroutine slice)\n");
    return;
  }
  char buf[512];
  std::snprintf(buf, sizeof(buf),
                "[CRASH] vm frame: coro=%llu hf=%p state=%llu fn=%s (code type=%llu idx=%llu pc=%llu) "
                "stack=%llu/%llu src=%s\n",
                (unsigned long long)t.coroId, t.hf, (unsigned long long)t.state,
                t.fnName != nullptr ? t.fnName : "(unknown)", (unsigned long long)t.codeType,
                (unsigned long long)t.codeIndex, (unsigned long long)t.pc, (unsigned long long)t.stackDepth,
                (unsigned long long)t.stackSize, t.srcFile != nullptr ? t.srcFile : "?");
  lang::vm::CrashEmitStr(buf);
}

void VM::BustConcatLength(const Slot &lhs, const Slot &rhs, size_t lhsBytes, size_t rhsBytes) {
  std::fprintf(stderr, "[CONCAT-BUST] impossible operand length: lhsBytes=%zu rhsBytes=%zu\n", lhsBytes, rhsBytes);
  const Slot *ops[2] = {&lhs, &rhs};
  const char *names[2] = {"lhs", "rhs"};
  for (int i = 0; i < 2; ++i) {
    GcString *gs = ops[i]->GetString();
    if (gs == nullptr) {
      std::fprintf(stderr, "[CONCAT-BUST] %s: no GcString pointer\n", names[i]);
      continue;
    }
    // The pointer may be freed and reused - these are forensic reads of
    // possibly-stale bytes, printed verbatim and never dereferenced deeper.
    const GcHeader *h = &gs->header;
    std::fprintf(stderr, "[CONCAT-BUST] %s gs=%p header{refcount=%d type=%d marked=%d sweepGrace=%u prev=%p next=%p}\n",
                 names[i], reinterpret_cast<void *>(gs), h->refcount.load(std::memory_order_relaxed), (int)h->type,
                 (int)h->marked.load(std::memory_order_relaxed), h->sweepGrace.load(std::memory_order_relaxed),
                 reinterpret_cast<void *>(h->prev), reinterpret_cast<void *>(h->next));
    memdbg::EmitVictimRefHistory(reinterpret_cast<uint64_t>(gs));
  }
  std::fprintf(stderr, "[CONCAT-BUST] aborting for crash forensics (frame chain above names the site)\n");
  std::fflush(stderr);
  abort();
}

void VM::CancelDetachParkedState(HeapFrame *hf) {
  ChannelDetachParked(hf);
  // A select parked when the cancel arrived still carries its poll-timer
  // state: without teardown the timer keeps firing at the (never-resumed)
  // coroutine and the state leaks; worse, a catch-and-retry channelSelect
  // would misread the stale state as a resume (see the resumed path's
  // deadline reuse).
  ChannelSelectTeardown(hf);
  // A wg.wait(timeout) timer armed by the cancelled coroutine is disposed
  // the same way: the frame never resumes the wait, so the pending timer
  // must not fire at it afterwards.
  WgWaitTeardown(hf);
  // A worker-context waitAny park timer is disposed the same way.
  WaitAnyParkTeardown(hf);
  // The parked native call will never re-dispatch: consume its context
  // entry now (it must not reach a later native call as a bogus
  // resumeContext - that type-confused the module's context struct). Parks
  // registered with an abandon hook release immediately; others defer to
  // the shutdown drain.
  ConsumeAbandonedNativePark(hf);
  MutexDetachParked(hf);
  WgDetachParked(hf);
  // A stdin park registered by the cancelled frame must leave the
  // blocked-reader registry now (catch-and-continue or fault - in both
  // shapes the entry would otherwise dangle or steal a wake once the frame
  // is reclaimed). Same for the stdout park state (blocked writer entry and
  // the write lock the frame may hold), and for a result-wait registration
  // on another coroutine.
  EraseStdinBlockedCoro(hf);
  StdoutTeardown(hf);
  DetachResultWait(hf);
}

int VM::RunCoroSlice(HeapFrame *hf, int maxInsts) {
  // Skip I/O-blocked coroutines - they must wait for event loop resume
  if (hf->state == CORO_WAITING) {
    return 0;
  }
  // Deferred method-finalize drain: mutator-side safe point, outside any
  // barrier window (a round parks every mutator, so no slice reaches here
  // while one runs). Finalizer methods execute via the nested call driver
  // on this thread's own executor; entries queued by foreign threads are
  // drained under the finalize mutex.
  if (GcCollector::instance().HasPendingFinalizes()) {
    GcCollector::instance().DrainPendingFinalizes();
  }
  // Single ownership boundary (parallel runtime): claim the coroutine by
  // flipping it to RUNNING before its stack is swapped out of the frame.
  // Every runner - worker pop, assist loop, readyQueue_ pump, generator
  // drive - reaches the stack only through this claim, so a frame that is
  // mid-slice on another thread, parked again, or already finished fails
  // the CAS here and is skipped instead of double-run (a second runner
  // would see an empty hf->stack against a live stackDepth and corrupt both
  // stacks). A same-thread nested slice of the already-running coroutine
  // (JIT method re-entry) keeps its ownership via the currentCoro_ identity.
  // Same-thread nested re-entry (JIT method calls): the frame's stack is
  // already swapped into THIS thread's frameStack_. Detected by sliceActive
  // (set at the last claim on this thread, cleared at the swap-back) +
  // currentCoro_ == hf + RUNNING + the owner token matching THIS thread. The
  // restoring currentCoro_ at slice end made the bare currentCoro_ check match a
  // stale value  --  a frame owned by ANOTHER thread  --  bypassing the claim
  // CAS and double-running; sliceActive alone is hf-global and reads true
  // while the real owner is mid-slice, so the owner token is what proves the
  // re-entry is ours.
  bool sameThreadReentry = false;
  static thread_local int kSliceOwnerToken;
  if (E().currentCoro_ == hf && hf->sliceActive.load(std::memory_order_acquire) &&
      hf->sliceOwner.load(std::memory_order_acquire) == static_cast<void *>(&kSliceOwnerToken) &&
      hf->state == CORO_RUNNING) {
    sameThreadReentry = true;
  }
  // First-dispatch marker, captured before anything can flip the flag: the
  // cancel-before-first-dispatch deferral below keys on it (scheduling ids
  // are assigned at creation, so logCoroId no longer identifies a
  // never-dispatched frame, and a force-woken park re-enters as READY).
  const bool firstDispatch = !hf->dispatchedOnce;
  hf->dispatchedOnce = true;
  if (mnParallel_ && !sameThreadReentry) {
    if (!hf->TryTransition(CORO_READY, CORO_RUNNING) && !hf->TryTransition(CORO_SUSPENDED, CORO_RUNNING)) {
      LOG_V << "RunCoroSlice: claim lost hf=" << (void *)hf << " id=" << hf->logCoroId
            << " state=" << hf->state.load(std::memory_order_relaxed);
      return 0;
    }
  }
  // Crash forensics snapshot: the SEGV/abort handler reads this thread's TLS
  // record to name the coroutine slice that was executing at the fault
  // (coro id, active frame's function/pc). Stale-but-diagnostic by design
  // (same contract as the event loop's gDispatchingTimer*); the coro id
  // disambiguates a reused frame. Plain stores, refreshed per claim.
  {
    auto &t = VmFrameTraceTls();
    t.coroId = hf->logCoroId;
    t.hf = hf;
    t.state = static_cast<uint64_t>(hf->state.load(std::memory_order_relaxed));
    t.stackDepth = hf->stackDepth;
    t.stackSize = hf->stack.size();
    if (!hf->stack.empty()) {
      const Frame &f = hf->stack[hf->stackDepth > 0 ? hf->stackDepth - 1 : hf->stack.size() - 1];
      t.codeType = static_cast<uint64_t>(f.type);
      t.codeIndex = f.code;
      t.pc = f.pc;
      if (f.code < codes_.size()) {
        t.fnName = codes_[f.code].name.c_str();
        t.srcFile = codes_[f.code].sourceFile.c_str();
      }
    }
  }
  // Double-run guard: a second runner entering this coroutine while the
  // first runner holds the stack sees an empty hf->stack against a nonzero
  // stackDepth. That is a scheduler ownership bug (crashes at dispatch when
  // indexing frameStack_), never a recoverable state - fail loudly instead.
  if (hf->stackDepth > 0 && hf->stack.size() < static_cast<size_t>(hf->stackDepth)) {
    LOG_F << "RunCoroSlice: double-run detected hf=" << (void *)hf << " id=" << hf->logCoroId << " state=" << hf->state
          << " stack=" << hf->stack.size() << " depth=" << hf->stackDepth
          << " lastRunner=" << hf->lastRunner.load(std::memory_order_relaxed) << " schedOwned=" << (int)hf->schedOwned
          << " entryThreadPar=" << (int)mnParallel_ << " tid=" << std::this_thread::get_id()
          << " currCoro=" << (void *)E().currentCoro_;
  }
  // Reset yield flag from previous slice (may have been set by CoroBlock).
  // Save the caller's value: this slice may nest further coroutine runs that
  // set the flag for THEIR slices, and those must not leak into our caller.
  const bool savedYieldRequested = E().coroYieldRequested_;
  E().coroYieldRequested_ = false;
  // Arm the slice wall-clock budget (see kCoroSliceTimeBudgetMs). Nested slices
  // (JIT method calls re-entering RunCoroSlice) save/restore so the inner
  // slice gets a fresh budget and the outer slice keeps its own on return.
  const auto savedSliceDeadline = E().sliceDeadline_;
  const bool savedDeadlineBlown = E().coroDeadlineBlown_;
  const bool savedDeadlineHit = E().sliceDeadlineHit_;
  E().sliceDeadline_ =
    std::chrono::steady_clock::now() + std::chrono::milliseconds(coroSliceBudgetMs_.load(std::memory_order_relaxed));
  E().sliceDeadlineHit_ = false;
  if (savedDeadlineBlown) {
    // A nested native callback overstayed the previous slice's deadline:
    // yield this coroutine immediately (0-inst slice) so sibling coroutines
    // get a turn before the next callback batch runs. Nothing has been
    // dispatched, so the VM state is still the caller's - return before the
    // per-slice state swap below.
    E().coroDeadlineBlown_ = false;
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] blown-0inst hf=%p id=%llu state=%d\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)hf->state);
    }
    hf->ForceState(CORO_SUSPENDED);
    return 0;
  }
  // SysMon observation: arm the slice-start timestamp (steady-clock us). The
  // sysmon poll preempts (targeted SIGURG) when this slice stays live past
  // AL_CO_PREEMPT_MS and retakes the owner's local queue when the dispatch
  // tick freezes (long native call). The guard restores the
  // enclosing slice's timestamp on every exit path, so nested slices
  // (assist pumps inside native calls) neither hide the outer slice's age
  // nor leak their own end-time into it.
  struct SliceStartGuard {
    VMExec &e;
    int64_t saved;
    explicit SliceStartGuard(VMExec &exec) : e(exec) {
      saved = e.sliceStartUs_.load(std::memory_order_relaxed);
      e.sliceStartUs_.store(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count(),
        std::memory_order_release);
    }
    ~SliceStartGuard() { e.sliceStartUs_.store(saved, std::memory_order_release); }
    SliceStartGuard(const SliceStartGuard &) = delete;
    SliceStartGuard &operator=(const SliceStartGuard &) = delete;
  } sliceStartGuard{E()};
  // Running-coroutine census for the all-asleep deadlock check: every
  // actively-dispatched slice counts (nested slices too - conservative).
  struct RunningCoroGuard {
    VM *vm;
    explicit RunningCoroGuard(VM *v) : vm(v) {
      int now = vm->mnRunningCoros_.fetch_add(1, std::memory_order_acq_rel) + 1;
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] running-coro ++ -> %d\n", now);
      }
    }
    ~RunningCoroGuard() {
      int now = vm->mnRunningCoros_.fetch_sub(1, std::memory_order_acq_rel) - 1;
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] running-coro -- -> %d\n", now);
      }
    }
    RunningCoroGuard(const RunningCoroGuard &) = delete;
    RunningCoroGuard &operator=(const RunningCoroGuard &) = delete;
  } runningCoroGuard{this};
  // Instruction budget counter. Volatile: the fast-transport landing resumes
  // this function's frame via longjmp, and a non-volatile local changed since
  // the setjmp has an indeterminate value afterwards (C standard 7.13.2.1).
  volatile int instCount = 0;
  bool exceptionHit = false;
  // Wall-clock run budget hit (armed + expired at a cadence checkpoint);
  // delivered inside the conversion-catch region below. runBudgetDelivered
  // makes the soft budget a once-per-run delivery. runBudgetKind names the
  // exhausted budget ("time" or "heap").
  bool runBudgetHit = false;
  bool runBudgetDelivered = false;
  const char *runBudgetKind = "time";
  // Set when a faulted spawned child delivered its fault to the native
  // completion callback (onComplete): the post-restore rethrow must then be
  // suppressed - the observer already handled it (e.g. HTTP 500).
  bool faultContained = false;
  std::string caughtFilename;
  // c.cancel() delivery: captured once per slice; the injection happens
  // inside the instruction-dispatch try (so the coroutine's handler search
  // routes it) via a predicted-false local check. Volatile for the same
  // longjmp reason as instCount: the fast landing re-enters the dispatch
  // and must not re-observe the pre-injection register image.
  volatile bool cancelInjectPending = hf->cancelRequested.exchange(false, std::memory_order_acq_rel);
  // Delivery-defer budget: zero delivers at this slice's first instruction
  // (the pre-defer contract); one hands delivery to the coroutine's next
  // bare `yield` instead. Set after the parked handlers restore below: the
  // resume pc of a frame parked OUTSIDE every try region (stress preemption
  // parks mid-iteration) would fault a body that clearly catches its yields,
  // so that shape defers to the yield - the body's own cancellation point,
  // where its catch applies. A frame parked INSIDE a try (handlers active at
  // park time) keeps the immediate delivery: the injection is catchable
  // right there, and a body that never yields again must still observe the
  // cancel at its next dispatch. Volatile for the same longjmp reason.
  volatile int cancelDeferSlicesLeft = 0;
  // A cancel that landed before the FIRST dispatch must not fire at
  // instruction zero: the body's try frames are not installed yet, so the
  // handler search cannot see the coroutine's catch and the cancellation
  // faults a body that clearly catches. Defer the injection until the first
  // handler is live; while deferring the flag stays set in the frame so a
  // park (which re-checks it and force-wakes) or a post-slice completion
  // (result discard) still honors the cancel() contract. The marker is
  // logCoroId==0, read before this slice assigns it below. Volatile like
  // the pending flag: the fast landing re-enters the dispatch loop.
  const bool cancelDeferToFirstHandler = firstDispatch;
  volatile bool cancelInjectWaiting = false;
  if (cancelInjectPending && cancelDeferToFirstHandler) {
    // Hand delivery over to the window marker: the pending path must not
    // fire at instruction zero, and the frame flag stays set so a park
    // (which re-checks it and force-wakes) or a post-slice completion
    // (result discard) still honors the cancel() contract. The window is
    // this cancel's one deferral: a body that installs no try during the
    // whole first slice gets the injection at the next slice's first
    // instruction, so delivery never exceeds two dispatch points.
    cancelInjectPending = false;
    cancelInjectWaiting = true;
    hf->cancelDeferred.store(true, std::memory_order_release);
    hf->cancelRequested.store(true, std::memory_order_release);
  }
  hf->yieldParked = false;  // dispatched again - no longer parked at its yield

  // Track current coroutine for native module CoroBlock support. Save the
  // caller's coro: the slice-save path below restores it. Leaving null here
  // wedged every nested-slice caller - the parallel assist loop reads
  // E().currentCoro_ as the observer (MnWaitForResult's self) and a null
  // made it return without parking, spinning the assist loop forever.
  HeapFrame *savedSliceCoro = E().currentCoro_;
  E().currentCoro_ = hf;
  E().syncedVarWrites_.clear();
  // Assign a stable monotonic id on first slice (GC may reuse a freed
  // coroutine's address for a later coroutine, so the pointer is ambiguous
  // in logs; the sequence number is not).
  if (hf->logCoroId == 0) {
    hf->logCoroId = coroLogIdSeq_.fetch_add(1, std::memory_order_relaxed) + 1;
  }
  ::lang::log::SetCoroutineId(hf->logCoroId);
  LOG_V << "RunCoroSlice: hf=" << (void *)hf << " running (state=" << CoroStateStr(hf->state)
        << " maxInsts=" << maxInsts << ")";

  // Save main VM state
  std::vector<Frame> savedStack;
  savedStack.swap(E().frameStack_);
  size_t savedDepth = E().frameDepth_;
  bool savedModuleReturned = E().moduleReturnedFlag_;
  E().moduleReturnedFlag_ = false;
  Upvalue *savedOpenUpvalues = E().openUpvalues_;
  std::vector<ExceptionHandler> savedExceptionHandlers = std::move(E().exceptionHandlers_);
  Slot savedThrownValue = std::move(E().thrownValue_);
  Uint64FlatMap<std::tuple<ssize_t, ssize_t, bool>> savedInlineCache = std::move(E().inlineCache_);
  Uint64FlatMap<std::tuple<ssize_t, ssize_t, bool>> savedStoreCache = std::move(E().storeCache_);

  // Store saved stack in VM member so GC can trace it during coroutine execution
  E().coroSavedStack_ = &savedStack;

  // Clear inline caches - they use absolute E().frameStack_ indices that are invalid after swap
  E().inlineCache_.Clear();
  E().storeCache_.Clear();
  // Restore exception handlers from previous slice (persisted in HeapFrame)
  E().exceptionHandlers_ = std::move(hf->exceptionHandlers);
  if (cancelInjectPending) {
    // The wake marker forces the immediate delivery (an interrupted
    // primitive park must not run its post-park continuation); otherwise
    // the parked handlers decide: no active try region at park time means
    // the first-instruction throw would be uncatchable, so defer to the
    // yield point.
    if (hf->cancelWakePending) {
      hf->cancelWakePending = false;
    } else if (E().exceptionHandlers_.empty() && !hf->cancelDeferred.load(std::memory_order_acquire) &&
               hf->parkedChannel == nullptr) {
      // One deferral per cancel request: a frame that already spent it (the
      // flag below) delivers at this slice's first instruction instead. The
      // deferral used to be re-armed at every such slice start, so a body
      // with no try region at all never reached a delivery.
      //
      // A frame that still names the channel it parked on was woken by a
      // hand-off and has not re-dispatched its receive yet: the next
      // instruction is the receive's continuation, which takes the delivered
      // value, and the cancel then discards the completed result - the value
      // would be lost. It delivers immediately, so the parked-state detach
      // ahead of the injection returns the value to the channel.
      cancelDeferSlicesLeft = 1;
    }
  }
  E().thrownValue_ = std::move(hf->thrownValue);
  hf->thrownValue = Slot();

  // Resolve the module-var sync partner: main's live module frame. Normally
  // main is blocked mid-slice on .result/.done and its frames were just
  // swapped out into savedStack. But when main itself is parked
  // (WAITING/SUSPENDED in mainCoro_), its live frames live in
  // mainCoro_->stack and E().frameStack_ only holds zero-init shell frames -
  // syncing against anything else leaves every coroutine on its
  // creation-time snapshot, so extern writes never reach main or sibling
  // coroutines (parked-regime isolation bug violation).
  // Parallel runtime: the partner copy is DISABLED. Two workers would race
  // on the partner's vars vector; cross-coroutine visibility of module
  // globals flows through the module namespace attrs instead (LoadGlobal
  // reads attrs, stores sync to attrs under globalVarsMutex_).
  Frame *syncPartner = nullptr;
  if (!mnParallel_ && hf != mainCoro_) {  // main IS the sync authority; never sync with itself
    if (!savedStack.empty() && savedStack[0].type == CodeModule) {
      syncPartner = &savedStack[0];
    } else {
      // Atomic load once: member access cannot go through the atomic
      // wrapper, and the null-check-then-deref must observe one value.
      HeapFrame *mainCoro = mainCoro_.load(std::memory_order_acquire);
      if (mainCoro != nullptr && mainCoro->state != CORO_RUNNING && !mainCoro->stack.empty() &&
          mainCoro->stack[0].type == CodeModule) {
        syncPartner = &mainCoro->stack[0];
      }
    }
  }
  // NOTE: module globals shared with coroutines through upvalue cells point
  // directly at the main module frame var storage, so no attrs round-trip is
  // needed here; the legacy partner copy stays for the parked-regime path.
  // Parallel runtime: refresh the coroutine's module-root frame from the
  // namespace attrs so module-frame reads observe worker stores.
  if (mnParallel_) {
    // The frames are still parked in hf->stack here (the swap into the
    // executor happens below) - the slice claim above already flipped the
    // state to RUNNING, so the refresh must not infer the frame location
    // from the state.
    SyncModuleRootFromAttrs(hf, "slice-start", false);
  }
  if (syncPartner != nullptr && hf->stackDepth > 0 && hf->stack.size() > 0 && hf->stack[0].type == CodeModule) {
    auto &coroVars = hf->stack[0].vars;
    auto &mainVars = syncPartner->vars;
    size_t copySize = std::min(coroVars.size(), mainVars.size());
    for (size_t i = 0; i < copySize; ++i) {
      if (mainVars[i].Type() != SlotInvalid && mainVars[i].Type() != SlotEnd) {
        coroVars[i] = mainVars[i];
      }
    }
  }

  const bool frameTraceOn = FrameRecEnabled();

  // Restore coroutine stack
  E().frameStack_.swap(hf->stack);
  E().frameDepth_ = hf->stackDepth;
  if (depthTraceOn()) {
    // A frame ABOVE the restored depth with live slots means the swap
    // skipped a frame that still owns references - the establishment's
    // reuse-Clear would then release a live caller's operands.
    for (size_t di = E().frameDepth_; di < E().frameStack_.size(); ++di) {
      if (!E().frameStack_[di].slots.Empty() || !E().frameStack_[di].vars.empty()) {
        std::fprintf(stderr, "[DEPTH] resume coro=%llu depth=%zu stale frame at [%zu] slots=%zu vars=%zu hf=%p\n",
                     (unsigned long long)hf->logCoroId, E().frameDepth_, di, E().frameStack_[di].slots.Size(),
                     E().frameStack_[di].vars.size(), (void *)hf);
      }
    }
  }
  if (!E().FrameDepthSane()) {
    BustFrameConfusion("slice-entry");
  }
  if (memdbg::MemDebugOn() && E().frameDepth_ > 0 &&
      (E().frameStack_[E().frameDepth_ - 1].pc != hf->suspendPc ||
       E().frameStack_[E().frameDepth_ - 1].code != hf->suspendCode)) {
    BustFrameConfusion("resume-pc", hf->suspendPc, E().frameStack_[E().frameDepth_ - 1].pc, hf->suspendCode,
                       E().frameStack_[E().frameDepth_ - 1].code);
  }
  if (frameTraceOn) {
    auto &trec = E().frameRec_[E().frameRecIdx_ & (VMExec::kFrameRecSize - 1)];
    trec.coroId = static_cast<uint32_t>(hf->logCoroId);
    trec.pc = static_cast<uint32_t>(E().frameStack_[E().frameDepth_ - 1].pc);
    trec.slotsDepth = static_cast<uint32_t>(E().frameStack_[E().frameDepth_ - 1].slots.Size());
    trec.frameDepth = static_cast<uint32_t>(E().frameDepth_);
    trec.inst = 0xFFFFFFF1u;  // slice resume boundary
    trec.code = static_cast<uint32_t>(E().frameStack_[E().frameDepth_ - 1].code);
    trec.worker = static_cast<uint32_t>(E().schedWorkerId_);
    ++E().frameRecIdx_;
  }
  E().openUpvalues_ = hf->openUpvalues;
  // The field is only meaningful while parked: once the chain moves back to
  // the exec, pop-time closes mutate E().openUpvalues_ and would leave this
  // stale copy pointing at closed-and-reaped upvalues (the mark walk reads
  // it for reachable frames - heap-use-after-free). The chain is re-parked
  // freshly at the next slice end.
  hf->openUpvalues = nullptr;
  hf->sliceActive.store(true, std::memory_order_release);
  hf->sliceOwner.store(static_cast<void *>(&kSliceOwnerToken), std::memory_order_release);

  // If resuming from I/O-waiting, coroNativeContext contains the saved context.
  // Native function dispatch (InstDoCall/InstCallMethod) will set resume_context
  // from hf->coroNativeContext.load(std::memory_order_relaxed) when re-dispatching the yielded instruction.

  hf->ForceState(CORO_RUNNING);
  // A dispatched slice is real progress for the sysmon quiescent-pump check,
  // on ANY runner: the parallel wait pump parks the coordinator with only the
  // 25ms kick timer cycling while the waited targets run on workers - those
  // worker slices are the only progress marker in that window, and without
  // this reset the streak falsely reads "nothing able to make progress" and
  // aborts a healthy rendezvous after 30s.
  if (sysmonActive_) {
    sysmon_.NoteProgress();
  }
  // If coroNativeContext is set (from CoroUnblock), mark that we're resuming
  // a yielded native instruction so resume_context is properly set
  if (hf->coroNativeContext.load(std::memory_order_relaxed) != nullptr) {
    hf->coroResumingNative = true;
  }
  if (std::getenv("AL_INTR_TRACE") != nullptr) {
    std::fprintf(stderr, "[INTR-TRACE] resume coroId=%llu pc=%lld stack=%zu resumingNative=%d\n",
                 static_cast<unsigned long long>(hf->logCoroId), static_cast<long long>(hf->retryPc), hf->stack.size(),
                 hf->coroResumingNative ? 1 : 0);
  }

#ifdef __GNUC__
#define INSTRUCTION(I) &&do_##I,
  static void *dispatch_table[] = {
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION
    &&do_End};
#endif

  // Per-slice executor pin: E() costs a TLS indirection on every access; the
  // executor identity is fixed for the whole slice (BindExec runs only at
  // worker startup/teardown and pool-thread call entry, never mid-dispatch),
  // so the dispatch loop reads through this cached pointer instead.
  VMExec *const e = &E();

  // ==== Fast exception transport region ====
  // Arms this dispatch as the fast-throw landing: TrThrow sites inside the
  // dispatch's closed frame list stage the exception in
  // E().transportedException_ and longjmp back to the setjmp below instead of
  // running the Itanium unwind machine. The guard restores the enclosing
  // region's jmp state on every exit path - nested slices (generator drives,
  // JIT method re-entry) arm their own landing and must never longjmp across
  // this frame, and a slice that exits via a C++ exception (CoroParkedSignal,
  // the slice-end fault rethrow) must leave the executor consistent.
  struct FastRegionGuard {
    VMExec *e;
    jmp_buf saved;
    bool savedArmed;
    bool active;
    explicit FastRegionGuard(VMExec *exec) : e(exec), savedArmed(exec->fastArmed_), active(false) {
#if defined(__GNUC__)
      active = VM::FastTransportEnabled();
#endif
      if (active) {
        std::memcpy(saved, e->fastJmp_, sizeof(jmp_buf));
        e->fastArmed_ = true;
      }
    }
    ~FastRegionGuard() {
      if (active) {
        e->fastArmed_ = savedArmed;
        std::memcpy(e->fastJmp_, saved, sizeof(jmp_buf));
      }
    }
    FastRegionGuard(const FastRegionGuard &) = delete;
    FastRegionGuard &operator=(const FastRegionGuard &) = delete;
  } fastRegionGuard{e};

  // Landing loop: one iteration per (re-)arm. The setjmp arms the fast-throw
  // target; a nonzero return means TrThrow landed here with the exception
  // staged in transportedException_. A handled landing re-arms and re-enters
  // the dispatch at the handler's pc; an unhandled one surfaces as a C++
  // exception so the slice-level catch records the coroutine fault.
  try {
    for (;;) {
      if (e->fastArmed_) {
        // Protected-stack base: entries pushed during this iteration's dispatch
        // belong to frames the landing must settle (ContainerGuard unlocks the
        // skipped destructors would have run).
        e->lockLedgerBase_ = e->lockLedger_.size();
        // JIT entry-depth base: a fast throw from inside a compiled trace
        // longjmps here and skips the entry site's decrement, so the landing
        // restores the depth that was current when this region armed.
        e->jitDepthBase_ = e->jitExecDepth_.load(std::memory_order_relaxed);
        if (setjmp(e->fastJmp_) != 0) {
          // Landing pad. Arrive at the safepoint first (the jump crossed the
          // dispatch's arrival points), settle the lock ledger, then run the
          // shared handler search - the same landing logic the C++ conversion
          // catch below uses.
          MnEnterSafepointIfRequested();
          ClearLocksAbove(e->lockLedgerBase_);
          e->jitExecDepth_.store(static_cast<int>(e->jitDepthBase_), std::memory_order_relaxed);
          bool handled = ExceptionHandlerSearch(&e->transportedException_, hf);
          if (!handled) {
            // No ALang handler applies: surface as a C++ exception so the
            // slice-level catch records the coroutine fault exactly like the
            // conversion path does.
            throw std::move(e->transportedException_);
          }
          e->transportedException_ = Exception();  // release the staged value's GC reference
          continue;                                // re-arm and re-enter dispatch at the handler's pc
        }
      }
      while (e->frameDepth_ > 0 && instCount < maxInsts && !e->coroYieldRequested_ && !e->sliceDeadlineHit_) {
        e->frame_ = &e->frameStack_[e->frameDepth_ - 1];
        if (!e->FrameDepthSane()) {
          BustFrameConfusion("dispatch-cadence");
        }
        if (!FrameCodeSane()) {
          BustFrameConfusion("frame-code");
        }
        e->AnchorIP();
        while (e->ip_ < e->ipEnd_ && instCount < maxInsts && !e->coroYieldRequested_ && !e->sliceDeadlineHit_) {
          ssize_t offset = e->ip_->offset;
          int instType = e->ip_->inst;
          ++e->ip_;
          // E().frame_->pc is the CURRENT instruction's pc plus one (E().ip_ was
          // pre-incremented) - TraceRecorder::currentPc_ inherits this; the
          // recorder's own pc bookkeeping (SafeResumePc, side-exit resume pcs)
          // depends on it.
          e->frame_->pc = e->ip_ - e->frame_->instsBase;
          ++instCount;
          // SysMon dispatch tick: one relaxed increment per instruction. The
          // watchdog thread's poll reads it to distinguish computing executors
          // (preemption criterion) from executors frozen inside a native call
          // (retake criterion).
          e->dispatchTick_.fetch_add(1, std::memory_order_relaxed);
          if (frameTraceOn) {
            auto &trec = e->frameRec_[e->frameRecIdx_ & (VMExec::kFrameRecSize - 1)];
            trec.coroId = static_cast<uint32_t>(hf->logCoroId);
            trec.pc = static_cast<uint32_t>(e->frame_->pc);
            trec.slotsDepth = static_cast<uint32_t>(e->frame_->slots.Size());
            trec.frameDepth = static_cast<uint32_t>(e->frameDepth_);
            trec.inst = static_cast<uint32_t>((e->ip_ - 1)->inst);
            ++e->frameRecIdx_;
          }
          // Slice wall-clock check (see kCoroSliceTimeBudgetMs): fire the
          // deadline marker so the loop conditions end the slice. Also honor a
          // blown nested-callback deadline - the callback itself must not be
          // interrupted mid-flight, but the enclosing slice yields at this check
          // right after the callback completes (see the nested dispatch loop).
          // An externally flagged async preemption (SIGURG -> TLS flag) ends the
          // slice the same way, giving cross-thread preemption requests a
          // bounded response of at most kCoroSliceTimeCheckInterval
          // instructions.
          // Explicit-collect arrival right after a native call (armed by
          // CallNative): the call result is on the operand stack now, which
          // makes this the first window where the requesting thread can park.
          if (e->explicitCollectArriveCheck_) {
            e->explicitCollectArriveCheck_ = false;
            MnArriveExplicitCollect();
          }
          if ((instCount & (kCoroSliceTimeCheckInterval - 1)) == 0) {
            // GC safepoint arrival, folded into the cadence check: the drive
            // loop tops arrive only at slice boundaries, and a slice whose
            // wall-clock budget never fires (the production budget arms per
            // slice; a churn loop inside one long slice) otherwise never
            // consumes a pending barrier request - automatic rounds starved
            // for whole scripts of native-churn shapes (fs.walk builders)
            // and the deferred pipelines ramped unbounded. One relaxed load
            // per window; the arrival body runs only when a request is
            // pending.
            MnEnterSafepointIfRequested();
            // Instruction-scoped temp-root drain, folded into the cadence check:
            // draining only REMOVES over-retaining roots, so delaying it by up
            // to kCoroSliceTimeCheckInterval-1 instructions is safe - a thrown
            // exception keeps the root alive until the next cadence drain
            // instead of the next dispatch (same exception-safety contract,
            // bounded over-life instead of per-instruction TLS probes: the
            // per-instruction call cost a thread_local vector access through
            // the dyld TLV thunk on every dispatched instruction).
            GcCollector::instance().DrainDeferredTempRoots();
            // Deferred method-finalize drain, folded into the same cadence
            // gate: queued entries stay bounded by one cadence window of
            // deaths, so eager-liveness observers keep their bounds while
            // the finalizer bodies still only execute here (an instruction
            // boundary, never mid-cascade).
            if (GcCollector::instance().HasPendingFinalizes()) {
              GcCollector::instance().DrainPendingFinalizes();
            }
            // Explicit-collect arrival, folded into the same cadence gate (one
            // extra thread_local load per window, never per instruction - the
            // same TLV-thunk cost argument as the temp-root drain above): the
            // gc.collect caller parks through the convergence rounds right
            // here instead of waiting for the slice boundary, making the
            // collect statement-level synchronous.
            if (GcCollector::ExplicitCollectArrivePending()) {
              MnArriveExplicitCollect();
            }
            // Wall-clock run budget (--timeout-ms): mark the hit here (cheap
            // flag on the cadence window); the conversion-catch region below
            // turns it into the catchable BudgetExceededError so ALang
            // handlers apply. Delivered once per run (a caught budget lets
            // the script wrap up gracefully; hard budgets are the enforced
            // variant and terminate via the watchdog terminal). The heap
            // quota rides the same delivery channel.
            if (!runBudgetDelivered && RunBudgetExpired()) {
              runBudgetHit = true;
              runBudgetKind = "time";
            }
            if (!runBudgetDelivered && maxHeapBytes_.load(std::memory_order_relaxed) > 0 &&
                GcCollector::instance().PageCount() * 64 * 1024 >
                  static_cast<size_t>(maxHeapBytes_.load(std::memory_order_relaxed))) {
              runBudgetHit = true;
              runBudgetKind = "heap";
            }
            if (e->coroDeadlineBlown_ ||
                (e->sliceDeadline_ != std::chrono::steady_clock::time_point{} &&
                 std::chrono::steady_clock::now() >= e->sliceDeadline_) ||
                ConsumeThreadAsyncPreempt()) {
              e->sliceDeadlineHit_ = true;
            }
          }
#if DEBUG_VM_TRACE
          if (getenv("AL_VM_INST_COUNT")) {
            static uint64_t dcc[256] = {0};
            static std::once_flag dccOnce;
            std::call_once(dccOnce, []() {
              std::atexit([]() {
                // Raw fprintf, not lang::log: atexit runs after logger
                // shutdown; DEBUG_VM_TRACE-only manual debugging aid.
                for (int i = 0; i < 256; ++i) {
                  if (dcc[i] != 0) {
                    fprintf(stderr, "AL_INSTS %d %llu\n", i, (unsigned long long)dcc[i]);
                  }
                }
              });
            });
            ++dcc[instType & 0xFF];
          }
#endif  // DEBUG_VM_TRACE

          // Trace hook: "line" event fires when lineno changes
          if (traceActive_) {
            int curLineno = (e->ip_ - 1)->lineno;
            if (curLineno != e->lastTraceLineno_ && curLineno > 0) {
              e->lastTraceLineno_ = curLineno;
              CallTraceHook("line", Slot());
            }
          }

          if (e->jitRecording_ && e->jitRecorder_ != nullptr) {
            InstCall inst = {(Inst)instType, offset, (ssize_t)(e->ip_ - 1)->lineno, (e->ip_ - 1)->colStart,
                             (e->ip_ - 1)->colLen};
            bool ok = e->jitRecorder_->RecordInstruction(inst, offset);
            e->jitRecInstClaimed_ = ok;
            if (!ok) {
              uint64_t abortKey = JitHotKey(e->frame_->code, static_cast<size_t>(e->jitRecorder_->startPc_));
              // Reset the hot counter so an environmentally interrupted
              // recording (foreign coro, unsound capture) can re-record; the
              // untraceable ban is reserved for permanently unsound loop
              // shapes reported via abortBanWorthy_.
              // Note: RecordInstruction already invoked Abort(reason) on
              // every false-returning path (stats + the debug log fire
              // there); calling it again here would double-count.
              e->hotCounters_.erase(abortKey);
              if (e->jitRecorder_->abortBanWorthy_) {
                e->untraceable_.Insert(abortKey);
                if (jit::JitStatsEnabled()) {
                  jit::JitStatsInstance().untraceableInserts.fetch_add(1, std::memory_order_relaxed);
                }
              }
              e->jitRecording_ = false;
            } else if (instType == Inst_Jump && e->jitRecorder_->InEntryFrame() &&
                       static_cast<ssize_t>(offset) == static_cast<ssize_t>(e->jitRecorder_->startPc_)) {
              // Only finalize trace when Jump goes back to the loop header that started recording
              // (and the jump executes in that same entry frame - a callee-frame jump whose offset
              // numerically matches the loop head must not finalize the trace).
              e->jitRecording_ = false;
              jit::Trace *trace = new jit::Trace(e->jitRecorder_->Finish());
              uint8_t *nativeCode = jit::CompileTrace(*trace, jitDump_);
              if (nativeCode != nullptr) {
                uint64_t key = JitHotKey(trace->codeIndex, trace->loopStartPc);
                if (jit::JitStatsEnabled()) {
                  jit::JitStatsInstance().compileOk.fetch_add(1, std::memory_order_relaxed);
                  jit::JitStatsInstance().LoopBump(key, 4);
                }
                // FlatHashMap::Insert overwrites an existing key's value without
                // freeing the old one; a duplicate Insert would orphan the prior
                // Trace*. Defensively delete any stale entry first (the normal
                // side-exit path Erases the key, so this only fires on re-Insert
                // without a prior side exit, but closes the ownership gap).
                auto *existing = e->jitTraceCache_.Find(key);
                if (existing != nullptr && *existing != nullptr) {
                  delete *existing;
                  *existing = nullptr;
                }
                e->jitTraceCache_.Insert(key, trace);
              } else {
                uint64_t failKey = JitHotKey(trace->codeIndex, trace->loopStartPc);
                if (jit::JitStatsEnabled()) {
                  jit::JitStatsInstance().compileFail.fetch_add(1, std::memory_order_relaxed);
                  jit::JitStatsInstance().LoopBump(failKey, 5);
                }
                e->untraceable_.Insert(failKey);
                if (jit::JitStatsEnabled()) {
                  jit::JitStatsInstance().untraceableInserts.fetch_add(1, std::memory_order_relaxed);
                }
                delete trace;
              }
            }
          }

          // Debug breakpoint/step check
          if (debugActive_) {
            CheckDebugBreak();
          }

          try {
            // Wall-clock / heap budget: deliver the catchable error inside
            // the conversion-catch region so ALang handlers apply (soft,
            // once per run), or escalate to the watchdog terminal (hard).
            if (runBudgetHit) {
              runBudgetHit = false;
              runBudgetDelivered = true;
              if (TimeoutHard() && runBudgetKind == std::string("time")) {
                SysMonAbortRunBudget();
              }
              if (runBudgetKind == std::string("heap")) {
                EmitEvent("budget_exceeded", "{\"kind\":\"heap\",\"limit\":" + std::to_string(MaxHeapBytes()) + "}");
                throw BudgetExceededError("heap budget exhausted (--max-heap)", GetCurrentFileName(),
                                          GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(), runBudgetKind);
              }
              EmitEvent("budget_exceeded",
                        "{\"kind\":\"time\",\"timeoutMs\":" + std::to_string(TimeoutBudgetMs()) + "}");
              throw BudgetExceededError("wall-clock budget exhausted (--timeout-ms)", GetCurrentFileName(),
                                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen(), runBudgetKind);
            }
            if (cancelInjectWaiting && !E().exceptionHandlers_.empty()) {
              // Entry window closed: the body installed its first handler, so
              // the injection routes through it. Consume the frame flag and
              // hand delivery back to the shared injection path below.
              hf->cancelRequested.store(false, std::memory_order_release);
              cancelInjectWaiting = false;
              cancelInjectPending = true;
            }
            if (cancelInjectPending && cancelDeferSlicesLeft > 0) {
              // Defer the delivery to the coroutine's own cancellation
              // point: the instruction boundary here can sit between the
              // body's iterations, outside every try region (stress
              // preemption parks mid-iteration), so an immediate throw
              // faults a body that clearly catches its yields. The next
              // bare `yield` delivers the CancelledError at the yield
              // site, where the body's catch applies. The defer is bounded
              // to this slice: without a further yield the next slice
              // delivers at its first instruction exactly like the
              // pre-defer contract, so a compute-bound body still observes
              // the cancel within one extra slice. The flag rides the
              // frame so a park (which re-checks it and force-wakes) and a
              // post-slice completion still honor the cancel() contract.
              cancelInjectPending = false;
              cancelDeferSlicesLeft = 0;
              hf->cancelDeferred.store(true, std::memory_order_release);
              hf->cancelRequested.store(true, std::memory_order_release);
            }
            if (cancelInjectPending) {
              cancelInjectPending = false;
              CancelDetachParkedState(hf);
              // Same C++ frame as the landing (inlined dispatch): fast transport
              // is safe here and routes the injection through the handler search.
              TrThrow(CancelledError("coroutine cancelled", GetCurrentFileName(), GetCurrentLineno(),
                                     GetCurrentColStart(), GetCurrentColLen()));
            }
#ifdef __GNUC__
            // Hot instruction fast path: inline to eliminate function call overhead
            switch (instType) {
              case Inst_IncLocalInt:
                goto do_hot_IncLocalInt;
              case Inst_IncLocalFloat:
                goto do_hot_IncLocalFloat;
              case Inst_ArithAddLocal:
                goto do_hot_ArithAddLocal;
              case Inst_CompareLocalLocalJumpFalse:
                goto do_hot_CompareLocalLocalJumpFalse;
              case Inst_LoadLocal:
                goto do_hot_LoadLocal;
              case Inst_StoreLocal:
                goto do_hot_StoreLocal;
              case Inst_StoreLocalFast:
                goto do_hot_StoreLocalFast;
              case Inst_Jump:
                goto do_hot_Jump;
              case Inst_PopTop:
                goto do_hot_PopTop;
              case Inst_CompareLocalConstJumpFalse:
                goto do_hot_CompareLocalConstJumpFalse;
              case Inst_LoadSubscript:
                goto do_hot_LoadSubscript;
              default:
                break;
            }
            goto *dispatch_table[instType];

          // --- Inline hot instructions ---
          do_hot_IncLocalInt:
            {
              const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
              const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
              auto &lhs = LocalVars()[localIndex];
              if (lhs.IsInvalid()) {
                const auto &name = LocalSyms()[localIndex];
                TrThrow(NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(),
                                  GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              const auto &cons = consts()[constIndex];
              // Runtime slot dispatch (see InstIncLocalInt): an int-annotated
              // local can hold a float slot after `/=`; decoding it as an int
              // compounding garbage. Fall back to the full fused handler.
              if (!lhs.IsInt()) {
                // The full handler applies the update and its module sync.
                InstIncLocal(offset);
                if (e->coroYieldRequested_) {
                  break;
                }
                if (e->moduleReturnedFlag_) {
                  goto moduleCheck;
                }
                continue;
              }
              // Inline Int47 decode when possible (branch-free); GetInt() covers
              // the heap-box fallback.
              int64_t cur = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
              Slot::StoreInt(lhs, AddWrap64(cur, cons.value.int_));
              SyncMutatedModuleLocal(localIndex, lhs);
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_IncLocalFloat:
            {
              const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
              const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
              auto &lhs = LocalVars()[localIndex];
              if (lhs.IsInvalid()) {
                const auto &name = LocalSyms()[localIndex];
                TrThrow(NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(),
                                  GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              const auto &cons = consts()[constIndex];
              // Runtime slot dispatch (see InstIncLocalFloat): a float-annotated
              // local can hold an int slot; GetFloat() on it would read NaN. Fall
              // back to the full fused handler.
              if (!lhs.IsDouble()) {
                // The full handler applies the update and its module sync.
                InstIncLocal(offset);
                if (e->coroYieldRequested_) {
                  break;
                }
                if (e->moduleReturnedFlag_) {
                  goto moduleCheck;
                }
                continue;
              }
              if (cons.type == ConstType_int) {
                lhs = Slot::Float(lhs.GetFloat() + static_cast<double>(cons.value.int_));
              } else {
                lhs = Slot::Float(lhs.GetFloat() + cons.value.float_);
              }
              SyncMutatedModuleLocal(localIndex, lhs);
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_ArithAddLocal:
            {
              const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
              const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
              if (a >= LocalVars().size() || b >= LocalVars().size()) {
                TrThrow(IndexError("internal VM error: ArithAddLocal index out of bounds", GetCurrentFileName(),
                                   GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              auto &lhs = LocalVars()[a];
              auto &rhs = LocalVars()[b];
              if (lhs.IsInvalid()) {
                TrThrow(NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                                  GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              if (rhs.IsInvalid()) {
                TrThrow(NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                                  GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
                // Hot path: both inline Int47 - exact single-tag test + branch-free
                // decode, no heap-box branch on the common int-int add.
                Slot::StoreInt(lhs, AddWrap64(lhs.GetInlineInt(), rhs.GetInlineInt()));
              } else if (lhs.IsInt() && rhs.IsInt()) {
                // One or both heap-boxed int64 - box-aware decode (cold).
                int64_t sum = AddWrap64(lhs.GetInt(), rhs.GetInt());
                Slot::StoreInt(lhs, sum);
              } else if (lhs.IsDouble() && rhs.IsDouble()) {
                lhs = Slot::Float(lhs.GetFloat() + rhs.GetFloat());
              } else if (lhs.IsInt() && rhs.IsDouble()) {
                lhs = Slot::Float(static_cast<double>(lhs.GetInt()) + rhs.GetFloat());
              } else if (lhs.IsDouble() && rhs.IsInt()) {
                lhs = Slot::Float(lhs.GetFloat() + static_cast<double>(rhs.GetInt()));
              } else if (lhs.IsString() && rhs.IsString()) {
                const size_t lhsBytes = GetSlotStrLen(lhs);
                const size_t rhsBytes = GetSlotStrLen(rhs);
                if (lhsBytes > (1u << 31) || rhsBytes > (1u << 31)) {
                  BustConcatLength(lhs, rhs, lhsBytes, rhsBytes);
                }
                GcStrData result;
                result.reserve(lhsBytes + rhsBytes);
                AppendSlotStr(lhs, result);
                AppendSlotStr(rhs, result);
                // Both operands are string slots: carry the summed codepoint
                // count instead of rewalking the whole result (see GcString
                // trusted ctors). Invalid-byte operands break count additivity
                // (their raw bytes can join into a valid sequence across the
                // concat boundary), so those keep the validating constructor.
                lhs = Slot::String((SlotStrHasInvalidBytes(lhs) || SlotStrHasInvalidBytes(rhs))
                                     ? stringPool_.StoreUnique(std::move(result))
                                     : stringPool_.StoreUniqueTrusted(
                                         std::move(result), GetSlotCodepointCount(lhs) + GetSlotCodepointCount(rhs)));
              } else if (lhs.IsString() || rhs.IsString()) {
                // Mixed str+non-str addition is a TypeError (no
                // implicit concatenation) - "1 + \"s\"" must not yield "1s".
                TrThrow(TypeError(std::string("'") + GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) +
                                    "' cannot be added; use str(x) for explicit conversion",
                                  GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              } else if (lhs.IsBytes() && rhs.IsBytes()) {
                // Bytes + bytes concat - same slab-routed
                // buffer as the stack InstBinaryAdd bytes path. No GcGuard:
                // operands are rooted local slots and the result is published
                // to the target slot right after GcNew.
                GcBytes *lb = lhs.GetBytes();
                GcBytes *rb = rhs.GetBytes();
                GcStrData result;
                result.reserve((lb != nullptr ? lb->ByteLen() : 0) + (rb != nullptr ? rb->ByteLen() : 0));
                if (lb != nullptr) {
                  result.append(lb->data.data(), lb->ByteLen());
                }
                if (rb != nullptr) {
                  result.append(rb->data.data(), rb->ByteLen());
                }
                lhs = Slot::Bytes(GcNew<GcBytes>(std::move(result)));
              } else if (lhs.IsObject() && lhs.GetPtr() != nullptr &&
                         static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
                // List + element/list: fall back to the stack BinaryAdd. The
                // pushes must copy the local slots: when the augmented form
                // aliases (a == b, or any second reference to the same slot),
                // a move resets the source slot to invalid and the second
                // push feeds BinaryAdd a dead rhs (corrupting the list with
                // an invalid element) or strands the rhs local in the
                // moved-from state.
                CurrentStack().EmplaceBack(lhs);
                CurrentStack().EmplaceBack(rhs);
                InstBinaryAdd(0);
                lhs = std::move(CurrentStack().Back());
                CurrentStack().PopBack();
              } else {
                TrThrow(
                  TypeError("unsupported types for binary operation[+]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                            GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              SyncMutatedModuleLocal(a, lhs);
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_CompareLocalLocalJumpFalse:
            {
              const auto packed = static_cast<uint64_t>(offset);
              const auto compareOp = static_cast<ssize_t>(packed >> 56);
              const auto aIdx = static_cast<size_t>((packed >> 40) & 0xFFFFULL);
              const auto bIdx = static_cast<size_t>((packed >> 24) & 0xFFFFULL);
              const auto jumpTarget = static_cast<ssize_t>(packed & 0xFFFFFFULL);
              if (aIdx >= LocalVars().size() || bIdx >= LocalVars().size()) {
                TrThrow(IndexError("internal VM error: CompareLocalLocalJumpFalse index out of bounds",
                                   GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              const auto &lhs = LocalVars()[aIdx];
              const auto &rhs = LocalVars()[bIdx];
              if (lhs.IsInvalid()) {
                TrThrow(NameError("variable '" + LocalSyms()[aIdx] + "' used before initialization.",
                                  GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              if (rhs.IsInvalid()) {
                TrThrow(NameError("variable '" + LocalSyms()[bIdx] + "' used before initialization.",
                                  GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              bool res = CompareValues(lhs, rhs, compareOp);
              if (!res) {
                e->frame_->pc = jumpTarget;
                e->AnchorIP();
              }
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_LoadLocal:
            {
              if (offset < 0 || static_cast<size_t>(offset) >= LocalVars().size()) {
                TrThrow(IndexError("internal VM error: LoadLocal index out of bounds", GetCurrentFileName(),
                                   GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              auto &slot = LocalVars()[offset];
              if (slot.IsInvalid()) {
                // Reset-slot reads raise before the outer-frame fall-through:
                // the loop-body binding shadows same-name outer bindings.
                if (IsResetSlot(offset)) {
                  ThrowResetSlotReadError(offset);
                }
                const auto &name = LocalSyms()[offset];
                Slot *found = FindLoadedName(name);
                if (found != nullptr) {
                  CurrentStack().EmplaceBack(*found);
                  if (e->coroYieldRequested_) {
                    break;
                  }
                  if (e->moduleReturnedFlag_) {
                    goto moduleCheck;
                  }
                  continue;
                }
                TrThrow(NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(),
                                  GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              CurrentStack().EmplaceBack(slot);
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_StoreLocal:
            {
              if (offset < 0 || static_cast<size_t>(offset) >= LocalVars().size()) {
                TrThrow(IndexError("internal VM error: StoreLocal index out of bounds", GetCurrentFileName(),
                                   GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen()));
              }
              if (CurrentStack().Empty()) {
                TrThrow(RuntimeError("stack is empty.\nfail to store local.", GetCurrentFileName(), GetCurrentLineno(),
                                     GetCurrentColStart(), GetCurrentColLen()));
              }
              if (e->frame_->moduleObject != nullptr && e->frame_->type == CodeModule) {
                // Block-scoped slots stay in frame storage (see InstStoreLocal):
                // no initializer override, no attrs sync, no mirror.
                const auto &name = LocalSyms()[offset];
                auto slot = CurrentStack().Back();
                if (!IsBlockScopedSym(offset)) {
                  slot = ApplyModuleInitializerOverride(name, slot);
                  LocalVars()[offset] = slot;
                  SyncModuleAttr(name, slot);
                  // The computed-goto dispatch bypasses InstStoreLocal (which mirrors
                  // in its module branch), so mirror here to keep moduleVarsMirror_
                  // fresh for exit handlers. MirrorMainModuleVar self-guards to the
                  // main module frame, so imported modules are skipped cheaply.
                  MirrorMainModuleVar(offset, slot);
                } else {
                  LocalVars()[offset] = slot;
                }
                CurrentStack().PopBack();
              } else {
                LocalVars()[offset] = std::move(CurrentStack().Back());
                CurrentStack().PopBack();
              }
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_StoreLocalFast:
            {
              LocalVars()[offset] = std::move(CurrentStack().Back());
              CurrentStack().PopBack();
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_Jump:
            {
              size_t prevPc = e->frame_->pc;
              e->frame_->pc = offset;
              e->AnchorIP();
              if (jitEnabled_ && offset < static_cast<ssize_t>(prevPc)) {
                uint64_t key = JitHotKey(e->frame_->code, static_cast<size_t>(offset));
                auto *tracePtr2 = e->jitTraceCache_.Find(key);
                if (tracePtr2 != nullptr) {
                  // An eviction requested from another thread is applied
                  // here, before the cached trace can run.
                  JitSyncEviction();
                  tracePtr2 = e->jitTraceCache_.Find(key);
                }
                if (tracePtr2 != nullptr) {
                  auto *trace = *tracePtr2;
                  if (trace != nullptr && trace->isCompiled && trace->nativeCode != nullptr) {
                    // Ensure E().frameStack_ has capacity for nested method calls during JIT execution
                    if (e->frameStack_.size() <= e->frameDepth_ + 16) {
                      e->frameStack_.reserve(e->frameDepth_ + 64);
                      e->frame_ = &e->frameStack_[e->frameDepth_ - 1];
                    }
                    currentVmForJit_ = this;
                    ReclaimOrphanedTracesIfSafe();
                    Slot *varsBase = e->frame_->vars.data();
                    Frame *framePtr = e->frame_;
                    auto traceEntry =
                      reinterpret_cast<void (*)(Slot *, Frame *)>(trace->nativeCode + trace->nativeEntryOffset);
                    e->jitExecDepth_.fetch_add(1, std::memory_order_relaxed);
                    traceEntry(varsBase, framePtr);
                    e->jitExecDepth_.fetch_sub(1, std::memory_order_relaxed);
                    e->AnchorIP();
                    if (jit::JitStatsEnabled()) {
                      jit::JitStatsInstance().traceEntries.fetch_add(1, std::memory_order_relaxed);
                      jit::JitStatsInstance().LoopBump(key, 6);
                    }
                    e->jitTraceFitness_[key].first++;
                    // Do NOT return early - RunCoroSlice must continue dispatching
                    // from the current pc (set by side exit or trace completion).
                    // Early return would skip the cleanup code that saves the
                    // coroutine frame and restores the main VM state, causing
                    // state corruption and crashes.
                  }
                } else if (e->untraceable_.Contains(key) > 0) {
                  // Already known untraceable, skip
                } else if (JitDisabled()) {
                  // Tracing off: skip the hot-counter logic, keep running the
                  // shared slice cleanup below (an early return here would skip
                  // the coroutine frame save and corrupt state).
                } else {
                  uint64_t hotKey = JitHotKey(e->frame_->code, static_cast<size_t>(offset));
                  auto &counter = e->hotCounters_[hotKey];
                  ++counter;
                  if (counter == kHotThreshold && !e->jitRecording_) {
                    if (!IsJitTraceableLoop(e->frame_->code, static_cast<size_t>(offset))) {
                      e->untraceable_.Insert(key);
                      e->hotCounters_.erase(hotKey);
                      if (jit::JitStatsEnabled()) {
                        jit::JitStatsInstance().whitelistRejects.fetch_add(1, std::memory_order_relaxed);
                        jit::JitStatsInstance().LoopBump(key, 3);
                      }
                    } else {
                      e->jitRecording_ = true;
                      e->jitTraceFitness_.erase(key);
                      if (e->jitRecorder_ == nullptr) {
                        e->jitRecorder_ = new jit::TraceRecorder(*this);
                      }
                      e->jitRecorder_->Start(e->frame_->code, static_cast<size_t>(offset));
                    }
                  }
                }
              }
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_PopTop:
            {
              CurrentStack().PopBack();
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_CompareLocalConstJumpFalse:
            {
              ssize_t compareOp = static_cast<ssize_t>(static_cast<uint64_t>(offset) >> 56);
              ssize_t localIndex = static_cast<ssize_t>(static_cast<uint64_t>(offset) >> 40 & 0xFFFFULL);
              ssize_t constIndex = static_cast<ssize_t>(static_cast<uint64_t>(offset) >> 24 & 0xFFFFULL);
              ssize_t jumpTarget = static_cast<ssize_t>(static_cast<uint64_t>(offset) & 0xFFFFFFULL);
              const auto &lhs = LocalVars()[localIndex];
              const auto &cons = consts()[constIndex];
              bool res = false;
              if (lhs.IsInlineInt() && cons.type == ConstType_int) {
                // Hot path: inline Int47 - exact single-tag test + branch-free
                // decode, no heap-box branch on the common int-const compare.
                const int64_t l = lhs.GetInlineInt();
                const int64_t r = static_cast<int64_t>(cons.value.int_);
                switch (compareOp) {
                  case OpId_Equal:
                    res = l == r;
                    break;
                  case OpId_NotEqual:
                    res = l != r;
                    break;
                  case OpId_LessThan:
                    res = l < r;
                    break;
                  case OpId_GreaterEqual:
                    res = l >= r;
                    break;
                  default:
                    goto do_CompareLocalConstJumpFalse;
                }
              } else if (lhs.IsInt() && cons.type == ConstType_int) {
                // One side heap-boxed int64 - box-aware decode (cold).
                const int64_t l = lhs.GetInt();
                const int64_t r = static_cast<int64_t>(cons.value.int_);
                switch (compareOp) {
                  case OpId_Equal:
                    res = l == r;
                    break;
                  case OpId_NotEqual:
                    res = l != r;
                    break;
                  case OpId_LessThan:
                    res = l < r;
                    break;
                  case OpId_GreaterEqual:
                    res = l >= r;
                    break;
                  default:
                    goto do_CompareLocalConstJumpFalse;
                }
              } else if (lhs.IsDouble() && cons.type == ConstType_float) {
                auto l = lhs.GetFloat(), r = cons.value.float_;
                switch (compareOp) {
                  case OpId_Equal:
                    res = l == r;
                    break;
                  case OpId_NotEqual:
                    res = l != r;
                    break;
                  case OpId_LessThan:
                    res = l < r;
                    break;
                  case OpId_GreaterEqual:
                    res = l >= r;
                    break;
                  default:
                    goto do_CompareLocalConstJumpFalse;
                }
              } else if (lhs.IsString() && cons.type == ConstType_str) {
                GcString *lhsStr = lhs.GetString();
                const void *rhsGcPtr =
                  (static_cast<size_t>(constIndex) < codes_[e->frame_->code].constInternedGcStrings.size())
                    ? codes_[e->frame_->code].constInternedGcStrings[constIndex]
                    : nullptr;
                int cmpRes;
                if (lhsStr == nullptr && rhsGcPtr == nullptr) {
                  cmpRes = 0;
                } else if (lhsStr == nullptr || rhsGcPtr == nullptr) {
                  cmpRes = (lhsStr == nullptr) ? -1 : 1;
                } else if (lhsStr == rhsGcPtr) {
                  cmpRes = 0;
                } else {
                  const GcString *rhsStr = static_cast<const GcString *>(rhsGcPtr);
                  // Full lexicographic ordering (the base Slot string
                  // compare's std::string::compare semantics): compare the
                  // common prefix, break ties by length. A length-first
                  // rule made "b" < "aa" true in this fused form and false
                  // in the expression form.
                  size_t lhsLen = lhsStr->data.size();
                  size_t rhsLen = rhsStr->data.size();
                  size_t commonLen = (lhsLen < rhsLen) ? lhsLen : rhsLen;
                  cmpRes = (commonLen != 0) ? memcmp(lhsStr->data.data(), rhsStr->data.data(), commonLen) : 0;
                  if (cmpRes == 0 && lhsLen != rhsLen) {
                    cmpRes = (lhsLen < rhsLen) ? -1 : 1;
                  }
                }
                switch (compareOp) {
                  case OpId_Equal:
                    res = cmpRes == 0;
                    break;
                  case OpId_NotEqual:
                    res = cmpRes != 0;
                    break;
                  case OpId_GreaterThan:
                    res = cmpRes > 0;
                    break;
                  case OpId_LessThan:
                    res = cmpRes < 0;
                    break;
                  case OpId_GreaterEqual:
                    res = cmpRes >= 0;
                    break;
                  case OpId_LessEqual:
                    res = cmpRes <= 0;
                    break;
                  default:
                    goto do_CompareLocalConstJumpFalse;
                }
              } else {
                goto do_CompareLocalConstJumpFalse;
              }
              if (!res) {
                e->frame_->pc = jumpTarget;
                e->AnchorIP();
              }
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

          do_hot_LoadSubscript:
            {
              if (CurrentStack().Size() < 2) {
                goto do_LoadSubscript;
              }
              const auto &indexSlot = CurrentStack().Back();
              const auto &entitySlot = *(CurrentStack().rbegin() + 1);
              if (entitySlot.IsString()) {
                // s[i] returns the complete UTF-8 character at codepoint
                // index i. The fast ASCII path (codepointCount == byteLen, all
                // chars 1 byte) still uses direct byte access; multi-byte strings
                // fall through to the full InstLoadSubscript codepoint lookup.
                if (!indexSlot.IsInt()) {
                  goto do_LoadSubscript;
                }
                GcString *gs = entitySlot.GetString();
                if (gs == nullptr || gs->data.empty()) {
                  goto do_LoadSubscript;
                }
                // ASCII fast path: codepoint count equals byte length.
                if (gs->CodepointCount() != gs->ByteLen()) {
                  goto do_LoadSubscript;
                }
                ssize_t strLen = static_cast<ssize_t>(gs->ByteLen());
                ssize_t index = indexSlot.GetInt();
                if (index < 0) {
                  index += strLen;
                }
                if (index < 0 || index >= strLen) {
                  goto do_LoadSubscript;
                }
                CurrentStack().PopBack();  // pop index
                // InternChar results are pool-interned immortals: hand out the
                // dedicated borrow tag so the slot lifecycle performs no
                // refcount RMWs (the full-ref tag made every char access pay a
                // GcRef+GcUnref pair on a string that can never die).
                CurrentStack().Back() = Slot::InternedString(InternChar(gs->data.c_str()[static_cast<size_t>(index)]));
              } else if (entitySlot.IsObject() && entitySlot.GetPtr() != nullptr) {
                Object *obj = static_cast<Object *>(entitySlot.GetPtr());
                if (obj->listData != nullptr && obj->listData->intMode && indexSlot.IsInt() &&
                    !ContainerTracked(reinterpret_cast<GcHeader *>(obj))) {
                  List *arr = obj->listData;
                  ssize_t idx = indexSlot.GetInt();
                  ssize_t listLen = static_cast<ssize_t>(arr->intElements.size());
                  if (idx < 0) {
                    idx += listLen;
                  }
                  if (idx < 0 || idx >= listLen) {
                    goto do_LoadSubscript;
                  }
                  CurrentStack().PopBack();  // pop index
                  CurrentStack().Back() = Slot::Int(arr->intElements[static_cast<size_t>(idx)]);
                } else {
                  goto do_LoadSubscript;
                }
              } else {
                goto do_LoadSubscript;
              }
            }
            if (e->coroYieldRequested_) {
              break;
            }
            if (e->moduleReturnedFlag_) {
              goto moduleCheck;
            }
            continue;

#define INSTRUCTION(I)          \
  do_##I : Inst##I(offset);     \
  if (e->coroYieldRequested_) { \
    break;                      \
  }                             \
  if (e->moduleReturnedFlag_) { \
    goto moduleCheck;           \
  }                             \
  continue;
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION

          do_End:
            break;

          moduleCheck:
            e->moduleReturnedFlag_ = false;
            if (CoroutineStackExhausted(*e)) {
              break;
            }
            if (e->frame_->pc >= e->frame_->instsCount) {
              break;
            }
            continue;

#else  // !__GNUC__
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
                throw RuntimeError("internal VM error in coroutine", GetCurrentFileName(), GetCurrentLineno(),
                                   GetCurrentColStart(), GetCurrentColLen());
            }
#endif  // __GNUC__

          } catch (Exception &ex) {
            // Conversion catch (slow-path transport): a throw from a nested
            // Cpp-transport region (RunClassInit, CallFunctionAndReturn's
            // callback loop, EvalOrExec) escaped that region because no handler
            // inside it applied. The C++ unwind already ran every crossed
            // frame's destructors; run the shared handler search and resume
            // exactly like the fast landing does.
            if (ExceptionHandlerSearch(&ex, hf)) {
              continue;  // continue inner while loop with handler's pc
            }
            throw;  // no handler found - re-throw to outer catch
          }

#ifndef __GNUC__
          if (e->coroYieldRequested_) {
            break;
          }
          e->moduleReturnedFlag_ = false;
          if (CoroutineStackExhausted(*e)) {
            break;
          }
          e->frame_ = &e->frameStack_[e->frameDepth_ - 1];
          e->AnchorIP();
#endif
        }
        if (e->coroYieldRequested_) {
          break;
        }
        if (e->sliceDeadlineHit_) {
          // Deadline yield: the current frame is NOT exhausted - keep every
          // frame (including mid-init module frames with returnModuleToCaller)
          // and end the slice. Falling through here would run the recycle path
          // below, which assumes the inner loop exited because the frame's
          // instruction stream ran out.
          break;
        }
        if (instCount >= maxInsts) {
          break;
        }
        if (CoroutineStackExhausted(*e)) {
          break;
        }

        // Frame exhausted (root frame with instsCount=0) - recycle it
        if (e->frame_->returnModuleToCaller && e->frame_->moduleObject != nullptr) {
          // The shared retire handler (import and reload bodies alike):
          // pushes the namespace to the caller, re-homes the body's globals
          // into the namespace attrs, releases the in-flight bookkeeping,
          // finalizes a reload body, closes upvalues, and pops the frame.
          RetireModuleFrame();
        } else {
          if (e->openUpvalues_ != nullptr) {
            CloseUpvaluesForFrame(e->frame_);
          }
          PopFrame();
        }
      }
      break;  // normal slice end - leave the landing loop
    }
  } catch (const CoroParkedSignal &) {
    // Worker-side result-wait park: CoroBlock already recorded the WAITING
    // state and the rewound pc. Fall through to the normal slice-save path,
    // which persists the coroutine stack and keeps state == CORO_WAITING;
    // FinishCoro re-enqueues this coroutine when the observed one completes.
  } catch (Exception &e) {
    if (e.isPanic()) {
      // Go semantics: an unrecovered panic in any coroutine kills the
      // process immediately; it is never delivered via .result.
      fprintf(stderr, "%s\n", e.what());
      if (std::this_thread::get_id() == mainThreadId_) {
        // Main thread owns the shared VM state: dismantle it here. exit()
        // skips ~VM(), so without the emergency teardown every GC extension
        // leaks on a panic exit (ASan reports the module api structs, their
        // registered NativeFuncExt slots, jit traces, pool execs). Release
        // any worker-side fatal-panic fallback waiters first so the join
        // below cannot block on a panicking worker unwinding.
        fatalPanicHandled_.store(true, std::memory_order_release);
        sysmon_.Stop();
        sysmonActive_ = false;
        MnShutdownWorkers(false);
        RunExitHandlers();
        ReapManagedProcesses();
        EmergencyReleaseAll();
        std::exit(1);
      }
      // Worker: neither free the shared state (main may be executing on it)
      // nor run the exit sequence itself - exit()'s atexit/leak-check span
      // leaves the coordinator scheduling for hundreds of ms, so user code
      // keeps running after the panic printed and no teardown ever happens.
      // Hand the kill to the coordinator: flag + event-loop kick, then
      // unwind; the drive-loop tops and Run()'s tail observe the flag.
      EnterFatalPanic();
      return 0;
    }
    exceptionHit = true;
    // The exception reached this boundary uncaught, so no handler unwinds
    // the frames through PopFrame: a plain import body frame still on the
    // stack belongs to a module whose import failed. Its exit-handler
    // registrations revoke here, the same rollback the unwinding pop runs
    // for the caught form; otherwise they fire once at process exit.
    for (size_t di = E().frameDepth_; di > 0; --di) {
      Frame &fr = E().frameStack_[di - 1];
      if (fr.returnModuleToCaller && fr.moduleObject != nullptr && !fr.reloadPreserveState) {
        RevokeExitHandlersForNs(fr.moduleObject, UINT64_MAX);
        exitHandlerGenByNs_.erase(fr.moduleObject);
      }
    }
    caughtFilename = filename();
    e.setFilename(caughtFilename);
    // Capture the ALang call chain while the executor frames are still live
    // (they are unwound by the time VM::Run's top-level catch renders the
    // uncaught report). Overwritten per fault; empty until one fires. The
    // structured frames persist on the coroutine handle so a later fault
    // redelivery (ThrowCoroFault) hands the observer the faulting frames;
    // the rendered string keeps the AL_STACKTRACE opt-out for the report.
    if (E().frameDepth_ > 0) {
      CaptureAlangStackFrames(hf->faultStack);
    } else {
      hf->faultStack.frameCount = 0;
      hf->faultStack.totalDepth = 0;
    }
    E().coroExceptionStackTrace_ = FormatAlangStackTrace();
    E().coroExceptionMsg_ = e.what();
    E().coroExceptionClassName_ = e.className();
    // A user-thrown typed exception (throw ValueError(...)) rides a plain
    // C++ Exception wrapper whose className is empty - the visible class
    // lives in the embedded value slot's ExceptionInfo, the same source a
    // direct catch reads. Without this recovery the observer rethrow at
    // .result degrades the class to RuntimeError.
    if (e.value().Type() == SlotException && e.value().GetException() != nullptr &&
        !e.value().GetException()->className.empty()) {
      E().coroExceptionClassName_ = e.value().GetException()->className;
    }
    E().coroExceptionExtAttrs_ = e.extAttrs();
    E().coroExceptionLineno_ = e.lineno();
    E().coroExceptionColStart_ = e.colStart();
    E().coroExceptionColLen_ = e.colLen();
    hf->result = e.value();
    // Record the fault on the coroutine handle itself: a DONE coroutine that
    // died from an uncaught exception must rethrow on EVERY .result access
    // (idempotent) instead of handing out the raw stored exception value.
    hf->faulted = true;
    if (hf->onComplete) {
      // Spawned child (native completion observer): the slice-end
      // exceptionHit branch delivers the fault via onComplete(faulted=true)
      // and the post-restore rethrow is suppressed - otherwise a legacy
      // assist-loop rethrow kills the process and a parallel worker's
      // sliceNoObserver early return skips onComplete entirely.
      faultContained = true;
    }
    {
      const std::string kCoroFaultPrefix = "unhandled exception in coroutine: ";
      const std::string &rawMsg = E().coroExceptionMsg_;
      hf->faultMessage =
        (rawMsg.size() >= kCoroFaultPrefix.size() && rawMsg.compare(0, kCoroFaultPrefix.size(), kCoroFaultPrefix) == 0)
          ? rawMsg
          : kCoroFaultPrefix + rawMsg;
      hf->faultClassName = !E().coroExceptionClassName_.empty() ? E().coroExceptionClassName_ : "RuntimeError";
      hf->faultFilename = caughtFilename;
      hf->faultLineno = E().coroExceptionLineno_;
      hf->faultColStart = E().coroExceptionColStart_;
      hf->faultColLen = E().coroExceptionColLen_;
      hf->faultExtAttrs = E().coroExceptionExtAttrs_;
      // Fault-chain exemption: this fault IS a wait-cycle detection (or its
      // re-delivery along an observation chain). The cycle is a deterministic
      // program bug whose error is already in flight through the member
      // chains - counting every member's echo would fire a spurious deferred
      // fatal even though a real observer received the error. Exempt the
      // whole chain from the unobserved accounting; residual all-parked
      // hangs are covered by the deadlock detection instead.
      if (e.isCoroFaultRedelivery()) {
        hf->faultExemptUnobserved.store(true, std::memory_order_release);
      }
    }
    if (e.isRuntimeError()) {
      E().coroExceptionValue_ = e.value();
    } else {
      // User-thrown value - the thrown Slot is the exception's value
      E().coroExceptionValue_ = e.value();
    }
  } catch (const std::bad_alloc &ba) {
    // A native allocation failure escaping the dispatch loses every pointer
    // to the site once it unwinds to the worker's top-level fatal (the
    // coroutine stack is still swapped into the executor there, but the
    // failing instruction's identity is not recoverable). Capture the live
    // executor state here - the current frame's code+pc is the exact
    // throwing instruction - then rethrow so the fatal path keeps its shape.
    std::fprintf(stderr, "[BADALLOC-SITE] what=%s coroId=%llu state=%d\n", ba.what(), (unsigned long long)hf->logCoroId,
                 (int)hf->state);
    std::fprintf(stderr, "[BADALLOC-SITE] frameDepth=%zu frameStack size=%zu cap=%zu data=%p\n", E().frameDepth_,
                 E().frameStack_.size(), E().frameStack_.capacity(), reinterpret_cast<void *>(E().frameStack_.data()));
    if (E().frame_ != nullptr && E().frameDepth_ > 0) {
      const char *nm = CodeNameForDump(E().frame_->code);
      std::fprintf(stderr, "[BADALLOC-SITE] current pc=%zu code=%zu %s\n", static_cast<size_t>(E().frame_->pc),
                   E().frame_->code, nm != nullptr ? nm : "?");
      // Call-sequence underflows show up as a caller operand stack shorter
      // than the call's arg count: dump the top two frames' SlotStack
      // internals (size/cap/data) to separate "stack drained short" from
      // "capacity fields clobbered".
      for (size_t fi = E().frameDepth_; fi > 0 && E().frameDepth_ - fi < 2; --fi) {
        const Frame &fr = E().frameStack_[fi - 1];
        const char *nm3 = CodeNameForDump(fr.code);
        std::fprintf(stderr, "[BADALLOC-SITE] stack frame[%zu] pc=%zu code=%zu %s slots{size=%zu cap=%zu buf=%p}\n",
                     fi - 1, static_cast<size_t>(fr.pc), fr.code, nm3 != nullptr ? nm3 : "?", fr.slots.Size(),
                     fr.slots.Capacity(), reinterpret_cast<const void *>(fr.slots.Data()));
      }
    }
    for (size_t fi = E().frameDepth_; fi > 0 && E().frameDepth_ - fi < 8; --fi) {
      const Frame &fr = E().frameStack_[fi - 1];
      const char *nm2 = CodeNameForDump(fr.code);
      std::fprintf(stderr, "[BADALLOC-SITE] frame pc=%zu code=%zu %s\n", fr.pc, fr.code, nm2 != nullptr ? nm2 : "?");
    }
    std::fflush(stderr);
    throw;
  }

  // Propagate modified global variables from coroutine root frame back to the
  // sync partner's module frame. syncPartner was resolved at slice start and
  // stays valid for the whole slice (savedStack is never resized mid-slice;
  // mainCoro_->stack only changes when main's own slice starts/ends): it is
  // the parent's live frame when main is blocked mid-slice, and main's live
  // frame in mainCoro_->stack when main is parked (WAITING/SUSPENDED) - in
  // the parked regime the old savedStack[0] target was a discarded shell, so
  // every extern write evaporated at slice end.
  // Parallel runtime: the partner copy is disabled. Module globals shared
  // with coroutines go through upvalue cells that point directly at the
  // owning module frame's storage (shared medium, racy by the documented
  // Go-like contract); attr-backed globals serialize via globalVarsMutex_.
  if (!mnParallel_ && syncPartner != nullptr && !E().frameStack_.empty() && E().frameStack_[0].type == CodeModule) {
    auto &coroVars = E().frameStack_[0].vars;
    auto &mainVars = syncPartner->vars;
    // Dirty-write propagation only: every slot of the coro root holds the
    // spawn-time copy of the module frame, so a full pass would clobber the
    // main coroutine's interim updates with stale values (module-level
    // counters reset mid-run). Writes land in syncedVarWrites_ via
    // StoreLocal/StoreGlobal; dedup with a sorted copy - per-var write
    // counts per slice are small.
    if (!E().syncedVarWrites_.empty()) {
      std::vector<ssize_t> writes = E().syncedVarWrites_;
      std::sort(writes.begin(), writes.end());
      writes.erase(std::unique(writes.begin(), writes.end()), writes.end());
      for (ssize_t idx : writes) {
        if (idx < 0 || idx >= static_cast<ssize_t>(coroVars.size()) || idx >= static_cast<ssize_t>(mainVars.size())) {
          continue;
        }
        if (coroVars[idx].Type() != SlotInvalid && coroVars[idx].Type() != SlotEnd) {
          mainVars[idx] = coroVars[idx];
        }
      }
    }
    E().syncedVarWrites_.clear();
  }

  // Release any instruction-scoped temp roots before the stack swap: the
  // parked frames carry their own roots and the deferral list belongs to
  // this slice's C++ frame only.
  GcCollector::instance().DrainDeferredTempRoots();
  // Save coroutine stack before restoring main
  if (exceptionHit) {
    // Open the DONE-path ownership window (see HeapFrame::sliceFinishing)
    // BEFORE the DONE publish: a cross-thread finisher that observes DONE
    // must also observe the open window, otherwise it could run the
    // ownership unref and free the frame under the remaining DONE-path
    // writes below. The window closes at the end of this path.
    hf->sliceFinishing.store(true, std::memory_order_release);
    hf->ForceState(CORO_DONE);
    E().frameStack_.clear();
    // The coroutine stack stays swapped-out (empty): keep the (stack, depth)
    // pair self-consistent so a late slice attempt on the finished frame is
    // readable as DONE, not as a double-run signature. Reset the executor's
    // cached frame pointers too: they point INTO the cleared stack, and any
    // GcUnref between here and Run()'s return (teardown, RecordRefOp's frame
    // stamp) would read the vector's poisoned capacity region.
    E().frameDepth_ = 0;
    E().frame_ = nullptr;
    hf->stackDepth = 0;
    // The frame will never re-arm its wait slot: drop any staged early wake
    // (and its pin) so the entry cannot dangle or alias a reused frame.
    SweepEarlyWakes(hf);
    if (hf->onComplete) {
      GcGuard onCompleteGuard;
      // The native completion callback observes the fault (it decides how to
      // surface it, e.g. an HTTP 500 response), so the unobserved-fault
      // deferred fatal must not fire for this coroutine at teardown.
      hf->scopeObserved.store(true, std::memory_order_release);
      Slot resultCopy = hf->result;
      // The completion observer runs with no ALang frame to receive an
      // error (the coroutine is already DONE): a native observer throwing
      // is reported loudly and must not escape into the scheduler or
      // terminate the process. The hook is cleared either way so a broken
      // observer cannot be re-entered.
      try {
        hf->onComplete(resultCopy, true);
      } catch (const std::exception &e) {
        std::fprintf(stderr, "[FATAL] coroutine completion callback failed: %s\n", e.what());
      } catch (...) {
        std::fprintf(stderr, "[FATAL] coroutine completion callback failed: unknown error\n");
      }
      hf->onComplete = nullptr;
    }
    // Close the ownership window: the frame is fully written; finishers may
    // proceed (the runner's own post-slice FinishCoro included).
    hf->sliceFinishing.store(false, std::memory_order_release);
  } else if (E().frameDepth_ == 0 ||
             (E().frameDepth_ == 1 && E().frameStack_[0].type == CodeModule && E().frameStack_[0].instsCount == 0)) {
    // DONE also when the only frame left is a coroutine root shell (CodeModule
    // with instsCount=0 by design): the function frame returned and
    // InstReturnVal pushed its result onto the shell's operand stack. Seeing
    // the shell top at slice end means the slice ended on a deadline/budget
    // break before the recycle path could pop it - complete here instead of
    // re-parking: the next dispatch would run a zero-instruction slice on the
    // shell (and bust the frame-code invariant, which requires instsCount to
    // equal the code entry's real instruction count), and the coro would be
    // re-driven forever by its waiters without ever reaching DONE.
    if (!E().frameStack_.empty() && !E().frameStack_[0].slots.Empty()) {
      hf->result = std::move(E().frameStack_[0].slots.Back());
    }
    // Open the DONE-path ownership window before the DONE publish - same
    // contract as the fault path above.
    hf->sliceFinishing.store(true, std::memory_order_release);
    hf->ForceState(CORO_DONE);
    // Honest cancel delivery: a cancel() that landed after the body finished
    // computing but before DONE would otherwise never inject (no dispatch
    // point remains) while cancel() already returned true - the caller would
    // see a delivered result despite the cancellation. Discard the result
    // and record the fault: cancel()==true guarantees an observable
    // CancelledError, exactly like the mid-body injection contract.
    if (hf->cancelRequested.exchange(false, std::memory_order_acq_rel)) {
      hf->result = Slot::Void();
      hf->faulted = true;
      hf->faultMessage = "coroutine cancelled";
      hf->faultClassName = "CancelledError";
    }
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] slice-end DONE(depth0) hf=%p id=%llu resultType=%d\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)hf->result.Type());
    }
    E().frameStack_.clear();
    // The coroutine stack stays swapped-out (empty): keep the (stack, depth)
    // pair self-consistent so a late slice attempt on the finished frame is
    // readable as DONE, not as a double-run signature. Reset the cached
    // frame pointers (they point into the cleared stack - see the fault
    // path above).
    E().frameDepth_ = 0;
    E().frame_ = nullptr;
    hf->stackDepth = 0;
    // Same as the fault path: a completed frame never re-arms its wait slot,
    // so staged early wakes for it are dropped and unpinned.
    SweepEarlyWakes(hf);
    if (hf->onComplete) {
      GcGuard onCompleteGuard;
      Slot resultCopy = hf->result;
      // Same containment as the fault path above: no ALang frame exists at
      // coroutine completion, so an escaping observer exception is reported
      // and contained instead of terminating the process.
      try {
        hf->onComplete(resultCopy, false);
      } catch (const std::exception &e) {
        std::fprintf(stderr, "[FATAL] coroutine completion callback failed: %s\n", e.what());
      } catch (...) {
        std::fprintf(stderr, "[FATAL] coroutine completion callback failed: unknown error\n");
      }
      hf->onComplete = nullptr;
    }
    // Close the ownership window (same contract as the fault path above).
    hf->sliceFinishing.store(false, std::memory_order_release);
  } else {
    // Swap E().frameStack_ directly into hf->stack - avoids frame-by-frame copy
    // and redundant clear()+resize(32) that destroys+recreates 30 empty frames.
    if (memdbg::MemDebugOn() && E().frameDepth_ > 0) {
      hf->suspendPc = E().frameStack_[E().frameDepth_ - 1].pc;
      hf->suspendCode = E().frameStack_[E().frameDepth_ - 1].code;
    }
    if (frameTraceOn) {
      auto &trec = E().frameRec_[E().frameRecIdx_ & (VMExec::kFrameRecSize - 1)];
      trec.coroId = static_cast<uint32_t>(hf->logCoroId);
      trec.pc = static_cast<uint32_t>(hf->suspendPc);
      trec.slotsDepth = 0;
      trec.frameDepth = static_cast<uint32_t>(E().frameDepth_);
      trec.inst = 0xFFFFFFF0u;  // slice suspend boundary
      trec.code = static_cast<uint32_t>(hf->suspendCode);
      trec.worker = static_cast<uint32_t>(E().schedWorkerId_);
      trec.auxPc = static_cast<uint32_t>(E().frameStack_[E().frameDepth_ - 1].pc);
      trec.auxCode = static_cast<uint32_t>(E().frameStack_[E().frameDepth_ - 1].code);
      ++E().frameRecIdx_;
    }
    E().frameStack_.swap(hf->stack);
    hf->stackDepth = E().frameDepth_;
    // Park-time residue sweep. Frames above stackDepth are dead (PopFrame
    // rewinds the depth without clearing the vector entries - reuse design),
    // but freezing them into the parked stack would pin their references
    // across park/resume cycles (the mark walk visits every hf->stack frame)
    // and make the resume-side stale-frame audit re-detect the same residue
    // every cycle. Clear them here so a parked stack is always exactly its
    // live region; the resume-side audit below must stay silent.
    for (size_t di = hf->stackDepth; di < hf->stack.size(); ++di) {
      ClearDeadFrame(hf->stack[di]);
    }
    // The executor holds no frames while parked: they moved into hf->stack
    // (walked there by the mark). Null the cached pointers so no GcUnref in
    // the post-swap window (SweepEarlyWakes, drain, teardown) reads a frame
    // slot that is now outside frameStack_'s size (container-overflow).
    E().frameDepth_ = 0;
    E().frame_ = nullptr;
    hf->openUpvalues = E().openUpvalues_;
    // Refcount the chain split: upvalues that REMAIN in the caller's
    // restored chain (savedOpenUpvalues) are now held by two chains - the
    // parked frame's and the caller's. Without this retain, the caller's
    // pop-time close releases the only reference while the parked frame's
    // chain still points at the upvalue; the reaper then frees it and the
    // next mark walks the dangling pointer (heap-use-after-free in
    // MarkProcessOne). Upvalues created during THIS slice are held only by
    // the parked chain - their creation retain already covers it.
    for (Upvalue *uv = hf->openUpvalues; uv != nullptr; uv = uv->next) {
      for (Upvalue *saved = savedOpenUpvalues; saved != nullptr; saved = saved->next) {
        if (saved == uv) {
          uv->retain();
          break;
        }
      }
    }
    hf->sliceActive.store(false, std::memory_order_release);
    hf->sliceOwner.store(nullptr, std::memory_order_release);
    // Ensure hf->stack has pre-allocated capacity for next slice
    if (hf->stack.size() < 32) {
      hf->stack.resize(32);
    }
    // Persist exception handlers for continuation in next slice
    hf->exceptionHandlers = std::move(E().exceptionHandlers_);
    // Persist thrown value (bare rethrow) for continuation in next slice
    hf->thrownValue = std::move(E().thrownValue_);
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] slice-end hf=%p id=%llu state=%d depth=%zu tid=%s\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)hf->state, hf->stackDepth, GetTidStr().c_str());
    }
    if (hf->state != CORO_WAITING) {
      hf->ForceState(CORO_SUSPENDED);
    }
    // Park teardown flush: the stack is saved back into hf->stack, so a
    // wakeup deferred by CoroUnblock (arrived during this teardown) can now
    // safely be enqueued. Clearing parkTeardown BEFORE taking deferredWake
    // pairs with the waker's publish-then-check (Dekker handshake): at most
    // one side observes the flag and enqueues, so a wakeup can neither be
    // lost nor double-enqueued. Generators stay driver-owned - never queued.
    hf->parkTeardown.store(false, std::memory_order_seq_cst);
    if (hf->deferredWake.exchange(false, std::memory_order_seq_cst) && !hf->isGenerator) {
      // The deferred wake's WAITING->READY transition belongs HERE - after
      // the stack swap-back - so a claimer can never enter against a
      // parked-out stack (see CoroUnblock's teardown deferral). A waker that
      // re-checked and fell through to the inline path loses this CAS;
      // EnqueueRunnable's queue dedup absorbs the resulting double push.
      hf->TryTransition(CORO_WAITING, CORO_READY);
      EnqueueRunnable(hf);
    }
    // Replay an early wake staged while this coroutine was still executing
    // the call that parked here (arm-then-park race): the wait slot is
    // observable now, so deliver through the normal path. Module waits match
    // by context identity; internal waits (null context) match by shape - a
    // coroutine holds exactly one wait slot, so a staged context-less wake
    // pairs with the context-less park.
    {
      memdbg::NativeRefSiteGuard siteGuard(memdbg::NativeRefSite::CoroLifeCycle);
      bool hasStaged = false;
      void *stagedCtx = nullptr;
      {
        std::lock_guard<std::mutex> lk(earlyWakeMutex_);
        // Snapshot the pending wait context under the registry lock (nested
        // inside earlyWakeMutex_ - the documented order): the pair and the
        // entry dereference pair with CoroUnblock's unwrap+delete under
        // parkedCorosMutex_. Reading the pair under earlyWakeMutex_ alone
        // raced a concurrent CoroUnblock's delete (use-after-free read).
        void *pendingCtx = SnapshotNativeWaitContext(hf);
        for (size_t i = 0; i < earlyWakes_.size(); ++i) {
          if (earlyWakes_[i].first != hf) {
            continue;
          }
          if (earlyWakes_[i].second != pendingCtx) {
            continue;
          }
          stagedCtx = earlyWakes_[i].second;
          earlyWakes_[i] = earlyWakes_.back();
          earlyWakes_.pop_back();
          GcUnref(reinterpret_cast<GcHeader *>(hf));
          hasStaged = true;
          break;
        }
      }
      if (hasStaged) {
        if (CoroTraceEnabled()) {
          std::fprintf(stderr, "[COROTRACE] teardown-replay hf=%p id=%llu ctx=%p\n", (void *)hf,
                       (unsigned long long)hf->logCoroId, stagedCtx);
        }
        CoroUnblock(hf, stagedCtx);
      }
    }
  }

  // Restore main VM. The caller's coro tracking resumes: a nested slice
  // (assist loop, generator drive) must leave currentCoro_ pointing at the
  // observing coroutine, not null.
  E().currentCoro_ = savedSliceCoro;
  ::lang::log::SetCoroutineId(0);
  E().coroSavedStack_ = nullptr;  // Clear GC visibility pointer first
  E().frameStack_.swap(savedStack);
  E().frameDepth_ = savedDepth;
  E().frame_ = nullptr;
  E().moduleReturnedFlag_ = savedModuleReturned;
  E().openUpvalues_ = savedOpenUpvalues;
  E().exceptionHandlers_ = std::move(savedExceptionHandlers);
  E().thrownValue_ = std::move(savedThrownValue);
  E().inlineCache_ = std::move(savedInlineCache);
  E().storeCache_ = std::move(savedStoreCache);
  // Restore the enclosing slice's time-slice state (armed deadline and
  // blown marker) before any exit path below - the exceptionHit rethrow and
  // the normal return both leave this function here.
  E().sliceDeadline_ = savedSliceDeadline;
  E().coroDeadlineBlown_ = savedDeadlineBlown;
  E().sliceDeadlineHit_ = savedDeadlineHit;
  if (E().frameDepth_ > 0) {
    E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
    E().AnchorIP();
  }

  if (exceptionHit) {
    E().coroYieldRequested_ = false;
    if (faultContained) {
      // The native completion observer already consumed this fault; the
      // coroutine is DONE and its handle must not rethrow the fault again.
      return instCount;
    }
    // Avoid duplicating the "unhandled exception in coroutine: " prefix
    // when re-throwing from a nested coroutine error.
    // Use saved coroutine exception info (filename/lineno/col) - by this point
    // the main VM frame has been restored and GetCurrentXxx() would return main state.
    const std::string kCoroErrPrefix = "unhandled exception in coroutine: ";
    const std::string &msg = E().coroExceptionMsg_;
    std::string fullMsg = msg;
    if (msg.size() < kCoroErrPrefix.size() || msg.compare(0, kCoroErrPrefix.size(), kCoroErrPrefix) != 0) {
      fullMsg = kCoroErrPrefix + msg;
    }
    // Carry the original thrown value when it is a typed exception slot
    // (for `throw Exception("...")` this preserves className/message/ext
    // attrs). Raw thrown values (e.g. `throw "str"`) stay Void so the
    // catcher's conversion still rebuilds them as RuntimeError with the
    // coroutine prefix - that is the pinned .result contract.
    // Two contexts KEEP the value slot in every runtime: generator bodies
    // (the body's ORIGINAL exception rethrows from next(), and
    // the repeat-next rebuild reconstructs the same shape) and the MAIN
    // coroutine (its slice rethrow unwinds to Run(), whose uncaught report
    // renders the original throw shape from the slot). Plain
    // sub-coroutines use the wrapped RuntimeError form in both runtimes
    // (uniform catch contract; the divergence issue's authoritative form).
    const Slot &rethrowValue = (E().coroExceptionValue_.Type() == SlotException && (hf->isGenerator || hf == mainCoro_))
                                 ? E().coroExceptionValue_
                                 : Slot::Void();
    RuntimeError rethrowed(fullMsg, caughtFilename, E().coroExceptionLineno_, E().coroExceptionColStart_,
                           E().coroExceptionColLen_, rethrowValue);
    // Preserve the original Exception subclass name (e.g. SystemExit) so the
    // outer Run() can detect it and convert to a process exit instead of an
    // error report.
    if (!E().coroExceptionClassName_.empty()) {
      rethrowed.setClassName(E().coroExceptionClassName_);
    } else if (rethrowValue.Type() != SlotVoid && rethrowValue.Type() != SlotException) {
      // Raw user-thrown value: keep the value's own type name so the
      // top-level report never launders it into "RuntimeError".
      rethrowed.setClassName(GetSlotTypeStr(rethrowValue));
    } else {
      // Root Exception instances throw with an empty class name; keep that so
      // the report renders the no-class-segment form.
      rethrowed.setClassName("");
    }
    // Preserve extended attributes (e.g. SystemExit .code) so the outer Run()
    // can exit with the requested code instead of defaulting to 0.
    for (const auto &kv : E().coroExceptionExtAttrs_) {
      rethrowed.setExtAttr(kv.first, kv.second);
    }
    // Stamp the faulting coroutine's call chain: the rethrow unwinds into the
    // driver's dispatch (the frames were restored there), so without the
    // stamp the observer's handler search would record the observation site
    // instead of the faulting frames.
    if (hf->faultStack.frameCount != 0) {
      rethrowed.setCapturedFrames(hf->faultStack);
    }
    // Worker top-level slices have no observer on this thread: the fault is
    // already recorded on the coroutine (faulted/faultMessage) and reaches
    // the observer through .result instead. Rethrowing here would unwind
    // into MnWorkerLoop (no handler) and terminate the process.
    if (hf->onComplete) {
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] fault-class hf=%p id=%llu -> onComplete-contain\n", (void *)hf,
                     (unsigned long long)hf->logCoroId);
      }
      // Spawned child (native completion observer): contain the fault here.
      // The slice-end exceptionHit branch below delivers it via
      // onComplete(result, faulted=true) - e.g. an HTTP 500 response - so it
      // must neither rethrow (legacy: kills the process from the assist
      // loop) nor take the sliceNoObserver early return (parallel: skips
      // onComplete and records an unobserved fault).
      faultContained = true;
    } else if (E().sliceNoObserver_) {
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] fault-class hf=%p id=%llu -> sliceNoObserver return\n", (void *)hf,
                     (unsigned long long)hf->logCoroId);
      }
      DumpFrameTrace("sliceNoObserver-contain");
      E().coroYieldRequested_ = savedYieldRequested;
      return instCount;
    } else if (E().observerDriveTarget_ != hf) {
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] fault-class hf=%p id=%llu -> pump-contain drive=%p\n", (void *)hf,
                     (unsigned long long)hf->logCoroId, (void *)E().observerDriveTarget_);
      }
      // Pump-run slice (main-thread round-robin, not an observation drive):
      // the legacy runtime used to rethrow here, which killed the process
      // even though an observer existed and would have caught the fault at
      // its .result - a position-sensitive fatal (stress scheduling changed
      // which pump ran the faulting slice). Contain the fault on the handle
      // instead and apply the deferred-fatal accounting when nobody is
      // registered to observe it; an observer's later .result/.wait
      // delivers it catchably (uniform with the parallel runtime).
      bool hasWaiter = false;
      if (sched_ != nullptr) {
        std::lock_guard<std::mutex> lock(sched_->mu_);
        hasWaiter = !hf->resultWaiters.empty();
      } else {
        // Single-worker runtime: waitAny observers register here too
        // (single-threaded heap, no lock); counting their faulting target
        // as unobserved would fire a spurious deferred fatal at exit.
        hasWaiter = !hf->resultWaiters.empty();
      }
      if (!hasWaiter && !hf->scopeObserved.load(std::memory_order_acquire) &&
          !hf->faultExemptUnobserved.load(std::memory_order_acquire)) {
        MarkUnobservedFault(hf);
      }
      E().coroYieldRequested_ = savedYieldRequested;
      return instCount;
    } else {
      if (CoroTraceEnabled()) {
        std::fprintf(stderr,
                     "[COROTRACE] fault-class hf=%p id=%llu -> RETHROW "
                     "drive=%p main=%d gen=%d tid=%s\n",
                     (void *)hf, (unsigned long long)hf->logCoroId, (void *)E().observerDriveTarget_,
                     (int)(hf == mainCoro_), (int)hf->isGenerator, GetTidStr().c_str());
      }
      // The observer is receiving the fault right here (this slice is its
      // observation drive): the delivery itself is the observation, so the
      // unified DONE bookkeeping must not count this fault as unobserved
      // afterwards (the frame typically outlives the drive - a legacy-sweep
      // FinishCoro runs later).
      hf->faultExemptUnobserved.store(true, std::memory_order_release);
      // Primitive-state teardown BEFORE the rethrow (see
      // FinishCoroTeardownOnly): the observer receives the fault by
      // unwinding out of the drive loop, which skips the normal post-drive
      // completion path. Main and generator frames stay out: their dispatch
      // persists beyond this slice. The full FinishCoro (ownership releases,
      // waiter wake) stays at the queue sweep.
      if (hf != mainCoro_ && !hf->isGenerator) {
        FinishCoroTeardownOnly(hf);
      }
      throw rethrowed;
    }
  }

  // Restore the caller's yield flag so sibling coroutine slices cannot leak
  // their yield requests into the enclosing slice's dispatch loop.
  E().coroYieldRequested_ = savedYieldRequested;

  return instCount;
}

bool VM::JitTickShouldYield() {
  // SysMon dispatch tick: compiled traces bypass the interpreter loops, so
  // the back-edge tick is the trace executor's liveness proof (the retake
  // scan must not mistake a computing trace for a native call).
  E().dispatchTick_.fetch_add(1, std::memory_order_relaxed);
  // Pending GC safepoint: leave the trace so the enclosing dispatch loop's
  // cadence check can park this executor at the barrier (a trace's operand
  // state is only GC-safe once the interpreter frame is restored). Same
  // exit shape as the deadline paths below.
  if (sched_ != nullptr && sched_->gcPendingFlag_.load(std::memory_order_acquire)) {
    E().coroYieldRequested_ = true;
    return true;
  }
  // Async preemption (SIGURG -> TLS flag): a cross-thread preemption request
  // ends the trace at this back-edge - the trace-level preemption response
  // point (the interpreter's is the 64-instruction slice-cadence check).
  if (ConsumeThreadAsyncPreempt()) {
    E().coroYieldRequested_ = true;
    return true;
  }
  // A nested native callback overstayed the slice deadline (marked by the
  // nested dispatch loop) - yield at the next trace back-edge tick.
  if (E().coroDeadlineBlown_) {
    E().coroYieldRequested_ = true;
    return true;
  }
  // Wall-time budget of the enclosing slice exhausted. When no slice is
  // armed (main-code dispatch loops) the deadline stays at the default epoch
  // and traces keep their current unbounded behavior - main code has no
  // scheduler pumping siblings today (unchanged semantics).
  if (E().sliceDeadline_ != std::chrono::steady_clock::time_point{} &&
      std::chrono::steady_clock::now() >= E().sliceDeadline_) {
    E().coroYieldRequested_ = true;
    return true;
  }
  return false;
}

}  // namespace vm
}  // namespace lang
