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

#ifndef __VM_CORO_TYPES_H__
#define __VM_CORO_TYPES_H__

// Coroutine and frame types extracted from vm.h: CoroState, the
// upvalue/capture machinery, call Frame, ExceptionHandler, the
// HeapFrame coroutine object and the internal control-flow signals.

#include "vm/slot.h"
#include "vm/exceptions.h"
#include "vm/value_types.h"
#include "vm/gc.h"
#include "compiler/compiler.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <thread>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace lang {
namespace vm {

using namespace compiler;  // Frame spells CodeType/InstCall unqualified

// ========== Coroutine types ==========

enum CoroState {
  CORO_READY,      // Runnable - waiting to be scheduled (newly created or resumed after yield)
  CORO_RUNNING,    // Currently executing instructions (set by RunCoroSlice, cleared on yield)
  CORO_SUSPENDED,  // Cooperative yield - paused via `co yield` or intrinsic yield, resumes on next scheduler tick
  CORO_WAITING,    // I/O blocked - waiting for external event (CoroBlock), resumes via CoroUnblock callback
  CORO_DONE        // Finished execution - result available, awaiting cleanup
};

// Coroutine state names used by the coroutine/event-loop scheduling traces.
inline const char *CoroStateStr(CoroState s) {
  switch (s) {
    case lang::vm::CORO_READY:
      return "READY";
    case lang::vm::CORO_RUNNING:
      return "RUNNING";
    case lang::vm::CORO_SUSPENDED:
      return "SUSPENDED";
    case lang::vm::CORO_WAITING:
      return "WAITING";
    case lang::vm::CORO_DONE:
      return "DONE";
  }
  return "?";
}

struct ExceptionHandler {
  ssize_t catchPc;        // PC for catch/finally landing pad
  ssize_t catchVarIndex;  // Symbol index for catch variable (-1 = bare catch, -2 = finally handler)
  size_t stackDepth;      // Stack depth to restore on unwinding
  size_t frameDepth;      // Frame depth to restore on unwinding
  size_t codeIndex{0};    // Code index of the frame that pushed this handler (staleness check)
  bool isFinally{false};  // True if this is a finally handler (catchVarIndex == -2)
};

// Upvalue close-state machine (the concurrent close x read protocol):
// open = stackPtr aliases the owning frame's slot and heapValue is not yet
// published; closing = a close is in flight (stackPtr still valid,
// heapValue not yet written) - cross-thread readers drop their pin and
// wait for closed; closed = heapValue is the only live storage and
// stackPtr is (being) cleared after the publish.
inline constexpr uint8_t kUvOpen = 0;
inline constexpr uint8_t kUvClosing = 1;
inline constexpr uint8_t kUvClosed = 2;

struct Upvalue {
  Slot *stackPtr;  // Points to frame slot while frame is alive (open)
  Slot heapValue;  // Value copy after frame is destroyed (closed)
  // Close-state machine - see the kUv* constants. Atomic because closures
  // carrying the upvalue run on other scheduler threads while the owning
  // frame is popped (or GC-freed while parked) on this one.
  std::atomic<uint8_t> closeState{kUvOpen};
  // Open-branch reader pin count: InstLoadUpvalue/InstStoreUpvalue pin
  // before dereferencing stackPtr and drop the pin after copying; the
  // close's spin drains this count so a reader that saw open always reads
  // a still-valid frame slot.
  std::atomic<uint32_t> readers{0};
  Upvalue *next;                 // Linked list for E().openUpvalues_ management
  std::atomic<int> refcount{0};  // Number of references (E().openUpvalues_ chain + closures);
                                 // atomic: closures carrying the upvalue cross scheduler threads
  Upvalue *prevAll{nullptr};     // Intrusive list of all live upvalues (for GC tracing)
  Upvalue *nextAll{nullptr};     // Intrusive list of all live upvalues (for GC tracing)

  void retain() { refcount.fetch_add(1, std::memory_order_relaxed); }
  void release() {
    if (refcount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      // Mark for removal by the next GC sweep's upvalue-reaping pass. We do
      // not delete here because release() can be called from inside the GC
      // sweep itself (ClearChildSlots -> Slot::~Slot -> CallableExt::~ -> release),
      // and deleting now would invalidate the allUpvalues_ list mid-iteration.
      // The reaper in GcCollector::Collect removes and frees it.
      closeState.store(kUvClosed, std::memory_order_relaxed);  // ensure no longer traced via E().openUpvalues_ chain
      stackPtr = nullptr;
    }
  }

  // Concurrent-safe close: transition open -> closing (stops new
  // open-branch users), drain the pinned open-branch readers, materialize
  // heapValue from the (still valid) frame slot, publish closed, and only
  // then clear stackPtr. A reader that saw open dereferences stackPtr under
  // its pin, which this drain waits for; a reader that saw closing/closed
  // reads the published heapValue instead. A concurrent second close (the
  // ~HeapFrame path racing a pop-time close) waits for the publish instead
  // of racing the same writes.
  void CloseNow() {
    uint8_t expected = kUvOpen;
    if (!closeState.compare_exchange_strong(expected, kUvClosing, std::memory_order_acq_rel)) {
      while (closeState.load(std::memory_order_acquire) != kUvClosed) {
      }
      return;
    }
    while (readers.load(std::memory_order_acquire) != 0) {
    }
    heapValue = *stackPtr;
    closeState.store(kUvClosed, std::memory_order_release);
    stackPtr = nullptr;
  }
};

// Dedupe index for closure captures resolved from NON-frame storage (module
// or object attrs maps, FlatHashMap bucket slots). Cell upvalues snapshot the
// value at capture time and are shared by the sibling closures created during
// the same frame's execution; the map holds one retain per entry and releases
// it when destroyed (frame reuse or frame stack teardown). Closures keep their
// own retains, so surviving cells outlive the map. Keyed by interned name id:
// within one frame's execution every capture of a given free name resolves to
// the same nearest source, so name-keyed sharing matches the capture semantics.
struct FrameCaptureCells {
  std::unordered_map<uint32_t, Upvalue *> cells;
  ~FrameCaptureCells();
};

class UpvaluePool {
 public:
  // allUpvalues_ is a VM-global intrusive list: pushes come from EVERY worker
  // thread executing closure captures (FindOrCreateOpenUpvalue /
  // FindOrCreateCellUpvalue), while the reaper's unlink+delete walk runs on
  // the safepoint collector and ReleaseAllOpen runs at teardown. The list
  // linkage is therefore guarded by this mutex - the old unsynchronized push
  // raced the reaper whenever a mutator slipped past the safepoint barrier
  // mid-round (the native-wait-end shape), left a dangling nextAll, and the
  // next reap double-freed the node. NewUpvalue allocates outside the lock;
  // the reap deletes outside the lock (the ~Slot cascade runs GcUnref chains
  // that never re-enter the pool, but keeping the lock span to the linkage
  // keeps any future cascade re-entrancy deadlock-free).
  mutable std::mutex listMutex_;

  Upvalue *NewUpvalue() {
    auto *uv = new Upvalue();
    // Count toward the GC trigger: an upvalue allocation is a heap
    // allocation like any other, and closure-heavy programs must drive
    // rounds (a dead upvalue's captured value is only released by the
    // round's reap pass - a program that allocates closures but no slab
    // objects never fired a round before, so dropped closures pinned their
    // captures indefinitely).
    GcCollector::instance().OnAlloc();
    std::lock_guard<std::mutex> lock(listMutex_);
    // Link into allUpvalues_ head
    uv->nextAll = allUpvalues_;
    if (allUpvalues_ != nullptr) {
      allUpvalues_->prevAll = uv;
    }
    allUpvalues_ = uv;
    return uv;
  }

  Upvalue **NewUpvaluePtrArray(size_t count) {
    GcCollector::instance().OnAlloc();
    // Owned by the caller (CallableExt); deleted in ~CallableExt. Safe because
    // the call mechanism retains the closure in the callee frame's
    // retainedCallable field (see InstDoCall), so ~CallableExt cannot run while
    // E().frame_->upvalues references the array.
    return new Upvalue *[count]();
  }

  // Walk the all-upvalues list. Used by GcMarkRoots to trace captured values
  // held in closed upvalues, and by the reaper to free dead upvalues.
  template <typename F>
  void ForEachUpvalue(F fn) const {
    std::lock_guard<std::mutex> lock(listMutex_);
    for (Upvalue *uv = allUpvalues_; uv != nullptr; uv = uv->nextAll) {
      fn(uv);
    }
  }

  // Reap upvalues with refcount == 0. Called BEFORE the mark in the full
  // round body (scheduler's kFull branch): the closure root rule means a dead
  // upvalue's captured object is not a root and may be swept this round, so
  // the release must happen before the sweep frees anything. Also called from
  // the cycle round after its reclamation (no mark/sweep there - captured
  // objects stay rc-alive) and from the drain-only round at the barrier.
  void ReapDeadUpvalues() {
    std::vector<Upvalue *> dead;
    {
      std::lock_guard<std::mutex> lock(listMutex_);
      Upvalue *uv = allUpvalues_;
      while (uv != nullptr) {
        Upvalue *next = uv->nextAll;
        if (uv->refcount.load(std::memory_order_relaxed) == 0) {
          // Unlink from allUpvalues_
          if (uv->prevAll != nullptr) {
            uv->prevAll->nextAll = uv->nextAll;
          } else {
            allUpvalues_ = uv->nextAll;
          }
          if (uv->nextAll != nullptr) {
            uv->nextAll->prevAll = uv->prevAll;
          }
          dead.push_back(uv);
        }
        uv = next;
      }
    }
    // Delete (heapValue Slot destructor GcUnref's captured GC object) - two
    // phase so the cascade runs outside the linkage lock.
    for (Upvalue *uv : dead) {
      delete uv;
    }
  }

  // Release the E().openUpvalues_ chain's reference on each open upvalue.
  // Called from EmergencyReleaseAll / ~VM before the pool is destroyed.
  void ReleaseAllOpen() {
    // Two passes to avoid use-after-free on closure<->upvalue cycles
    // (self-recursion, mutual recursion): releasing a heapValue can cascade
    // (Slot release -> CallableExt::~ -> release on other upvalues), so first
    // release every heapValue while every upvalue is still alive, then delete
    // all upvalues in a second pass with empty heapValues. Called from ~VM
    // after GcCollector::ReleaseAll, so heapValues holding GC objects already
    // reference freed memory - use ReleaseAndClear (CallableExt/NativeFunc
    // only) rather than ~Slot to avoid GcUnref on freed objects. The linkage
    // lock spans both passes: the ReleaseAndClear cascade never re-enters the
    // pool (release() touches refcount/closeState only), so this cannot
    // self-deadlock, and the list is torn down atomically.
    std::lock_guard<std::mutex> lock(listMutex_);
    for (Upvalue *uv = allUpvalues_; uv != nullptr; uv = uv->nextAll) {
      Slot::ReleaseAndClear(uv->heapValue);
    }
    Upvalue *uv = allUpvalues_;
    while (uv != nullptr) {
      Upvalue *next = uv->nextAll;
      delete uv;
      uv = next;
    }
    allUpvalues_ = nullptr;
  }
  void Clear() { ReleaseAllOpen(); }

 private:
  Upvalue *allUpvalues_{nullptr};
};

struct Frame {
  CodeType type;
  size_t code;
  size_t pc{0};
  SlotStack slots;         // Slot stack (operand stack).
  std::vector<Slot> vars;  // Variables by offset.
  std::unique_ptr<std::unordered_map<std::string, Slot>> names;
  std::unique_ptr<std::unordered_map<std::string, ssize_t>> symbolIndex;
  // Capture cells for closures created while this frame executes and whose
  // free variables resolved to non-frame storage (attrs maps). See
  // FrameCaptureCells. Reset on frame reuse; surviving cells are kept alive
  // by the closures that reference them.
  std::unique_ptr<FrameCaptureCells> captureCells;
  Upvalue **upvalues{nullptr};  // Upvalue pointer array for closure variables
  Slot retainedCallable;        // Holds the callable slot alive for the callee frame's
                                // lifetime - InstDoCall pops the function slot from the
                                // caller's stack right after CallCode pushes the callee
                                // frame but before the callee runs; without this anchor,
                                // a temporary closure (e.g. step1(5)(10)) would be freed
                                // at that pop, leaving E().frame_->upvalues dangling.
  Slot traceLocalHook;          // Frame-local tracer returned by the trace hook: replaces
                                // the global hook for this frame's line/return/exception
                                // events only (a fresh call starts without one; reset on
                                // frame reuse). Traced as a root via ForEachFrameStackSlot.
  int lastDebugLineno{0};       // Per-frame line-change gate for debug breakpoints/steps:
                                // one debug event per line transition IN THIS FRAME. Global
                                // gating would re-arm on every callee return to the same
                                // source line (call sites reset the trace gate), so the
                                // state lives here; 0 = no line seen yet.
  Object *moduleObject{nullptr};
  bool returnModuleToCaller{false};
  bool cacheModule{false};
  // Hot-reload body re-run: a module-attribute store keeps the existing
  // value of a name the namespace already holds (existing state preserved;
  // functions/classes re-bound after retirement).
  bool reloadPreserveState{false};
  std::unique_ptr<std::unordered_map<std::string, Slot>> initializerOverrides;
  std::unique_ptr<std::unordered_set<std::string>> usedInitializerOverrides;
  const InstCall *instsBase{nullptr};  // Cached codes_[code].insts.data() for fast AnchorIP
  size_t instsCount{0};                // Cached codes_[code].insts.size()
  size_t numVars{0};                   // Cached codes_[code].symbols.size()
  size_t numArgs{0};                   // Cached codes_[code].argNames.size()
  // Self tail-call chain depth carried by this frame (InstTailCallSelf
  // reuses the frame instead of pushing one, so the frame-depth recursion
  // guard never sees the chain). Incremented per reuse, checked against the
  // AL_RECURSION_LIMIT budget, reset to zero by PushFrame on real calls.
  size_t tailCallDepth_{0};
  std::unique_ptr<std::vector<size_t>> returnStack;
  std::unique_ptr<std::vector<Slot>> savedVars;

  std::unordered_map<std::string, Slot> &Names() {
    if (names == nullptr) {
      names = std::make_unique<std::unordered_map<std::string, Slot>>();
    }
    return *names;
  }
  std::unordered_map<std::string, ssize_t> &SymbolIndex() {
    if (symbolIndex == nullptr) {
      symbolIndex = std::make_unique<std::unordered_map<std::string, ssize_t>>();
    }
    return *symbolIndex;
  }
  std::unordered_map<std::string, Slot> &InitializerOverrides() {
    if (initializerOverrides == nullptr) {
      initializerOverrides = std::make_unique<std::unordered_map<std::string, Slot>>();
    }
    return *initializerOverrides;
  }
  std::unordered_set<std::string> &UsedInitializerOverrides() {
    if (usedInitializerOverrides == nullptr) {
      usedInitializerOverrides = std::make_unique<std::unordered_set<std::string>>();
    }
    return *usedInitializerOverrides;
  }
  std::vector<size_t> &ReturnStack() {
    if (returnStack == nullptr) {
      returnStack = std::make_unique<std::vector<size_t>>();
    }
    return *returnStack;
  }
  std::vector<Slot> &SavedVars() {
    if (savedVars == nullptr) {
      savedVars = std::make_unique<std::vector<Slot>>();
    }
    return *savedVars;
  }
};

// Coroutine native-context wrapper: pairs a native module's opaque context
// pointer with the module's cleanup function. Stored in HeapFrame's
// coroNativeContext via the CoroBlockWithCleanup API. On VM shutdown,
// CleanupCoroNativeContexts walks the heap and invokes cleanup on each,
// freeing native state (e.g., timer/IO contexts) that would otherwise leak
// when a coroutine is abandoned in CORO_WAITING at process exit.
struct CoroNativeContextEntry {
  void *ctx{nullptr};
  // The api clone the module parked with (captured at Park time): the
  // release callbacks receive it back, the same capture rule the event-loop
  // callbacks follow. Clones are never freed, so the pointer stays valid at
  // shutdown.
  LangModuleApi *ownerApi{nullptr};
  void (*cleanup)(LangModuleApi *api, const LangParkInfo *info){nullptr};
  // Cancel-time release: the coroutine abandoned this park (the resume will
  // never come). Set via LangParkOpts::abandon. May run on any thread and
  // must not throw: the module cancels its wake sources (timers / fd
  // watchers) and drops the park's own reference. When null, the cancel
  // consume defers to the shutdown cleanup (the context stays alive - the
  // module could not safely release it mid-run).
  void (*abandon)(LangModuleApi *api, const LangParkInfo *info){nullptr};
};

// Pending stdout write of a coroutine parked on a full output buffer
// (cooperative stdout, see VM::WriteStdoutCooperative). Held in the parked
// coroutine's coroNativeContext so the re-executed instruction continues
// from where it stopped instead of duplicating output.
struct StdoutWriteState {
  std::string data;  // full payload
  size_t off{0};     // bytes already written
};

struct HeapFrame : public GcHeader {
  // Lifecycle state. Atomic: the wake path (CoroUnblock) claims the
  // WAITING->READY transition with a compare-exchange and the scheduler claim
  // (worker pop / coordinator pump) claims READY->RUNNING the same way, so a
  // second concurrent wake or claim loses the CAS instead of double-running
  // the frame. Reads compile through the implicit operator T(); only writes
  // need explicit .store().
  std::atomic<CoroState> state{CORO_READY};
  // Thread id for the trace lines (hashed to a stable 64-bit tag): the
  // mutex handoff ordering hunt needs "which worker observed which
  // transition" -- without the column the interleaving is ambiguous.
  static uint64_t TraceTid() { return static_cast<uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id())); }
  // Atomic lifecycle transitions. Return false when another thread won.
  bool TryTransition(CoroState from, CoroState to) {
    CoroState expected = from;
    bool ok = state.compare_exchange_strong(expected, to, std::memory_order_acq_rel);
    if (ok && CoroStateTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] trans hf=%p id=%llu tid=%llx %d->%d\n", (void *)this,
                   (unsigned long long)logCoroId, (unsigned long long)TraceTid(), (int)from, (int)to);
    }
    return ok;
  }
  void ForceState(CoroState to) {
    if (CoroStateTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] force hf=%p id=%llu tid=%llx ->%d\n", (void *)this,
                   (unsigned long long)logCoroId, (unsigned long long)TraceTid(), (int)to);
    }
    state.store(to, std::memory_order_release);
  }
  static bool CoroStateTraceEnabled() {
    static const bool on = std::getenv("AL_CO_STATE_TRACE") != nullptr;
    return on;
  }
  std::vector<Frame> stack;  // Complete call stack for this coroutine
  size_t stackDepth{0};      // Current frame depth into stack
  size_t retryPc{0};         // For I/O retry
  // Forensic resume-pc anchor (AL_MEM_DEBUG builds): the top frame's pc at
  // slice swap-out. A resume whose top-frame pc disagrees means the parked
  // frames were clobbered (or the swap restored a foreign frame set) - the
  // replay/skip face of the cross-frame slot corruption (a replayed destroy
  // is a double free; a skipped teardown leaves orphaned operands).
  size_t suspendPc{0};
  size_t suspendCode{0};
  Slot result;
  // Fault marker: set when the coroutine died from an uncaught exception. At
  // that point `result` carries the raw exception value and `faultMessage`
  // the pre-formatted rethrow message; every .result observation must rethrow
  // (idempotently) instead of returning the raw value. Never set on the
  // normal completion path.
  bool faulted{false};
  // Bare-yield park marker: set when a slice ends because the
  // coroutine itself executed `yield` (not when a slice budget preempted it),
  // cleared whenever the frame is dispatched again. The legacy round-robin
  // skips these in the pass that immediately follows a main-coroutine yield,
  // so the parked-at-yield observation is deterministic under cooperative
  // single-worker scheduling; every other pass dispatches them normally.
  bool yieldParked{false};
  // Steady-clock ms when the coroutine parked via its own bare `yield`. The
  // rotation keeps yield-parked coroutines frozen (they must observe
  // "suspended" until an observer drives them) with two releases:
  // the pump target being BLOCKED (the rotation is the only progress source,
  // e.g. a waitGroup worker yielding between increments) and a starvation
  // valve (coroutines parked longer than kYieldParkFreezeMs run again so
  // abandoned frames stay collectable and no yield-parked coroutine can be
  // starved into a wedged observation chain).
  int64_t yieldParkedAtMs{0};
  // Cancelled-park wake marker: CoroForceWake sets it when a cancel()
  // interrupts a primitive park (channel/wg/stdin/IO/mutex/native waits) -
  // the wake unwinds that park, so the next slice must deliver the
  // CancelledError at its first instruction, before the body's post-park
  // continuation runs. A cancel() on a suspended frame (yield-parked or
  // stress-preempted) sets only cancelRequested: its next slice defers the
  // delivery to the body's own cancellation point (the next bare `yield`,
  // inside the try the body wrapped around it), bounded to one extra slice.
  // Set BEFORE the WAITING->READY publish so a dispatcher that observes the
  // READY state also observes the marker.
  bool cancelWakePending{false};
  // The one-slice delivery deferral described above was already spent on
  // the cancel currently requested on this frame. A slice start used to
  // re-arm the deferral whenever no try region was active, so a body
  // without any try that never parks or yields (a plain busy loop) deferred
  // in every slice and never received its cancel. Reset by each new
  // cancel() request. Atomic like cancelRequested: the request is raised
  // on the caller's thread and spent on the frame's executing thread.
  std::atomic<bool> cancelDeferred{false};
  // Unobserved-fault accounting state shared by the mark paths (FinishCoro
  // DONE bookkeeping, pump-contain classify) and the consuming observation
  // (ThrowCoroFault). The two sides used to be plain flags read on
  // different threads: a worker marking a just-faulted frame could read
  // "not exempt" while the observing worker's ThrowCoroFault concurrently
  // read "not counted" - the mark landed, the consume never did, and a
  // fault the program caught still fired the deferred exit fatal. One CAS
  // word makes the pair exactly-once:
  //   0 = pending (no mark, no observation),
  //   1 = counted (marked unobserved; the next observation must consume),
  //   2 = settled (observed, or an observation claimed it before any mark).
  std::atomic<uint8_t> faultUnobservedState{0};
  // Exactly-once gate for the DONE bookkeeping (FinishCoro): the frame can
  // complete on several paths (worker pop, assist drive, legacy sweeps) and
  // any of them may run the teardown; the GcUnref and the unobserved-fault
  // accounting must each run exactly once. Atomic: concurrent completers
  // (two assist drivers racing the final slice) exchange for the win.
  std::atomic<bool> finishBookkeeping{false};
  // DONE-path ownership window: set by the completing slice at the DONE
  // transition, cleared at the end of the same DONE path. FinishCoro defers
  // while it reads true, so a cross-thread finisher (a duplicate queue entry
  // popped mid-DONE-path, a coordinator sweep) cannot run the ownership
  // unref and free the frame under the runner's remaining DONE-path writes
  // (the M:N stress use-after-poison on the stackDepth reset). The runner's
  // own post-slice FinishCoro runs after the window closed and proceeds
  // normally. Atomic: finishers read it cross-thread.
  std::atomic<bool> sliceFinishing{false};
  // Slice ownership: true while a runner holds this frame's stack swapped
  // into its own frameStack_. Set after the claim + swap, cleared after the
  // swap-back. The RunCoroSlice entry exemption (same-thread JIT nested
  // re-entry) checks this instead of the stale `currentCoro_ == hf` proxy  --
  // the currentCoro_ restore at slice end made the proxy fire on stale values,
  // bypassing the claim CAS and producing a real double-run under stress.
  std::atomic<bool> sliceActive{false};
  // Current-owner thread token (the address of a thread_local int, unique and
  // stable per thread): set together with sliceActive at claim, cleared at
  // swap-back. The same-thread re-entry exemption MUST also verify this -
  // sliceActive alone is hf-global, so a stale currentCoro_ on another thread
  // plus a flag set by the real owner's claim read as "same-thread re-entry"
  // and double-ran the coroutine (the cross-frame slot corruption family).
  std::atomic<void *> sliceOwner{nullptr};
  // Wait-cycle chain exemption: set when this fault is a cycle detection or
  // its re-delivery along an observation chain. Exempt faults never enter
  // the unobserved-fault accounting (every cycle member echoes the same
  // deterministic error; the all-parked residual is deadlock-detection
  // territory, not a lost-error report). Atomic: ThrowCoroFault sets it on
  // the observer's thread while the target's finish path reads it.
  std::atomic<bool> faultExemptUnobserved{false};
  std::string faultMessage;
  std::string faultClassName;  // Original Exception subclass ("" = plain RuntimeError)
  // Typed extension attributes recorded at fault time (SystemExit .code,
  // socket .errno, ...): ThrowCoroFault rebuilds them at the observer - the
  // frame's result slot does not carry them for raw typed throws (no value
  // slot), so the attrs must be persisted on the frame itself.
  std::unordered_map<std::string, ExceptionAttrValue> faultExtAttrs;
  // The faulting coroutine's ALang call chain, captured at the slice-boundary
  // fault record while the executor frames were still live. ThrowCoroFault
  // and ThrowGeneratorFault stamp it on the rethrown exception so the
  // observer's catch sees the faulting frames, not its own.
  ExceptionCallStack faultStack;
  // Saved native function context for I/O resume. Native functions always
  // park through CoroBlockWithCleanup/CoroBlockWithAbandon, so the void*
  // is wrapped in a heap-allocated CoroNativeContextEntry (ctx + cleanup)
  // and VM shutdown can dispatch the correct per-call cleanup. The wrapper
  // is owned by the VM; the cleanup callback itself is the native module's.
  // Atomics: wakers on different threads publish/consume the wait slot while
  // another worker may still be reading it (CoroUnblock read vs publish, and
  // the resuming slice's unwrap read vs a late wake's publish). The multi-field
  // unwrap dance stays serialized by parkedCorosMutex_; relaxed ordering keeps
  // the fast paths lock-free.
  std::atomic<void *> coroNativeContext{nullptr};
  std::atomic<bool> coroNativeContextWrapped{false};  // True when coroNativeContext points to a CoroNativeContextEntry
  bool coroResumingNative{false};                     // True when re-dispatching yielded native instruction
  // input(prompt) bookkeeping: the prompt is emitted before the intrinsic
  // can park on stdin, and the park rewinds the pc back to the instruction
  // start - the flag suppresses a second prompt emission on every wake
  // re-dispatch until the line is consumed.
  bool inputPromptDone{false};
  // Same contract for the readLine(prompt) form: flag lives until the line
  // (or EOF) is consumed, then resets so the next readLine prints again.
  bool readLinePromptDone{false};
  // Opaque channelSelect state (lang::vm::ChannelSelectState, defined in
  // vm.cc) while the coroutine is parked in channelSelect.
  void *selectState{nullptr};
  // Channel the coroutine is parked on (recv/send waiter registered), for
  // cancellation-time detach. Set by HandleChannelMethod's park paths.
  void *parkedChannel{nullptr};
  // Mutex / waitGroup the coroutine is parked on (waiter registered), for
  // cancellation-time detach. Set by the respective park paths.
  MutexData *mutexState{nullptr};  // Mutex park state while lock() blocks
  // Head of the intrusive list of mutexes this frame currently OWNS (see
  // MutexData::nextOwned): the dead-owner release walks it at cancel/DONE.
  MutexData *ownedMutexes{nullptr};
  void *parkedWg{nullptr};     // WaitGroup park state while wait() blocks
  void *wgWaitState{nullptr};  // Opaque vm::WgWaitState while a wg.wait() timeout timer is armed
  // Opaque vm::WaitAnyParkState while parked in a worker-context waitAny
  // (the multi-target result-wait park with its deadline timer).
  void *waitAnyState{nullptr};
  // True while this frame holds an entry in VM::nativeParkedCoros_. A native
  // wait (CoroBlock/CoroBlockWithCleanup) re-parks the SAME frame on every
  // call (e.g. a read loop), so the park registry must dedup on this flag or
  // the list grows by one duplicate per wait call and the exit-time prune
  // turns into a quadratic memmove storm.
  bool nativeParked{false};
  // True while a cancelled native park keeps its registry pin on purpose:
  // the module's late completion still holds the raw frame pointer, so the
  // frame must stay alive until that completion arrives (CoroUnblock's
  // reject path consumes the marker and drops the pin). Guarded by
  // parkedCorosMutex_ like nativeParked.
  bool nativeParkAbandoned{false};
  // Cooperative cancellation: set by c.cancel() from any thread; consumed at
  // the next slice start / native park resume (CancelledError). Atomic with
  // an exchange consume: a plain load-then-clear pair could drop a cancel
  // that lands between the two accesses.
  std::atomic<bool> cancelRequested{false};
  AtomicData *atomicData{nullptr};  // atomic() payload
  ScopeData *scopeData{nullptr};    // coScope() payload
  // Generator function frame (Code.isGenerator): created SUSPENDED by the
  // call site, advanced step-by-step by next()/for-in via DriveGeneratorStep.
  // Never enqueued in readyQueue_ - the scheduler does not own it.
  bool isGenerator{false};
  bool generatorYielded{false};  // Set by Inst_Yield (offset=1) so the step driver stops at the yield
  // Step-driver re-entrancy gate (Python's "generator already executing"):
  // two coroutines calling next()/for-in on one generator interleave slices
  // on the same frame and would both observe the same yielded value. The
  // driver claims the flag for the whole step and releases it on every exit.
  std::atomic<bool> generatorExecuting{false};
  std::vector<ExceptionHandler> exceptionHandlers;  // Persisted across coroutine slices
  Slot thrownValue;  // Exception value persisted across coroutine slices (for bare rethrow)
  // The raw thrown value (throw "str" / 42 / container) most recently caught
  // by THIS coroutine, with the call chain recorded when its exception
  // reached a handler search. traceback(e) matches the value by identity on
  // this frame, so the chain survives the coroutine's migration between
  // executors; the next raw-value catch in this coroutine replaces it.
  // Plain data except the value slot - traced like thrownValue in the GC
  // surfaces.
  Slot rawExceptionValue;
  ExceptionCallStack rawExceptionStack;
  bool rawExceptionStackValid{false};
  Upvalue *openUpvalues{nullptr};  // Open upvalue chain persisted across coroutine slices
  // Monotonic id for log-line C<id> tagging; lazily assigned on the first
  // RunCoroSlice entry. Stable per coroutine instance (unlike the object
  // address, which the GC may reuse for a later coroutine).
  uint64_t logCoroId{0};
  // True once the coroutine has entered RunCoroSlice at least once. The
  // scheduling id is assigned at creation (main is 1, spawns follow in
  // spawn order), so logCoroId no longer identifies a never-dispatched
  // frame; the cancel-before-first-dispatch deferral keys on this flag.
  bool dispatchedOnce{false};
  // Parallel-runtime result waiters: coroutines parked in RunCoroUntilDone
  // waiting for this one to reach CORO_DONE. Guarded by the scheduler mutex
  // (only touched in parallel mode); woken by FinishCoro.
  std::vector<HeapFrame *> resultWaiters;
  // Park teardown handshake (parallel runtime): a coroutine parked via
  // CoroBlock is INSIDE an active slice until the parking thread's slice-end
  // swap-back completes. CoroUnblock from another thread during that window
  // must NOT enqueue the coroutine (the resume slice would race the
  // teardown's stack save) - it defers via deferredWake, and the parking
  // thread flushes the enqueue after its own swap-back.
  std::atomic<bool> parkTeardown{false};
  std::atomic<bool> deferredWake{false};
  // Original throw position of a faulted coroutine (parallel runtime: the
  // observing thread rethrows with the THROWER's position, not its own).
  std::string faultFilename;
  ssize_t faultLineno{0};
  int faultColStart{0};
  int faultColLen{1};
  // Set at spawn time when the coroutine was handed to the parallel
  // scheduler: immutable afterwards, so any thread may read it without a
  // lock. Main-owned coroutines (mainCoro, exit-handler ephemerals) stay
  // false and are executed only on the main thread.
  bool schedOwned{false};
  // Queue-entry pin marker: true while one reference on this frame backs its
  // scheduler/ready-queue entry (or the running continuation after a pop).
  // CoroScheduler::Enqueue and the raw readyQueue_/pendingWakes_ pushes set
  // it together with that GcRef; FinishCoro's ownership GcUnref consumes it.
  // Relaxed atomics: writers are the scheduler lock holders and FinishCoro;
  // the flag only gates a GcRef, so a torn observation degrades to the
  // pre-existing sweep-cleanup behavior, never to a dangling queue entry.
  std::atomic<bool> queuePinned{false};
  // Native completion callback (parallel runtime): invoked exactly once at
  // CORO_DONE with the result slot, on the thread that ran the final slice.
  // 'faulted' is true when the coroutine ended with an uncaught exception -
  // the result slot is then meaningless. Cleared after invocation. Non-GC:
  // owns no heap references.
  std::function<void(Slot &, bool)> onComplete;
  // Executor id of the last runner (work-stealing affinity; -1 = none).
  // Written only by the runner between slices, read by schedulers under the
  // scheduler mutex.
  std::atomic<int> lastRunner{-1};
  // Observer pin (parallel runtime): when this coroutine registers in a
  // target's resultWaiters it also GcRefs the target and records it here.
  // The worker's FinishCoro may free the target the moment it completes -
  // without the pin an observer that parked (scope.result, .result on a
  // handle-less child) would read faultMessage/result from freed memory.
  // Released by ReleaseResultPin after the observer reads the outcome.
  HeapFrame *resultPinFor{nullptr};
  // Spawn-time closure anchor (co on a function expression): keeps the
  // spawned closure (and through it its captured upvalues) alive for the
  // coroutine's whole life - the spawn pops the temporary closure slot off
  // the operand stack, so without this anchor a parked coroutine's captured
  // variables could be reaped mid-wait. Cleared when the coroutine finishes.
  Slot retainedClosure;
  // Set by coScope.run: the scope is a registered observer of this child
  // (fail-fast delivers at wait), so its fault is never "unobserved" even
  // before sc.wait parks.
  std::atomic<bool> scopeObserved{false};
  HeapFrame();
  ~HeapFrame();

  // Leak-diagnosis counters (AL_FRAME_TRACE=1 prints create/destroy deltas
  // to stderr every 5000th construction). Namespace-scope storage in vm.cc.
  static std::atomic<uint64_t> traceCreated;
  static std::atomic<uint64_t> traceDestroyed;
};

template <>
struct GcTypeFor<lang::vm::HeapFrame> {
  static constexpr GcType value = GcType_HeapFrame;
};

// Result of consuming a line from the VM's input queue. kLine: `out` holds a
// complete line ready for the caller. kEof: the input stream is closed
// (feedInput(void) or real stdin EOF) and no bytes remain -- out is empty;
// callers map kEof to their EOF contract (readLine/input -> void, typed
// >:x slots -> EOFError). kBlock:
// no complete line is available - any partially-consumed single-character
// keystroke fragments were restored to the queue, and the caller should block
// (or, in non-coroutine context, read stdin directly).
enum class QueueLineResult { kLine, kEof, kBlock };

// Unwinds out of the current slice after a worker-side park (result wait):
// the coroutine state is already CORO_WAITING with a rewound pc; RunCoroSlice
// catches this and runs its normal save-state path so the instruction
// re-dispatches on wake. Internal control-flow signal, never escapes the VM.
struct CoroParkedSignal {};

}  // namespace vm
}  // namespace lang
#endif  // __VM_CORO_TYPES_H__
