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

#ifndef __VM_VM_H__
#define __VM_VM_H__

#include "common/platform.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#ifndef _WIN32
#include <pthread.h>
#endif
#ifndef _WIN32
#include <dlfcn.h>
#endif
#include <iomanip>
#include <map>
#include <limits>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <cstdio>
#include <functional>

#include "event_loop.h"
#include "api/lang_module.h"
#include "native/native_class.h"
#include "compiler/compiler.h"
#include "compiler/cache/bytecode_cache.h"
#include "ops/ops_name.h"
#ifndef SKIP_RUN_TENSOR
#include "runtime/executor.h"
#endif
#include "vm/intrinsic.h"

#include "vm/capability.h"
#include "vm/gc.h"
#include "vm/gc_collector.h"
#include "vm/flat_hash_map.h"
#include "vm/ordered_hash_map.h"
#include "vm/sysmon.h"
#ifdef _WIN32
#include "vm/stdin_bom.h"
#endif
#include "vm/slot.h"
#include "vm/exceptions.h"
#include "vm/value_types.h"
#include "vm/coro_types.h"
#include "vm/vm_exec.h"
#include "common/stable_vector.h"

namespace lang {
namespace vm {
class VM;
}  // namespace vm
namespace jit {
struct Trace;
struct TraceRecorder;
int64_t JitCallMethodRuntime(int64_t, int64_t, int64_t, int64_t, int32_t *, int64_t);
int64_t JitDelegateMethodDispatch(vm::VM *, uint32_t, int64_t, int64_t, int32_t *);
int64_t JitLoadGlobal(int64_t, int32_t *);
int64_t JitNewObject(int64_t, int64_t, int64_t, int32_t *);
void JitSideExitHandler(size_t, uint32_t, uint32_t, uint32_t);
}  // namespace jit

namespace vm {
using namespace compiler;

struct Upvalue;
class UpvaluePool;
struct Frame;
struct HeapFrame;
class SysMon;
// Test-only access seam: forward declaration. JitTestAccess is defined solely
// in unit tests (tests/ut/) to construct synthetic frames/codes and drive the
// JIT trace recorder without running the interpreter. No production use.
struct JitTestAccess;
// Test-only access seam: RecursiveAddSubTestAccess is defined solely in
// tests/ut/recursive_addsub to drive VM::TryRunRecursiveAddSub with synthetic
// Code objects (shape-match / wrap-semantics coverage). No production use.
struct RecursiveAddSubTestAccess;
// Test-only access seam: CoroSliceTestAccess is defined solely in
// tests/ut/coro_slice to drive the time-slice deadline state
// (E().sliceDeadline_ arming, E().coroDeadlineBlown_, E().sliceDeadlineHit_) and
// VM::JitTickShouldYield without running full scripts. No production use.
struct CoroSliceTestAccess;
// Test-only access seam: SafepointPoolTestAccess is defined solely in
// tests/ut/safepoint_pool to drive ALang execution on non-scheduler threads
// (fresh pool execs via EnsureExecBound + CallFunctionAndReturn) for the GC
// safepoint quorum probes. No production use.
struct SafepointPoolTestAccess;
// Test-only access seam: AsyncPreemptTestAccess is defined solely in
// tests/ut/async_preempt to pin the cross-thread preempt-flag channel (flag
// delivery to a live executor + consumption at the slice-cadence check)
// without depending on signal delivery. No production use.
struct AsyncPreemptTestAccess;
// Test-only access seam: UnobservedFaultTestAccess is defined solely in
// tests/ut/unobserved_fault_format to drive MarkUnobservedFault's line
// formatter on hand-built fault frames (the eager print fires on internal
// completion paths no .al program can reach). No production use.
struct UnobservedFaultTestAccess;

// VM-private state carried behind the public module API table. The public
// LangModuleApi holds ABI data and function pointers only. Everything that
// changes per native call (the receiver, the coroutine frame, the resume
// context, the pending error) and the VM back pointer live here. The public
// part is the first member, so a LangModuleApi pointer handed to a module
// converts back with From. Instances are created by PopulateModuleApi and
// never freed: module cleanup callbacks may outlive the creating thread.
// Parallel workers call through a per-thread shallow clone
// (VM::CloneApiForThread) so that each thread mutates its own call fields.
struct ModuleApiState {
  LangModuleApi api;
  VM *vm = nullptr;
  // Namespace Object of the module this api struct belongs to. Set once by
  // PopulateModuleApi and never changed.
  Object *moduleNamespace = nullptr;
  // Object the current native call is invoked on: the receiver of a method
  // call, the object a finalizer runs for, or moduleNamespace outside a
  // method call. Saved and restored around every native call.
  void *receiver = nullptr;
  void *heapFrame = nullptr;
  void *resumeContext = nullptr;
  // Status-form error of the current native call, consumed by the VM at the
  // call boundary. Every report lives in the *Owned fields: RaiseError copies
  // the caller's strings (they may be transient locals), and reports converted
  // from caught ALang exceptions (nested Call* boundaries) write the same
  // fields. The borrowed pointers alias the owned buffers, so consumption
  // must move or copy the strings out before emptying them.
  const char *pendingErrorTypeName = nullptr;
  const char *pendingErrorMsg = nullptr;
  std::string pendingErrorTypeNameOwned;
  std::string pendingErrorMsgOwned;
  std::vector<std::pair<std::string, ExceptionAttrValue>> pendingErrorAttrs;
  // A raw value thrown from a nested ALang call (throw "str" / 42 / a
  // container): rides here so the boundary re-raises it as the catchable
  // raw value instead of a RuntimeError object. Sweepable payloads are
  // temp-rooted for the stash window and unrooted on every clear.
  Slot pendingErrorPayload;

  void ClearPendingError() {
    pendingErrorTypeName = nullptr;
    pendingErrorMsg = nullptr;
    pendingErrorTypeNameOwned.clear();
    pendingErrorMsgOwned.clear();
    pendingErrorAttrs.clear();
    switch (pendingErrorPayload.Type()) {
      case SlotFunction:
      case SlotGraph:
      case SlotClass:
      case SlotModule:
      case SlotObject:
      case SlotCoro: {
        GcCollector::instance().RemoveTempRoot(reinterpret_cast<GcHeader *>(pendingErrorPayload.GetPtr()));
        break;
      }
      default: {
        break;
      }
    }
    pendingErrorPayload = Slot();
  }

  static ModuleApiState *From(LangModuleApi *api) { return reinterpret_cast<ModuleApiState *>(api); }
  static const ModuleApiState *From(const LangModuleApi *api) { return reinterpret_cast<const ModuleApiState *>(api); }
  LangModuleApi *Public() { return &api; }
};

// The VM behind an api struct, for the VM-side API implementations.
inline VM *ApiVm(LangModuleApi *api) { return ModuleApiState::From(api)->vm; }

// Module API population (defined in module_api.cc)
void PopulateModuleApi(ModuleApiState *state, VM *vm, Object *namespaceObj);
// Dispatch the finalize callbacks of the native-data wrap bindings carried
// by a dying object (the module API's Wrap entry, see LangWrapOpts in
// lang/api/lang_module.h). Called from the GC destroy paths before the
// object memory is freed. Each dispatch removes its binding, so a binding
// runs exactly once no matter how many destroy paths reach the object.
// Returns true when at least one binding existed; the caller re-checks the
// refcount afterwards - a finalize that Retains the dying object
// resurrects it and the destroy must be cancelled. Defined in module_api.cc.
bool RunNativeWrapFinalizers(VM *vm, GcHeader *header);
// Binds a VM-internal built-in module's functions through the standard
// module-api machinery (no shared library; see
// VM::EnsureNativeModuleLoaded's built-in branch). Defined in module_api.cc
// alongside the other module-api glue.
void InitBuiltinNativeModule(const std::string &moduleName, LangModuleApi *api);

bool StdoutStateAuditIsLive(void *st);

class VM {
  friend struct jit::TraceRecorder;
  friend class SysMon;
  // Unit-test access seam (see forward declaration above).
  friend struct JitTestAccess;
  // Unit-test access seam (see forward declaration above).
  friend struct RecursiveAddSubTestAccess;
  // Unit-test access seam (see forward declaration above).
  friend struct CoroSliceTestAccess;
  // Unit-test access seam (see forward declaration above).
  friend struct SafepointPoolTestAccess;
  // Unit-test access seam (see forward declaration above).
  friend struct AsyncPreemptTestAccess;
  // Unit-test access seam (see forward declaration above).
  friend struct UnobservedFaultTestAccess;

 public:
  // Per-thread shallow clones of the shared LangModuleApi structs (parallel
  // runtime): the per-call mutable fields live in the clone, so concurrent
  // native calls from different workers no longer race or serialize behind
  // long-lived blocking calls (http.serve). Function pointers and stable
  // context pointers are shared with the original. Public because the GC
  // collector's finalizer pass (gc.cc CallFinalizer) runs module __finalize
  // natives on its own thread/clone instead of mutating the shared struct.
  LangModuleApi *CloneApiForThread(LangModuleApi *orig);

  // One entry of the stdin input queue. The kind names the producer, which
  // decides what a line reader makes of the entry:
  //  - Stream: bytes read from stdin (pipe and pseudo-terminal chunks, console
  //    keystrokes). A line reader assembles stream bytes until a line
  //    terminator arrives; a chunk boundary is never a line boundary.
  //  - Record: one feedInput() call. The embedder contract is that a feed of
  //    more than one character is one complete input unit, so such a record
  //    ends the line even without a terminator; a single-character feed is a
  //    keystroke fragment that joins the line the following input continues.
  //  - KeySequence: a navigation key the Windows console layer synthesizes as
  //    a terminal escape sequence (arrow, Home, End...). It is input for
  //    byte readers such as readRaw and carries no text for a line reader.
  enum class InputChunkKind : unsigned char { Stream, Record, KeySequence };
  struct InputChunk {
    std::string data;
    InputChunkKind kind{InputChunkKind::Stream};
  };
  // Accessors for StdinReadyCallback (static function needs public access)
  // stdinMutex_-guarded: the callback runs on the main thread while reader
  // coros (any worker) consume inputQueue_ concurrently. The guard also
  // orders a push against a reader's park registration - the re-check the
  // parking sites perform under the same lock sees every push that landed
  // before the registration.
  void PushInputQueue(const std::string &s) {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    inputQueue_.push_back(InputChunk{s, InputChunkKind::Stream});
  }
  void PushInputKeySequence(std::string s) {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    inputQueue_.push_back(InputChunk{std::move(s), InputChunkKind::KeySequence});
  }
#ifdef _WIN32
  // Strip a stream-head UTF-8 BOM (EF BB BF) that may span multiple reads.
  // Windows byte-mode pipes deliver ReadFile completions with only the bytes
  // buffered at that moment, so the first chunk can be a 1-2 byte BOM prefix;
  // the per-chunk StripStdinBom helper cannot reassemble it. Delegates to
  // stdinBomState_ (see vm/stdin_bom.h). Windows event-loop path only.
  void StripStdinBomCrossChunk(std::string &chunk);
  // Windows event-loop EOF: an unconfirmed 1-2 byte BOM prefix is real data
  // once the stream cannot continue. Returns true and moves it into `out`
  // when held; the caller must push `out` BEFORE the EOF sentinel. See
  // vm/stdin_bom.h.
  bool FlushStdinBomPending(std::string &out) { return stdinBomState_.FlushPending(out); }
#endif
  // Mark the input stream closed (real stdin EOF): readers see kEof/void
  // once the queued bytes are drained. See inputClosed_.
  void MarkInputClosed() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    inputClosed_ = true;
  }
  bool IsInputClosed() const {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    return inputClosed_;
  }
  void DetachStdinWatcher();
#ifdef _WIN32
  // ConPTY/pipe stdin: PeekNamedPipe/ReadFile on a pseudo-console input pipe
  // BLOCK while the conhost parser is mid-conversion (a trailing CR batch
  // holds the pipe until the next keystroke), so all pipe I/O runs on this
  // dedicated reader thread; the loop thread only queries CONIN$ records
  // (non-blocking console APIs) and drains the queue the reader fills.
  // Started lazily from the first stdin park, joined at VM teardown.
  void StartStdinPipeReader();
  void StopStdinPipeReader();
#endif
  // Stdin park bookkeeping is cross-thread in the parallel runtime (workers
  // park; the main-thread stdin callback wakes). Mutations and snapshots go
  // through stdinMutex_.
  void ClearStdinBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    stdinBlockedCoros_.clear();
  }
  bool HasStdinBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    return !stdinBlockedCoros_.empty();
  }
  // Swap semantics are correct for the WAKE (woken readers re-register
  // through their parking site's registration critical section when no data
  // is ready) but the GC root walk needs the registry intact: a swap-out
  // during a trace would unpin every parked reader for the remainder of that
  // cycle.
  std::vector<HeapFrame *> TakeStdinBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    std::vector<HeapFrame *> out;
    out.swap(stdinBlockedCoros_);
    return out;
  }
  std::vector<HeapFrame *> CopyStdinBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    return stdinBlockedCoros_;
  }
  // Remove a frame's stdin park registration (cancel injection and DONE
  // bookkeeping): a stale entry would CoroUnblock freed memory at the next
  // feedInput/StdinReadyCallback wake.
  void EraseStdinBlockedCoro(HeapFrame *hf) {
    std::lock_guard<std::mutex> lock(stdinMutex_);
    stdinBlockedCoros_.erase(std::remove(stdinBlockedCoros_.begin(), stdinBlockedCoros_.end(), hf),
                             stdinBlockedCoros_.end());
  }
  // Accessors for StdoutWritableCallback (static function needs public access)
  // Stdout park bookkeeping is cross-thread under the parallel runtime
  // (workers park; the main-thread writability callback drains).
  void AddStdoutBlockedCoro(HeapFrame *hf) {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    stdoutBlockedCoros_.push_back(hf);
  }
  // Drop the stdout writability watch when no parked writers remain. The
  // empty-check and the stdoutWatching_ flip happen under stdoutStateMutex_
  // so a concurrent EAGAIN park (which decides under the same lock whether
  // the watch needs registering) can never slip between: either the park is
  // already visible and the watch stays, or the park sees the flipped flag
  // and registers a fresh watch that this dismiss can no longer undo (the
  // registration is posted to the loop thread and runs in a later pass than
  // this dismiss's UnwatchFd). Returns true when the watch was dropped.
  // MUST be called on the event loop's own thread; UnwatchFd runs OUTSIDE
  // the mutex (it waits for concurrent dispatches to end - holding the
  // mutex across it would invert against the park path and deadlock).
  bool StdoutWatchDismissIfIdle();
  // Backoff variant: drops the watch while writers remain parked - the
  // zero-progress retry timer owns the wakeup until it observes progress.
  // Same lock ordering as the idle dismiss (UnwatchFd outside the mutex).
  // Event loop thread only.
  void StdoutWatchDismissForBackoff();
  void ClearStdoutBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    stdoutBlockedCoros_.clear();
  }
  // Non-destructive snapshot: the drain and the GC root walk need the park
  // registry INTACT (a swap-out would lose writers that parked mid-snapshot
  // and strand every coroutine parked across a GC cycle).
  std::vector<HeapFrame *> CopyStdoutBlockedCoros() {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    return stdoutBlockedCoros_;
  }
  void SetStdoutWatching(bool v) { stdoutWatching_.store(v, std::memory_order_release); }
  bool IsStdoutWatching() { return stdoutWatching_.load(std::memory_order_acquire); }
  // Zero-progress backoff for the stdout parked-writer watch (see
  // StdoutWritableCallback): a level-triggered WRITE watch on a tty whose
  // reader stopped draining reports writable (the kernel keeps the line
  // discipline's low-water window free) while write() makes no progress,
  // so the writability callback re-fires on every poll pass at full CPU.
  // The zero-progress branch dismisses the watch and arms a one-shot retry
  // timer; when the timer fires (event loop thread) it re-arms the watch
  // and re-drains. Backoff re-registration skips while this is armed.
  void StdoutBackoffRearmAndDrain();
  std::atomic<bool> stdoutBackoffArmed_{false};
  void EraseStdoutBlockedCoro(HeapFrame *hf);
  // Raw StdoutWriteState pointers handed to CoroUnblock by the stdout drain
  // callback. Unwrapping the park entry there leaves the state owned solely
  // by the woken writer's next instruction; when that instruction never
  // re-runs (main finishes before the scheduler reaches the READY writer),
  // nothing else frees it - CleanupCoroNativeContexts skips raw contexts.
  // TakeStdoutResumeState untracks a state when its writer actually resumes;
  // shutdown frees whatever remains.
  std::vector<StdoutWriteState *> pendingStdoutResumeStates_;
  // Lifecycle audit for StdoutWriteState: allocation, instruction-completion
  // free, and teardown-side deletes all walk one ring, and the teardown
  // deletes validate liveness first - an already-freed state is skipped and
  // reported instead of aborting the process, with the ring flushed beside
  // the crash dumps so the freeing path can be attributed afterwards.
  void TrackPendingStdoutResumeState(StdoutWriteState *st) {
    // Birth-point alarms for the shutdown registry: a state that was already
    // freed (the wake-then-track window this registry closes) or a pointer
    // tracked twice must be named at the moment it happens, not inferred
    // from the teardown ring after the fact.
    if (!StdoutStateAuditIsLive(st)) {
      std::fprintf(stderr, "[STDOUT-AUDIT] track-after-free st=%p\n", static_cast<void *>(st));
      return;
    }
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    for (size_t i = 0; i < pendingStdoutResumeStates_.size(); ++i) {
      if (pendingStdoutResumeStates_[i] == st) {
        std::fprintf(stderr, "[STDOUT-AUDIT] double-track st=%p\n", static_cast<void *>(st));
        return;
      }
    }
    pendingStdoutResumeStates_.push_back(st);
  }
  void UntrackPendingStdoutResumeState(StdoutWriteState *st) {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    for (size_t i = 0; i < pendingStdoutResumeStates_.size(); ++i) {
      if (pendingStdoutResumeStates_[i] == st) {
        pendingStdoutResumeStates_.erase(pendingStdoutResumeStates_.begin() + static_cast<long>(i));
        return;
      }
    }
  }
  // One-line cooperative-stdout health report for the watchdog dump: flag vs
  // actual fd-1 registration vs parked-writer count. A flag set with no
  // registration while writers are parked is the permanent-strand signature.
  std::string StdoutWatchDumpLine();
  // Push the remaining bytes of every coroutine parked on a full stdout
  // buffer, now that fd 1 is writable. Called from the stdout-writable event
  // callback - running on the VM thread but OUTSIDE any coroutine bytecode -
  // so the parked write drains without resuming the owning coroutine.
  // Writers whose remainder was fully written are appended to `drained`
  // (their slot stays intact for the unblock that follows); writers that hit
  // EAGAIN again stay parked with their context untouched.
  void CompleteParkedStdoutWrites(std::vector<HeapFrame *> *drained, size_t *bytesWritten = nullptr);
  // Shutdown flush for the cooperative stdout writer: drain every parked
  // writer's remainder and flip fd 1 back to its original blocking mode.
  // Both halves close a silent byte-loss window at process end: (1) a writer
  // parked at exit holds unsent bytes that would be freed with it, and (2)
  // on macOS a pty write that succeeds under O_NONBLOCK leaves the bytes in
  // the tty outq until the next kernel-driven transfer - if the process
  // exits right after such a write, the tty teardown discards the
  // un-transferred remainder (reproduced deterministically; flipping back to
  // blocking delivers the same bytes). Called from ~VM and
  // EmergencyReleaseAll so every exit shape is covered.
  void RestoreStdoutAtExit();
  // Cooperative stdout write ownership (see WriteStdoutCooperative): exactly
  // one coroutine may have a stdout write in flight, so a write parked
  // mid-string on a full buffer can never interleave with another
  // coroutine's write (which would move the terminal cursor and corrupt
  // the remainder). Waiters park in InstStdCout and are woken one by one
  // as the owner releases.
  void AddStdoutLockWaiter(HeapFrame *hf) {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    stdoutLockWaiters_.push_back(hf);
  }
  lang::EventLoop *GetEventLoop() const { return eventLoop_; }

  VM() = delete;
  VM(Compiler *compiler, bool singleFunctionMode = false);
  VM(const std::vector<Code> &codes, const std::string &filename = "<cached>", bool singleFunctionMode = false);
  // Register a native class: name, attr names, and factory function.
  void RegisterNativeClass(const std::string &name, const std::vector<std::string> &attrNames,
                           native::NativeClassFactory factory);

  virtual ~VM();

  // Pre-load module codes from Compiler to avoid runtime re-compilation/deserialization.
  // Called before Run() so InstLoadModule finds modules already in moduleRegistry_.
  void PreLoadModules(const std::unordered_map<std::string, std::vector<Code>> &moduleCodesMap);

  // Initialize event loop and register VM blocking pump
  void InitEventLoop();
  void InitNameInternIds();
  void InternCodeSymbols(size_t fromIdx);
  void PreInternCodeStringConstants(Code &code);
  // VM blocking pump - runs lang::EventLoop until a coroutine is unblocked
  static void VMBlockingPump(void *ctx);

  // Runs the program and returns its result slot. A result that references a
  // heap object (a string, a container, an integer outside the inline range)
  // lives in this VM's collector: release the slot (destroy it or overwrite
  // it with a non-heap slot) before the VM is destroyed. A slot destroyed
  // after its VM is gone decrements the reference count of freed memory.
  Result Run(const std::vector<Argument> &args = std::vector<Argument>());
  // Spawn a child coroutine directly from C++ (native modules, http.serve
  // handler mode): schedOwned, driven by the parallel scheduler; onComplete
  // fires exactly once at CORO_DONE with the result slot ('faulted' true on
  // an uncaught exception).
  Slot SpawnFunctionCoro(size_t codeIndex, Object *moduleObject, Upvalue **upvalues, const std::vector<Slot> &callArgs,
                         std::function<void(Slot &, bool)> onComplete, Slot closureAnchor);

  // Intern a C string into the VM's string pool (for native module API)
  GcString *InternString(const char *str) { return stringPool_.Intern(str); }

  // Intern an arbitrary byte string (NUL-safe overload for compile-time
  // constants whose content may embed NUL bytes).
  GcString *InternStringData(const std::string &s) { return stringPool_.Intern(s); }

  // Create a string for runtime data (module returns, ToString, f-strings,
  // input/readLine/readRaw). Runtime data is NEVER interned: the intern pool
  // never evicts, so interning would permanently root every unique short
  // string (interpolated log lines, request keys, stdin lines) and grow RSS
  // without bound in long-lived hosts. Unique strings are reclaimed by GC
  // once unreachable. Compile-time constants, identifiers/names and the
  // eval-only InternDeep keep their dedicated Intern paths.
  GcString *MakeDataString(std::string &&s) { return stringPool_.StoreUnique(std::move(s)); }

  // Distinct interned strings currently held (gc module stats surface).
  size_t InternedStringCount() { return stringPool_.InternedCount(); }

  uint32_t InternName(const std::string &name) { return nameIntern_.Intern(name); }
  uint32_t InternName(const char *name) { return nameIntern_.Intern(name); }
  uint32_t FindNameId(const std::string &name) const { return nameIntern_.FindId(name); }
  const std::string &NameFromId(uint32_t id) const { return nameIntern_.GetString(id); }
  static constexpr uint32_t kUnknownNameId = StringInternTable::kUnknownId;

  uint32_t SymInternId(size_t codeIndex, ssize_t offset) const {
    return codes_[codeIndex].symInternIds[static_cast<size_t>(offset)];
  }
  uint32_t LenNameId() {
    if (lenNameId_ == 0) {
      lenNameId_ = nameIntern_.Intern("len");
    }
    return lenNameId_;
  }
  uint32_t NameAttrId() {
    if (nameAttrId_ == 0) {
      nameAttrId_ = nameIntern_.Intern("name");
    }
    return nameAttrId_;
  }
  uint32_t ResultAttrId() {
    if (resultAttrId_ == 0) {
      resultAttrId_ = nameIntern_.Intern("result");
    }
    return resultAttrId_;
  }
  uint32_t DoneAttrId() {
    if (doneAttrId_ == 0) {
      doneAttrId_ = nameIntern_.Intern("done");
    }
    return doneAttrId_;
  }
  uint32_t StateAttrId() {
    if (stateAttrId_ == 0) {
      stateAttrId_ = nameIntern_.Intern("state");
    }
    return stateAttrId_;
  }
  uint32_t MessageAttrId() {
    if (messageAttrId_ == 0) {
      messageAttrId_ = nameIntern_.Intern("message");
    }
    return messageAttrId_;
  }
  uint32_t FilenameAttrId() {
    if (filenameAttrId_ == 0) {
      filenameAttrId_ = nameIntern_.Intern("filename");
    }
    return filenameAttrId_;
  }
  uint32_t LinenoAttrId() {
    if (linenoAttrId_ == 0) {
      linenoAttrId_ = nameIntern_.Intern("lineno");
    }
    return linenoAttrId_;
  }
  uint32_t ColStartAttrId() {
    if (colStartAttrId_ == 0) {
      colStartAttrId_ = nameIntern_.Intern("colStart");
    }
    return colStartAttrId_;
  }
  uint32_t ColLenAttrId() {
    if (colLenAttrId_ == 0) {
      colLenAttrId_ = nameIntern_.Intern("colLen");
    }
    return colLenAttrId_;
  }
  uint32_t ClassNameAttrId() {
    if (classNameAttrId_ == 0) {
      classNameAttrId_ = nameIntern_.Intern("className");
    }
    return classNameAttrId_;
  }
  uint32_t StackAttrId() {
    if (stackAttrId_ == 0) {
      stackAttrId_ = nameIntern_.Intern("stack");
    }
    return stackAttrId_;
  }
  uint32_t SymInternId(ssize_t offset) const { return SymInternId(E().frame_->code, offset); }

  // Fast path for single-char string - uses pre-interned ASCII cache
  GcString *InternChar(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    if (uc < 128) {
      if (E().singleCharCache_[uc] == nullptr) {
        E().singleCharCache_[uc] = stringPool_.Intern(std::string(1, c));
      }
      return E().singleCharCache_[uc];
    }
    return stringPool_.Intern(std::string(1, c));
  }

#ifndef SKIP_RUN_TENSOR
  runtime::GraphExecutor &graphExecutor() {
    if (!graphExecutor_) {
      graphExecutor_ = std::make_unique<runtime::GraphExecutor>();
    }
    return *graphExecutor_;
  }
#endif

 private:
  // === Base instructions (instruction.list order) ===
  void InstLoadConst(ssize_t offset);
  void InstLoadName(ssize_t offset);
  void InstStoreName(ssize_t offset);
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
  void InstLoadLocal(ssize_t offset) __attribute__((always_inline));
  void InstStoreLocal(ssize_t offset);
  void InstDeclareVar(ssize_t offset);
  void InstLoadGlobal(ssize_t offset);
  void InstStoreGlobal(ssize_t offset);
  void InstLoadIntrin(ssize_t offset);
  void InstLoadOps(ssize_t offset);
  void InstPopTop(ssize_t offset);
  void InstBinaryAdd(ssize_t offset);
  void InstBinarySub(ssize_t offset);
  void InstBinaryMul(ssize_t offset);
  void InstBinaryDiv(ssize_t offset);
  void InstBinaryMod(ssize_t offset);
  void InstBinaryBitwiseAnd(ssize_t offset);
  void InstBinaryBitwiseOr(ssize_t offset);
  void InstBinaryBitwiseXor(ssize_t offset);
  void InstBinaryShiftLeft(ssize_t offset);
  void InstBinaryShiftRight(ssize_t offset);
  void InstUnaryMinus(ssize_t offset);
  void InstUnaryNot(ssize_t offset);
  void InstDoCall(ssize_t offset);
  void InstCallIntrin(ssize_t offset);
  void InstCallOps(ssize_t offset);
  // Advance an iterator one step, storing the yielded value in valueSlot.
  // Throws StopIteration when the iterator is exhausted. Used by next() and by
  // iterator-consuming intrinsics (list(x), enumerate, ...).
  void AdvanceIterator(Iterator *it, Slot &valueSlot, LangSlot *producedHandout = nullptr);
  void InstReturnVal(ssize_t offset);
  void InstDefineFunc(ssize_t offset);
  void InstDefineGraph(ssize_t offset);
  void InstEnterBlock(ssize_t offset);
  void InstCompare(ssize_t offset);
  void InstJumpTrue(ssize_t offset);
  void InstJumpFalse(ssize_t offset);
  void InstJump(ssize_t offset);
  void InstCallDirect(ssize_t offset);
  void InstCallDirectLocalConstSub(ssize_t offset);
  void InstStdCin(ssize_t offset);
  void ParseTypedInputLine(std::string &line, ssize_t symIdx, Slot *slot);
  void InstStdCout(ssize_t offset);
  // Cooperative stdout: writes st->data[st->off..] to fd 1 without ever
  // blocking the VM thread. On a full output buffer the current coroutine
  // parks (remaining state kept in its coroNativeContext) and the
  // instruction re-executes on writability; returns true when fully
  // written. Legacy contexts (no coroutine or no event loop) fall back to
  // the old blocking write.
  bool WriteStdoutCooperative(StdoutWriteState *st);
  // Returns and clears the parked-write state of the current coroutine when
  // InstStdCout/print re-executes after a stdout park; nullptr otherwise.
  StdoutWriteState *TakeStdoutResumeState();
  void InstDefineClass(ssize_t offset);
  // One-time method-table link for cross-module inherited methods (DefineClass).
  void LinkClassMethods(size_t classCodeIndex);
  // Resolve a base class binding to its class code index (SIZE_MAX when the
  // binding is missing or not a class). Cross-module aware: base bindings live
  // in the defining module's namespace attrs (import statements / class
  // definitions); the entry-globals scan remains as a fallback.
  size_t FindBaseClassCodeIndex(size_t classCodeIndex, const std::string &baseName);
  // Evaluate an inherited class-attribute initializer under its declaring
  // ancestor's module context (Inst_InheritAttrInit). The initializer's
  // instruction segment lives in the ancestor's class bytecode, whose
  // module-symbol offsets and module-local code indexes are per-unit; running
  // it inside the subclass's frame would re-resolve them against the wrong
  // unit's tables. This walks the base chain (MRO: DFS left-to-right), runs
  // the nearest real segment in the ancestor's frame/defining-module context,
  // and drops the evaluated value onto the class-init frame's operand stack.
  void InstInheritAttrInit(ssize_t offset);
  // Walk the base chain of classCodeIndex (MRO: DFS left-to-right, diamonds
  // deduped) and locate the nearest ancestor whose class bytecode carries a
  // real (non-marker) init segment for attrName. Returns false when no
  // ancestor declares one.
  bool FindInheritedAttrInitSegment(size_t classCodeIndex, const std::string &attrName, size_t &segCodeIndex,
                                    size_t &segStart, size_t &segEnd, size_t &segSymIndex);
  // Typed catch filter for SlotObject values (rule 2): resolve
  // the user-visible type name exactly like type() (list/dict/set, module,
  // class name) and honor the "declared class or subclass" contract via the
  // base-class chain.
  bool ObjectTypeMatchesCatchFilter(Object *obj, const std::string &expectedType);
  void InstNewObject(ssize_t offset);
  void InstLoadAttr(ssize_t offset);
  void InstStoreAttr(ssize_t offset);
  void InstLoadAttrImm(ssize_t offset);
  void InstStoreAttrImm(ssize_t offset);
  // Remap a flat attribute index of an inherited method (methodCodeIndex layout)
  // to the object's class layout. Returns the input index unchanged when the
  // method is not inherited or the layouts match at that index.
  size_t RemapAttrFlatIdx(size_t flatIdx, const Object *obj, size_t methodCodeIndex);
  void InstLoadSubscript(ssize_t offset);
  void InstForInAdvance(ssize_t offset);
  void InstCloseSlotUpvalue(ssize_t offset);
  void InstClearSlot(ssize_t offset);
  void InstResetSlot(ssize_t offset);
  void InstForInBound(ssize_t offset);
  void InstStoreSubscript(ssize_t offset);
  void InstLoadSlice(ssize_t offset);
  void InstStoreSlice(ssize_t offset);
  // Built-in method IDs for Inst_CallBuiltinMethod. Must match kBuiltinMethodNames_ order.
  enum BuiltinMethod : uint8_t {
    BUILTIN_APPEND = 0,
    BUILTIN_POP = 1,
    BUILTIN_ADD = 2,
    BUILTIN_CONTAINS = 3,
    BUILTIN_GET = 4,
    BUILTIN_PUT = 5,
    BUILTIN_LEN = 6,
    BUILTIN_REMOVE = 7,
  };
  static constexpr const char *kBuiltinMethodNames_[8] = {"append", "pop", "add", "contains",
                                                          "get",    "put", "len", "remove"};

  void InstCallMethod(ssize_t offset);
  void InstCallMethodImm(ssize_t offset);
  // Resolve an attribute slot for method-style dispatch: dynamic attributes
  // live in obj->attrs, declared attributes in obj->flatAttrs (InstStoreAttr
  // writes declared names there without touching the attrs map). Returns
  // nullptr when the name is absent or holds no value slot.
  const Slot *FindAttrForCall(Object *obj, uint32_t attrId);
  // Resolve the per-instance method closure that carries captured upvalues
  // (methods referencing enclosing function locals get a fresh closure per
  // instance, stored in flatAttrs under the method's symbol slot). Returns
  // nullptr when the receiver holds no closure with upvalues for this method.
  CallableExt *FindMethodClosureWithUpvalues(Object *obj, uint32_t methodId);
  void InstLoadLocalCallMethodImm(ssize_t offset);
  void InstLoadLocalAttrImm(ssize_t offset);
  void InstLoadLocalStoreAttrImm(ssize_t offset);
  void InstLoadAttrReturn(ssize_t offset);
  void InstCallBuiltinMethod(ssize_t offset);
  void InstCallMethodExplicit(ssize_t offset);
  void InstDoCallKw(ssize_t offset);
  void InstCallMethodKw(ssize_t offset);
  void InstImportModule(ssize_t offset);
  // Invoke a native function with a converted LangSlot argument array. Handles
  // CoroBlock yield (sets E().coroYieldRequested_ + rewinds PC; caller must keep the
  // operand stack intact for re-dispatch). On yield *yielded is set true and the
  // returned Slot is invalid; otherwise the result Slot is returned.
  Slot CallNative(LangNativeFunc nativeFunc, LangModuleApi *apiStruct, void *data, LangSlot *langArgs, int argc,
                  bool *yielded);
  // Handle a native function call with keyword args: reorders posArgs/kwPairs
  // against the native's registered parameter names, invokes it and returns the
  // result. On CoroBlock yield, *yielded is set and the caller must restore the
  // operand stack (func/obj + args) for re-dispatch. posArgs/kwPairs are left
  // intact so callers can restore the stack verbatim. Throws RuntimeError for
  // unknown/duplicate names or too many positional args.
  Slot CallNativeKw(NativeFuncExt *nativeFuncExt, const std::vector<Slot> &posArgs,
                    const std::vector<std::pair<std::string, Slot>> &kwPairs, size_t posCount, bool *yielded);
  void InitImportedModule(size_t moduleCodeIndex, const std::string &moduleName, size_t pairCount, size_t argsSize);
  // Module-body lifetime accounting (guarded by moduleImportMutex_):
  // RetireModuleInit drops one in-flight body for codeIndex and wakes the
  // coroutines parked on its initialization (normal completion and the
  // failure unwind both retire; the parked imports re-execute the import
  // instruction and land on the cached namespace or the recorded failure).
  void RetireModuleInit(size_t codeIndex);
  void InstUnaryTilde(ssize_t offset);
  void InstTryEnter(ssize_t offset);
  // True when the handler no longer belongs to the current call stack (its
  // recording frame has returned or been replaced). Skipped by handler searches.
  bool IsStaleExceptionHandler(const ExceptionHandler &handler) const;
  void InstTryExit(ssize_t offset);
  void InstThrow(ssize_t offset);
  // === Fast exception transport ===
  // Unified throw entry for instruction handlers. When the dispatch loop's
  // fast region is armed and no Cpp-transport region is nested
  // (E().fastArmed_ && E().cppRegionDepth_ == 0), the exception is staged in
  // E().transportedException_ and longjmp'd to RunCoroSlice's landing pad -
  // skipping the Itanium unwind machine (~400ns/throw). Otherwise the C++
  // exception unwinds normally (correct RAII for crossed frames) and is
  // converted to the same landing at the dispatch's conversion catch.
  [[noreturn]] void TrThrow(Exception &&ex);
  // Handler search + landing: pops exceptionHandlers_ (stale handlers skipped,
  // panic skips catch handlers), unwinds ALang frames/operand stack to the
  // handler level, rebuilds ExceptionInfo for VM-raised errors, pushes the
  // catch variable, and resumes at catchPc. Shared by the longjmp landing and
  // the C++ conversion catch. Returns false when no handler applies (caller
  // rethrows). CallFunctionAndReturn's region-limited search lives in eval.cc.
  bool ExceptionHandlerSearch(Exception *ex, HeapFrame *hf);
  // TrThrow takes this path when the env switch disables the fast transport.
  static bool FastTransportEnabled();
  // RAII marker for a Cpp-transport region: any code inside it that throws
  // (including TrThrow call sites executing under it) uses the C++ unwind.
  // Nesting counts; the landing pad only claims fast throws when the count
  // is zero.
  struct CppRegionGuard {
    explicit CppRegionGuard(VMExec &exec) : e(exec) { ++e.cppRegionDepth_; }
    ~CppRegionGuard() { --e.cppRegionDepth_; }
    CppRegionGuard(const CppRegionGuard &) = delete;
    CppRegionGuard &operator=(const CppRegionGuard &) = delete;
    VMExec &e;
  };
  // Unlock+drop every lock ledger entry at or above `base`: the longjmp
  // skipped the guard destructors, so the landing pad settles the protected
  // stack's lock debt before the handler search runs.
  void ClearLocksAbove(size_t base);
  void InstDupTop(ssize_t offset);
  void InstTypeCheck(ssize_t offset);
  void InstLoadUpvalue(ssize_t offset);
  void InstStoreUpvalue(ssize_t offset);
  // Push the running closure (the frame's retainedCallable): the compiler
  // emits LoadSelf for a named nested function reading its own name in value
  // position, so the own-name read never captures the enclosing binding
  // (which would make the closure hold itself through its upvalue).
  void InstLoadSelf(ssize_t offset);
  void InstCo(ssize_t offset);
  void InstYield(ssize_t offset);
  void InstImportNativeModule(ssize_t offset);

  // === Coroutine scheduler ===
  // Stress-mode slice size: AL_CO_SCHED_STRESS shrinks slices to this
  // instruction count so coroutines migrate threads at every opportunity
  // (repro amplifier for low-probability M:N scheduling races).
  static constexpr int kCoroYieldInterval = 100;
  // Production slices carry NO instruction cap: StressSliceSize() returns
  // this and the interpreter's instCount < maxInsts guards never fire. The
  // real budget is the wall clock below plus SysMon's targeted preemption.
  static constexpr int kCoroSliceUnbounded = std::numeric_limits<int>::max();
  // Slice wall-clock budget: a slice yields once it exceeds this time even
  // if it never blocks - single native instructions (huge dict ops, JIT
  // traces, nested VM loops) make any instruction count unfair to sibling
  // coroutines. This is the production slice budget; the instruction cap is
  // retired (stress mode only).
  static constexpr int kCoroSliceTimeBudgetMs = 2;
  // Runtime-lowerable per-slice wall-clock budget (capability.setSliceBudget;
  // default = kCoroSliceTimeBudgetMs). Read fresh at every slice arm so a
  // lowering from one worker takes effect on the next slice everywhere.
  std::atomic<int> coroSliceBudgetMs_{kCoroSliceTimeBudgetMs};
  // How long a yield-parked coroutine stays frozen out of the rotation
  // (see HeapFrame::yieldParkedAtMs). Long enough that cooperative
  // observation pins are deterministic; short enough that abandoned or
  // starved yield-parked coroutines still run and stay collectable.
  static constexpr int64_t kYieldParkFreezeMs = 2000;
  // Deadline check cadence (instruction iterations between wall-clock reads).
  static constexpr int kCoroSliceTimeCheckInterval = 64;
  int RunCoroSlice(HeapFrame *hf, int maxInsts);
  // Detach every parked-primitive state a cancelled coroutine may still
  // carry (channel wait/select, wg wait, mutex/waitAny parks, native park
  // contexts, stdin/stdout registries, result waits) before the
  // CancelledError is delivered: the frame never resumes those waits, so
  // their parked state must not fire at it afterwards. Shared by the
  // instruction-boundary injection and the yield-site delivery.
  void CancelDetachParkedState(HeapFrame *hf);
  Slot RunCoroUntilDone(HeapFrame *hf) { return RunCoroUntilDone(hf, nullptr); }
  // Deadline-bounded variant: throws TimeoutError (catchable) when the
  // deadline passes before hf completes. The coroutine itself keeps running
  // in the scheduler queue. nullptr deadline = unbounded (plain .result).
  Slot RunCoroUntilDone(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline);
  // Pool-exec drive tail for RunCoroUntilDone: the coordinator/workers
  // advance the target (scheduler queue or readyQueue_); this thread only
  // parks on the scheduler cv_, arrives at GC safepoints, and honors the
  // deadline. Never touches the coordinator-only pumps.
  Slot PoolThreadWaitDone(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline);
  // Rethrow a DONE coroutine's stored fault as a catchable RuntimeError
  // ("unhandled exception in coroutine: ..."). Every observation of a faulted
  // coroutine rethrows the same way (idempotent); the raw exception value is
  // never handed out as a result.
  void ThrowCoroFault(HeapFrame *hf);
  void ThrowGeneratorFault(HeapFrame *hf);
  void CoroBlock(HeapFrame *hf);
  // Sync-payload object registry (parallel runtime): channel/mutex/atomic/
  // waitGroup/coScope/generator payload holders are traced from here instead
  // of walking the entire heap on every mark (O(sync objects) vs O(heap) -
  // the full-heap walk made threshold-driven GC quadratic under churn).
  // Registered at payload creation, unregistered when the holder object is
  // swept or RC-freed.
 public:
  void RegisterSyncPayload(Object *o);
  void UnregisterSyncPayload(Object *o);
  // Forensic-report prep (AL_REF_BALANCE_REPORT): stop the M:N workers, then
  // drain the deferred data-child releases until the books close (nested
  // structures cascade one level per drain). Without this the report reads
  // the one-drain lag as lost references.
  void PrepareRefcountLedgerReport();

 private:
  // Parked-coroutine GC rooting: a coroutine parked in CORO_WAITING with no
  // other reference (e.g. a bare `co { s.serve() }` whose handle was
  // discarded) has refcount zero once it leaves the scheduler queues - a
  // mark-sweep cycle would free it mid-wait and any later resume or teardown
  // would touch freed memory. CoroBlock pins the frame and registers it
  // here; PruneParkedNativeCoros unpins DONE entries (called from the DONE
  // cleanup sites) so completed coroutines are freed exactly once. A coro
  // that is never resumed stays pinned until process exit - a bounded leak
  // that is strictly safer than a use-after-free.
 public:
  void ParkNativeCoro(HeapFrame *hf);
  // Consistent (wrapped, coroNativeContext / entry->ctx) snapshot of a
  // frame's pending native wait context, taken under parkedCorosMutex_ -
  // the same lock CoroUnblock's unwrap+delete runs under. Callers holding
  // earlyWakeMutex_ may call this in its critical section: parkedCorosMutex_
  // nests inside it (the inverse order never occurs).
  void *SnapshotNativeWaitContext(HeapFrame *hf);
  // Wake every coroutine whose registered native park (CoroBlockWithCleanup)
  // holds ioContext. Frame-pointer-free wake for module close paths: the
  // registry pins its frames, so the scan is lifetime-safe.
  void WakeCorosParkedOn(void *ioContext);
  // Cancel-time consumption of a parked native call's context entry: runs
  // the module's abandon hook (or defers to the shutdown cleanup) so the
  // entry can never reach a later native call as a bogus resumeContext.
  void ConsumeAbandonedNativePark(HeapFrame *hf);
  // Drop an abandoned park's registry pin when the module's late completion
  // arrives for the finished frame (CoroUnblock's reject path).
  void ReleaseAbandonedPark(HeapFrame *hf);
  // Cancellation-time waiter detach for the VM-internal parks that register
  // in primitive-owned waiter lists (channel / mutex / waitGroup).
  void MutexDetachParked(HeapFrame *hf);
  // Frame-exit mutex release (called from PopFrame): release entries in the
  // coroutine's owned list whose acquisition frame has been popped.
  void MutexReleaseFramesAbove(HeapFrame *hf);
  void WgDetachParked(HeapFrame *hf);
  // A dying frame parked as a result observer (MnWaitForResult) leaves a
  // stale registration in its target's waiter list plus the resultPinFor
  // reference: deregister both so the pin does not outlive the waiter.
  void DetachResultWait(HeapFrame *hf);
  void PruneParkedNativeCoros();
  // Sets the process-wide module teardown latch (LangModuleApi::
  // IsVmShuttingDown): detached module background threads must stop
  // touching VM-owned memory (api structs, event loop) once destruction
  // began. Called from ~VM / EmergencyReleaseAll entry.
  static void MarkModuleShutdownLatch();

  // True while any registered coroutine sits in CORO_WAITING. Scheduler-owned
  // coroutines parked on timers or native I/O never appear in an observer's
  // readyQueue_, so the wait-detection scans in RunCoroUntilDone must consult
  // this registry - missing them skips the blocking event-loop pump entirely
  // and their timer/post wakeups are never delivered (join deadlock).
  bool HasParkedNativeCoroWaiting();

  // True while any registered coroutine sits in CORO_WAITING with a live
  // wrapped CoroNativeContextEntry, i.e. parked through CoroBlockWithCleanup
  // while the module's own native loop drives the wait (an http serve loop,
  // a pty reader). The watchdog's quiescent-pump check holds on this shape:
  // such a park keeps the pump quiescent by construction and the VM event
  // loop cannot see the module's progress. Plain VM parks (channel recv,
  // timers, stdin, wg.wait) never wrap a context and stay subject to the
  // check. Read under parkedCorosMutex_; frames in the registry are pinned,
  // so the scan is lifetime-safe from the sysmon thread.
  bool HasWrappedNativeParkWaiting();

  // Early native-wake staging: arm-then-park modules (e.g. time.sleep arming
  // a 1ms timer, then parking) can have the completion fire on the event
  // loop before the sleeping coroutine's thread publishes CORO_WAITING
  // (worker preemption). CoroUnblock records such a delivery here instead of
  // discarding it; the parking thread's slice-end teardown replays the
  // matching entry through the normal CoroUnblock path. Entries pin their
  // frame (the staging can outlive the slice), and the DONE paths of
  // RunCoroSlice sweep a finished frame's entries so nothing dangles.
  std::mutex earlyWakeMutex_;
  std::vector<std::pair<HeapFrame *, void *>> earlyWakes_;
  // Early native-wake handoff (see earlyWakes_ above). Called from
  // CoroUnblock (event loop thread) and the module park paths (worker).
  void RecordEarlyWake(HeapFrame *hf, void *ioContext);
  // Drop every staged early wake for a finished frame (DONE paths).
  void SweepEarlyWakes(HeapFrame *hf);
  // Drop every staged early wake matching (hf, ioContext). The module's
  // revocation hook for freeing a wait context: a wake staged while the
  // coroutine was RUNNING mid-native (the arm-then-park race) carries the
  // raw context pointer, and once the module frees that context a replay
  // against a future wait whose context reuses the address would deliver
  // freed memory as resumeContext. The module cancels the staged entries
  // before the free; unclaimed completions re-arm by module protocol (the
  // stream wake callback re-posts on rejection) or are intentionally dropped
  // (the wait is over).
  void CancelStagedNativeWake(HeapFrame *hf, void *ioContext);
  // Revoke stale staged module wakes at wait-slot install time. The
  // coroutine is publishing a NEW module wait slot (ioContext): a staged
  // (frame, ctx) entry with a DIFFERENT module context can never pair with
  // the new slot (one wait slot per coroutine), so its old context is
  // either freed or superseded - keeping the entry would let a context
  // freed without the protocol cancel replay against a recycled address.
  // Internal (null-context) staged wakes are kept: they pair by shape and
  // may still belong to a future internal park. Module-side cancel remains
  // the primary release; this is the VM-side backstop.
  void RevokeStaleModuleWakes(HeapFrame *hf, void *newCtx);

 private:
  std::vector<HeapFrame *> nativeParkedCoros_;
  // Parks whose cancel-time consume could not run the module's abandon hook
  // (module cannot release mid-run): the entry is kept alive and its
  // shutdown cleanup runs from CleanupCoroNativeContexts.
  std::vector<CoroNativeContextEntry *> abandonedParks_;
  std::mutex abandonedParksMutex_;
  std::mutex parkedCorosMutex_;
  std::vector<Object *> syncPayloadObjects_;
  std::mutex syncPayloadMutex_;
  // Debug helper: short " coro=<ptr|nil>" tag describing E().currentCoro_, used to
  // trace whether a blocking native call runs in (or outside) coroutine context.
  std::string CoroTag() const;
  std::vector<HeapFrame *> readyQueue_;
  // Worker-published wakeups for main-owned coroutines (e.g. a worker's
  // waitGroup.done() waking a coordinator parked in wg.wait()). Workers push
  // here under pendingWakesMutex_; the coordinator drains into readyQueue_
  // before every readyQueue_ scan (DrainPendingWakes). readyQueue_ itself
  // stays coordinator-only - a worker push_back racing the coordinator's
  // iteration/pop is a lost-element hazard (observed as a lost waitGroup
  // wakeup hanging the program).
  std::mutex pendingWakesMutex_;
  std::vector<HeapFrame *> pendingWakes_;
  // Move worker-published wakeups into readyQueue_. Coordinator thread only.
  void DrainPendingWakes();

  // Exit handlers registered via the registerExitHandler(fn) intrinsic. Run in
  // LIFO order by RunExitHandlers() from VM::Run's three exit paths (normal
  // return, SystemExit, unhandled exception) before GC release.
  void RunExitHandlers();
  // A body-level registration carries the module body that registered it:
  // ownerNs is that module's namespace object (stable across reloads), nsGen
  // the body-execution generation the registration belongs to. ReloadModule
  // revokes the previous generation's body-level handlers before re-running
  // the body, so a re-executed registerExitHandler replaces - not accumulates.
  // Handlers registered outside any module body (user code, nested frames of
  // functions) carry ownerNs == nullptr and are never revoked.
  struct ExitHandlerEntry {
    Slot fn;
    Object *ownerNs{nullptr};
    uint64_t nsGen{0};
  };
  void RevokeExitHandlersForNs(Object *ns, uint64_t maxGen);
  std::vector<ExitHandlerEntry> exitHandlers_;
  // Current body-execution generation per namespace (bumped by ReloadModule).
  std::unordered_map<Object *, uint64_t> exitHandlerGenByNs_;

  // lang::EventLoop - self-hosted event loop for VM-internal I/O (stdin, timers)
  lang::EventLoop *eventLoop_{nullptr};
  // Watcher registration state. Atomic because park sites run on worker
  // threads while the main thread's event loop registers/unregisters the
  // underlying fd watches (registration itself is posted to the main loop).
  std::atomic<bool> stdinWatching_{false};       // STDIN_FILENO registered on lang::EventLoop
  std::atomic<bool> stdoutWatching_{false};      // STDOUT_FILENO registered on lang::EventLoop
  bool stdoutNonblocking_{false};                // fd 1 flipped to O_NONBLOCK (cooperative stdout writes)
  std::vector<HeapFrame *> stdoutBlockedCoros_;  // coroutines parked on a full stdout buffer
  // Coroutine with a stdout write in flight. Atomic: the ownership acquire is
  // a compare-exchange (exactly one writer), checked from worker threads while
  // the drain callback releases it on the main thread.
  std::atomic<HeapFrame *> stdoutWriteOwner_{nullptr};
  // Depth of nested ALang execution inside a native call (CallFunctionAndReturn
  // re-entered while an outer native invocation is still on the stack, e.g. a
  // chunk callback invoked from within http.post's blocked native frame). The
  // coroutine wait slot (retryPc + coroNativeContext) is single: a CoroBlock
  // while an outer native call is in flight overwrites the outer wait's state
  // and corrupts the resume. Blocking is therefore forbidden at depth > 0;
  // the cooperative-stdout parks degrade to a synchronous wait instead.
  // (The depth counter itself lives in VMExec - per executing thread.)

  // Serialize against an in-flight stdout write owned by another coroutine.
  // Returns true when the caller parked (the instruction re-dispatches on
  // wake; the caller must abandon the current dispatch). When parked inside a
  // nested native invocation is forbidden (E().nestedNativeDepth_ > 0), the wait
  // degrades to a bounded synchronous spin and this returns false.
  bool StdoutOwnershipWait();

  std::vector<HeapFrame *> stdoutLockWaiters_;  // coroutines parked waiting for stdout ownership
  // Conditional ownership release (compare-exchange; false when hf no longer
  // owns the stream) + FIFO waiter wake.
  bool ReleaseStdoutOwnership(HeapFrame *hf);
  void WakeNextStdoutWaiter();
  void EraseStdoutLockWaiter(HeapFrame *hf);
  // Watcher registration (posted to the main loop - park sites run on workers).
  void RegisterStdinWatcherOnLoop();
  void EnsureStdinWatcher();
  void RegisterStdoutWatcherOnLoop();
  void EnsureStdoutWatcher();
  // Container synchronization (parallel runtime): List/Dict/Set have no
  // internal locking, and cross-thread container ops from worker coroutines
  // (freeloop's shared-dict queues) tore object identity - the same dict key
  // returned different list objects to two threads. Every container access
  // path takes this recursive lock for the duration of ONE operation, so a
  // container op is atomic and identity is preserved; cross-coroutine update
  // ORDERING remains the user's responsibility. Recursive: a
  // guarded instruction may fall through into a guarded handler. Uncontended
  // when the runtime is single-threaded (the guard is gated on mnParallel_).
  std::recursive_mutex containerMutex_;

 public:
  // Public so the native module API (module_api.cc) can take the same
  // container lock the interpreter's guarded ops use: a native append runs on
  // worker threads and must be excluded from concurrent guarded reads.
  class ContainerGuard {
   public:
    // `active` lets a caller conditionally scope the lock (e.g. only the
    // container-backed branches of a polymorphic op; the generator/native
    // branches execute user code that may park, and holding the lock across
    // a park would deadlock the runtime).
    explicit ContainerGuard(VM &vm, bool active = true) : vm_(vm) {
      if (active && vm_.mnParallel_) {
        vm_.containerMutex_.lock();
        held_ = true;
        // Protected-stack registration: the landing pad of a longjmp that
        // crossed this frame unlocks what the skipped destructor would have.
        // Members are always longjmp-safe, so the record is visible even
        // though the guard's C++ locals are gone.
        VMExec &exec = vm_.E();
        exec.lockLedger_.push_back(&vm_.containerMutex_);
      }
    }
    ~ContainerGuard() {
      if (held_) {
        vm_.containerMutex_.unlock();
        VMExec &exec = vm_.E();
        auto &ledger = exec.lockLedger_;
        for (size_t i = ledger.size(); i > 0; --i) {
          if (ledger[i - 1] == &vm_.containerMutex_) {
            ledger.erase(ledger.begin() + static_cast<ptrdiff_t>(i - 1));
            break;
          }
        }
      }
    }
    // Move-only transfer of the held-lock flag: a moved-from guard unlocks
    // nothing (held_ exchanged away), so the ownership is handed off exactly
    // once. Required for `std::optional<ContainerGuard>` to be movable - the
    // conditional-scope idiom in gc_children.h returns it by value, and both
    // MSVC and clang need the move constructor there (the copy is deleted).
    ContainerGuard(ContainerGuard &&other) : vm_(other.vm_), held_(std::exchange(other.held_, false)) {}
    ContainerGuard(const ContainerGuard &) = delete;
    ContainerGuard &operator=(const ContainerGuard &) = delete;
    ContainerGuard &operator=(ContainerGuard &&) = delete;

   private:
    VM &vm_;
    bool held_{false};
  };

 private:
  bool inputClosed_{false};                     // feedInput(void): EOF for every stdin reader
  std::vector<HeapFrame *> stdinBlockedCoros_;  // Coroutines blocked on stdin read
#ifdef _WIN32
  // Dedicated pipe-stdin reader thread (see StartStdinPipeReader). Owns the
  // blocking pipe I/O that must never run on VM/loop threads. hStdin is a
  // Win32 HANDLE (void * - windows.h is not included here).
  static void StdinPipeReaderLoop(VM *vm, void *hStdin);
  std::thread stdinPipeReader_;
  std::atomic<bool> stdinPipeReaderStop_{false};
  std::atomic<bool> stdinPipeReaderStarted_{false};
#endif
#ifdef _WIN32
  // Windows event-loop stdin path: strips a stream-head UTF-8 BOM that a
  // byte-mode pipe ReadFile may deliver split across reads (see stdin_bom.h).
  StdinBomStreamState stdinBomState_;
#endif
  // Starvation guard (RunAndBlock): steady-clock deadline (ms) for the next
  // time-gated PollStdinOnce while coroutine activity is continuous;
  // 0 = disarmed.
  uint64_t starvedStdinPollAtMs_{0};
  uint64_t starvedStdoutPollAtMs_{0};
  // The coroutine wrapping the entry module's code (created in Run()). While
  // main is parked (WAITING/SUSPENDED on time.sleep/yield), its live frames
  // sit in mainCoro_->stack; RunCoroSlice uses that frame as the module-var
  // sync partner so parked-regime coroutine writes reach main (and sibling
  // coroutines relay through it). Null outside Run(); mainCoro_ is never
  // E().currentCoro_'s sync partner (main is the sync authority).
  // Atomic: Run()'s tail clears it (after the entry coroutine is freed, so
  // the sync-partner path cannot see a dangling frame) while drain-mode
  // workers still read it at slice start and inside SyncModuleRootFromAttrs.
  std::atomic<HeapFrame *> mainCoro_{nullptr};
  // The exit-handler window anchor on main's frame: FinishCoro installs one
  // extra refcount unit when main completes (before the ownership unref that
  // would otherwise free the frame), and Run() releases it after
  // RunExitHandlers on every exit path. The flag makes the release a no-op
  // when main never reached completion (an OOM unwind skips FinishCoro, so
  // there is no anchored unit to drop). Set and cleared on the thread whose
  // stack unwinds through main's completion, so a plain bool is enough.
  bool exitHandlerAnchorHeld_{false};
  // Monotonic generator for HeapFrame::logCoroId (log C<id> tag); atomic so
  // ids stay unique once coroutine slices run on multiple scheduler threads.
  std::atomic<uint64_t> coroLogIdSeq_{0};

  // ==== M:N parallel runtime (AL_CO_MN / AL_CO_MAXPROCS) ====
  // AL_CO_MN selects the EXECUTION FORM:
  //   0        - single: one executor (main), no worker threads, never
  //              promotes (the legacy escape hatch);
  //   1/unset  - lazy (default): single until the first coroutine spawn
  //              promotes the runtime to the AL_CO_MAXPROCS ceiling at a
  //              quiescent point - a single-coroutine script never pays for
  //              workers it cannot use (container locks, GC quorum
  //              handshakes, thread memory);
  //   2        - eager: the full pool at startup (the pre-lazy behavior).
  // AL_CO_MAXPROCS (1..64, default: hardware count) is the POOL CEILING in
  // every form: the executor count (main included) the runtime may grow to.
  bool mnEnabled_{false};   // form != single
  bool mnParallel_{false};  // enabled && executor count > 1
  // Exit drain (AL_CO_EXIT_DRAIN, default on): when the drive target is the
  // main coroutine and it finished, run the still-runnable coroutines on
  // readyQueue_ round-robin until none is runnable - the same guarantees the
  // parallel form's worker drain gives its queues (a spawned child that is
  // runnable runs to completion or its next block; children blocked on I/O
  // stay parked and the process exits; a cancelled child runs and gets its
  // cancellation delivered like on a worker). AL_CO_EXIT_DRAIN=0 restores
  // the drop-at-exit behavior.
  bool exitDrain_{true};
  bool mnLazy_{false};  // form == lazy: promotion pending until first spawn
  int mnCeiling_{1};    // AL_CO_MAXPROCS: the post-promotion executor count
  // AL_CO_SCHED_STRESS=on: shrink slices + force worker hand-offs to widen race
  // windows (repro amplifier for low-probability M:N scheduling races).
  bool mnStress_{false};
  // Production: unbounded instruction budget (wall-clock + SysMon preemption
  // end the slice). Stress: tiny instruction slices as the race amplifier.
  int StressSliceSize() const { return mnStress_ ? kCoroYieldInterval / 8 : kCoroSliceUnbounded; }
  int mnWorkers_{1};  // current executor count (grows to mnCeiling_ at promotion)
  CoroScheduler *sched_{nullptr};
  std::vector<std::thread> mnThreads_;
#ifndef _WIN32
  // Workers launched with an explicit large stack (see kMnWorkerStackBytes):
  // the platform default for secondary threads (512 KiB on macOS) overruns
  // the nested-pump depth budget mid-chain and dies on the guard page before
  // the depth guard can throw its catchable error.
  std::vector<pthread_t> mnPthreadWorkers_;
#endif
  // Per-worker phase tag for hang diagnosis (watchdog dump): 0=pop-wait,
  // 1=safepoint-entry, 2=barrier-wait, 3=collecting_, 4=running-slice,
  // 5=enqueue. Index = workerId-1.
  std::vector<std::atomic<int> *> mnWorkerPhase_;
  // Serializes module-global visibility in parallel mode: SyncModuleAttr,
  // moduleVarsMirror_ and the attribute reads that back LoadGlobal run with
  // the same semantics as the single-threaded sync-partner protocol (races
  // between ALang coroutines remain the user's responsibility;
  // this lock only keeps the runtime's own store structures consistent).
  std::mutex globalVarsMutex_;
  // Serializes the cooperative stdout parking bookkeeping, which worker
  // threads (StdoutOwnershipWait/ReleaseStdoutOwnership) share with the
  // main-thread completion callbacks.
  std::mutex stdoutStateMutex_;
  // Guards orphanedTraces_ (side-exit evictions pushed from any executor).
  std::mutex jitOrphanMutex_;

  void MnConfigure();  // read AL_CO_MN / AL_CO_MAXPROCS (Run() start)
  void MnStartWorkers();
  // Spawn `count` worker threads (shared by the eager startup and the lazy
  // promotion); each worker self-registers in MnWorkerLoop's prologue.
  void SpawnMnWorkers(int count);
  // Lazy-form promotion (first coroutine spawn): grow the runtime from the
  // single-executor start to the AL_CO_MAXPROCS ceiling. Called from
  // SpawnCoroFromStack (the only coroutine-creation funnel) on the thread
  // running the spawn; safe mid-slice - the scheduler mutex serializes the
  // executor-count bump against the barrier quorum arithmetic, and any
  // pending round simply waits for the newly spawned workers to arrive at
  // their loop tops. Idempotent; one-way (no demotion).
  void MnPromote();
  void MnShutdownWorkers(bool drain = true);
  void MnWorkerLoop();
#ifndef _WIN32
  static void *MnWorkerTrampoline(void *arg);
#endif
  void MnEnterSafepointIfRequested();
  // Pool-exec safepoint membership (called from the RAII guard in
  // CallFunctionAndReturn on non-executor threads). Join runs before any
  // heap-touching op of the call; Leave runs on every exit path, completes a
  // pending quorum exactly like Go's entersyscall P-handback (notify, never
  // collects), and tolerates shutdown_/collecting_ states without blocking.
  void PoolQuorumJoin();
  void PoolQuorumLeave();
  // RAII: pool-exec safepoint membership spans the OUTERMOST
  // CallFunctionAndReturn on a non-executor thread (join before any heap op
  // of the call, leave on every exit path - normal return, yield
  // early-return, exception unwind). Nested calls skip it: the outer call
  // owns the membership. Executor threads (schedWorkerId_ >= 0) and runs
  // without a scheduler are no-ops.
  struct PoolQuorumGuard {
    VM *vm_;
    bool joined_{false};
    explicit PoolQuorumGuard(VM *vm) : vm_(vm) {
      if (vm_->sched_ == nullptr || vm_->E().schedWorkerId_ >= 0) {
        return;
      }
      if (vm_->E().poolQuorumDepth_++ != 0) {
        return;
      }
      vm_->PoolQuorumJoin();
      joined_ = true;
    }
    ~PoolQuorumGuard() {
      if (vm_->E().poolQuorumDepth_ > 0) {
        --vm_->E().poolQuorumDepth_;
      }
      if (joined_) {
        vm_->PoolQuorumLeave();
      }
    }
  };
  bool MnContainsRunnable(HeapFrame *hf) const;
  // Atomically remove hf from every scheduler queue (global + local deques).
  // Returns true when it was queued (the caller now owns its execution).
  bool MnPullIfQueued(HeapFrame *hf);
  bool MnCoroUnqueued(HeapFrame *hf);
  // Async preemption dispatcher (POSIX): raise SIGURG on every worker thread
  // and the VM thread. The handler flags each target thread's own TLS word;
  // interpreted slices end at the 64-instruction cadence check and compiled
  // traces yield at their next back-edge. Harmless for threads not running
  // VM code (the flag waits) and for native calls (deferred to completion).
  void SignalAllWorkersPreempt();
  // Park the current coroutine for a result wait WITHOUT touching
  // coroNativeContext: the waiter may be parked inside a native call that
  // needs its resume context preserved across the wait (http.serve).
  void MnParkForResult(HeapFrame *self);
  // Acquire-side completion check: reading a DONE coroutine's result slot
  // must be ordered after the worker's writes (mutex handoff in FinishCoro).
  bool MnIsDone(HeapFrame *hf);
  void EnqueueRunnable(HeapFrame *hf);
  void FinishCoro(HeapFrame *hf);  // DONE bookkeeping: wake result waiters, release queue ref
  // Release the exit-handler window anchor FinishCoro installed on main's
  // frame (no-op when main never reached completion). Called after
  // RunExitHandlers on every VM::Run exit path.
  void ReleaseExitHandlerAnchor(HeapFrame *mainCoro);
  // Primitive-state teardown without the ownership bookkeeping (the
  // classify-rethrow path; the queue sweep's FinishCoro completes the rest).
  void FinishCoroTeardownOnly(HeapFrame *hf);
  void MnWaitForResult(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline);
  // Release the observer pin this coroutine holds on hf (no-op unless pinned).
  void ReleaseResultPin(HeapFrame *self, HeapFrame *hf);
  // Timeout path: unregister self from hf.resultWaiters and drop the pin.
  void AbandonResultWait(HeapFrame *self, HeapFrame *hf);
  const std::vector<VMExec *> &RegisteredExecs();  // GC-root + introspection view (sched_ lock)
  std::vector<VMExec *> execSnapshot_;             // RegisteredExecs snapshot buffer (VM thread only)
  // Pool-thread execs (chunk callbacks on BlockingWorkQueue threads): lazily
  // created, traced as GC roots, freed at VM teardown.
  std::mutex poolExecMutex_;
  std::vector<VMExec *> poolExecs_;
  // Coroutines submitted for execution from non-executor threads (a pool
  // exec's RunFunctionToCompletion in single-worker mode, where readyQueue_
  // itself is coordinator-only). The coordinator merges these into
  // readyQueue_ at its next drive-loop top (every slice boundary); the
  // submitter also pokes the event loop so a pumping coordinator picks the
  // merge up immediately. Traced as GC roots while queued here.
  std::mutex externalSubmitMutex_;
  std::vector<HeapFrame *> externalSubmitCoros_;
  void DrainExternalSubmits();
  // Module-API host handshake: set (release) once Run() has published the
  // entry module, scheduler and mainCoro_; host threads driving ALang on
  // their own execs poll this (acquire) instead of racing those fields.
  // Tail-placed for the same reason as poolQuorumDepth_ above.
  std::atomic<bool> runReady_{false};
  std::thread::id mainThreadId_;
#ifndef _WIN32
  // pthread handle of the coordinator/main thread: the SIGURG target for
  // async preemption (std::thread::id is not convertible to a pthread).
  pthread_t vmPthread_{};
#endif
  // Safepoint GC rate limiting (parallel runtime): minimum interval between
  // stop-the-world collections, and timestamp of the last completed one.
  static constexpr int64_t kMinGcIntervalMs = 100;
  std::atomic<int64_t> lastGcCompletedMs_{0};
  // Quorum handoffs raised by a pool participant (its arrival, or a member's
  // leave, completed the GC safepoint quorum). Diagnostic counter, cumulative
  // over the VM's lifetime because Run() rebuilds the scheduler on every
  // call: the watchdog dump prints it and a guard asserts the handoff path
  // ran. Incremented under the scheduler lock.
  std::atomic<int64_t> poolHandoffCount_{0};
  // Deferred unobserved-fault record (parallel runtime): a faulted coroutine
  // whose handle nobody observed at completion. Reported at Run() end.
  std::atomic<bool> unobservedFault_{false};
  std::atomic<int> unobservedFaultCount_{0};
  // Coroutines currently mid-slice (claimed by a runner) across all threads.
  // The all-asleep deadlock check treats >1 as "a wakeup may still be
  // produced by another runner" and vetoes the verdict.
  std::atomic<int> mnRunningCoros_{0};
  // Workers inside the pop-run-post-slice window (the frame may be
  // re-enqueued but not yet visible in a queue): the quiescence check must
  // veto - a worker between slices is a waker in flight.
  std::atomic<int> mnWorkersBusy_{0};
  std::string unobservedFaultFile_;
  ssize_t unobservedFaultLine_{0};
  int unobservedFaultCol_{0};
  std::string unobservedFaultClass_;
  std::string unobservedFaultMsg_;  // RegisteredExecs snapshot buffer (VM thread only)
  // Guards the record fields above: a runner marks the fault while the
  // sysmon thread may snapshot it for the watchdog dump.
  std::mutex unobservedFaultMu_;

  // Fatal panic delivery (parallel runtime): a panicking worker must neither
  // dismantle the shared VM state (main may be executing on it) nor run the
  // exit sequence itself - exit()'s atexit/leak-check span leaves the
  // coordinator scheduling for hundreds of ms, so user code keeps running
  // after the panic printed and no teardown ever happens. The worker prints
  // the panic line, sets fatalPanicPending_, kicks the event loop, and stops
  // dispatching; the coordinator performs the teardown + exit at its next
  // scheduling point (drive-loop top, generator/waitAny loops, Run() tail).
  // fatalPanicHandled_ releases the panicking worker's bounded fallback wait
  // so the MnShutdownWorkers join in the kill path cannot block on it.
  std::atomic<bool> fatalPanicPending_{false};
  std::atomic<bool> fatalPanicHandled_{false};

  // SysMon service thread (sysmon.h): the always-on 500us observation loop
  // (slice preemption / retake / GC nudge) plus the classic watchdog
  // hang-abort checks (AL_VM_WATCHDOG). Heartbeat() is called at the top of
  // every RunCoroUntilDone iteration; if the heartbeat goes stale (full
  // mode), the sysmon thread dumps full state and aborts after escalating
  // through its preempt rounds. Workers read it at slice start to decide
  // whether to note progress, and Run()'s exit paths clear it before the
  // worker join - hence atomic.
  SysMon sysmon_;
  std::atomic<bool> sysmonActive_{false};

  // Capability gate policy (host-injected at startup). Script code may only
  // NARROW the effective policy at runtime (capability.revoke and the
  // quota/budget lowering API); narrowing runs on M:N worker threads while
  // other workers check the policy, so every access takes capabilityMutex_.
  CapabilityPolicy capabilityPolicy_;
  mutable std::mutex capabilityMutex_;
  // Verification runtime state (host-injected; default empty/real).
  bool virtualClock_{false};
  std::atomic<int64_t> virtualMonoNs_{0};
  int64_t virtualWallBaseNs_{0};
  int64_t virtualMonoBaseNs_{0};
  mutable std::mutex virtualClockMutex_;
  std::condition_variable virtualClockCv_;
  bool randomSeeded_{false};
  std::mutex randomMutex_;
  std::mt19937_64 rng_{std::random_device{}()};
  std::string tempRoot_;
  std::string cacheRoot_;
  mutable std::mutex runtimeRootsMutex_;
  bool policyLocked_{false};
  std::string policySource_{"default"};
  // Sandbox state is always an explicit object in the effective policy: a
  // host doing preflight reads "applied" rather than distinguishing a null
  // field from a JSON parse of "null".
  std::string sandboxInfoJson_{"{\"status\":\"disabled\",\"backend\":\"none\"}"};
  std::string watchdogDumpMode_{"full"};
  std::string watchdogDumpPath_;
  int eventFd_{-1};
  mutable std::mutex eventMutex_;
  mutable std::mutex sessionMutex_;
  std::string sessionId_;
  bool deterministicScheduler_{false};
  struct FaultRule {
    std::string operation;
    std::string target;
    int err{0};
    int remaining{-1};  // -1 = unlimited
    long long windowMs{0};
    // Window start in the VM's monotonic clock domain (the injected virtual
    // clock when one is active), so a rule's window passes only when the
    // host advances the virtual time past it. -1 = not stamped yet: the
    // stamp happens at the first check, in the clock domain the run is in
    // by then.
    int64_t startedAtNs{-1};
  };
  mutable std::mutex faultMutex_;
  std::vector<FaultRule> faultRules_;
  mutable std::mutex managedProcessMutex_;
  std::map<long, long> managedProcesses_;
#if !defined(_WIN32)
  // Write end of the channel to the process guardian, guarded by
  // managedProcessMutex_; -1 while no guardian is running.
  int processGuardianFd_{-1};
#endif
  int brokerFd_{-1};
#if defined(_WIN32)
  void *brokerHandle_{nullptr};
#endif
  std::string brokerToken_;
  std::string brokerPolicyDigest_;
  mutable std::mutex brokerMutex_;
  bool brokerLost_{false};
  // Wall-clock run budget (0 = none); hard budgets abort, soft budgets throw.
  long timeoutBudgetMs_{0};
  bool timeoutHard_{false};
  // Resource-quota storage (see SetResourceQuotas). Ceilings are
  // runtime-lowerable through capability.setQuota; the atomics keep a
  // lowering from one worker race-free against readers on the cadence
  // window, the spawn ceiling, and the write paths. 0 = unlimited.
  std::atomic<long> maxOutputBytes_{0};
  std::atomic<long> maxFsWriteBytes_{0};
  std::atomic<long> maxCoroutines_{0};
  std::atomic<long> maxHeapBytes_{0};
  // Quota counters.
  std::atomic<int64_t> outputBytesWritten_{0};
  std::atomic<int64_t> liveCoroCount_{0};
  // Armed at Run() start when a budget is set: the dispatch cadence checks
  // it for the soft (catchable BudgetExceededError) path, and the sysmon
  // poll thread checks it for the hard (dump+abort) path so a budget that
  // expires inside a native call still terminates. capability.shortenTimeout
  // re-arms it earlier mid-run (CAS-minimum), so the deadline is atomic.
  std::atomic<std::chrono::steady_clock::time_point> runBudgetDeadline_{};
  // True when the wall-clock budget has expired (sticky, set by the cadence
  // check or the sysmon poll; consumed by both).
  bool RunBudgetExpired() const {
    const auto deadline = runBudgetDeadline_.load(std::memory_order_relaxed);
    return deadline != std::chrono::steady_clock::time_point{} && std::chrono::steady_clock::now() >= deadline;
  }

  // True while the coordinator thread is blocked inside a full event-loop
  // wait (VMBlockingPump / RunCoroUntilDone's blocking RunEventLoop). The
  // single-worker EnqueueRunnable path pushes readyQueue_ directly (no
  // concurrent access), but a push from an event-loop callback - timer or
  // native completion resuming a parked coroutine - lands while the
  // coordinator waits INSIDE RunEventLoop on this same thread; without a
  // stop the loop keeps waiting and the READY coroutine is undriven until
  // the next unrelated event (undriven waitAll worker, AL_CO_MAXPROCS=1).
  // Same-thread callbacks read this flag to decide on a stop kick.
  std::atomic<bool> coordinatorPumping_{false};

  // Coroutine exception info - preserved across stack swap for diagnostic propagation

  // Native module cache - maps module name to dlopen handle + namespace Object
  struct NativeModuleEntry {
    void *dlopenHandle{nullptr};
    Object *namespaceObj{nullptr};
    LangModuleApi *api{nullptr};  // Heap-allocated, persistent API struct for native func calls
  };
  std::unordered_map<std::string, NativeModuleEntry> nativeModuleCache_;

  // Input queue: fed by feedInput() and the stdin delivery paths, consumed by
  // input() / readLine() / readRaw() / >: (entry kinds: see InputChunk).
  mutable std::mutex stdinMutex_;  // guards inputQueue_ / inputClosed_ / stdinBlockedCoros_
  std::deque<InputChunk> inputQueue_;
  std::string ReadInputLine();
  // Atomically drain up to n bytes from inputQueue_ (parallel-safe); returns
  // [bytes, eofSeen].
  std::pair<std::string, bool> DrainInputQueueBytes(size_t n);
  QueueLineResult ConsumeInputQueueLine(std::string &out);
  // Lock-held cores of the two queue consumers above: callers that must make
  // their drain decision and the stdin park registration atomic against a
  // concurrent push call these with stdinMutex_ already acquired (the
  // lost-wakeup window otherwise sits between the drain and the registration).
  std::pair<std::string, bool> DrainInputQueueBytesLocked(size_t n);
  QueueLineResult ConsumeInputQueueLineLocked(std::string &out);
  // Synchronous stdin line read for contexts where event-driven waiting is
  // unavailable or wrong: sync-safe stdin on POSIX (StdinReadsSync --
  // regular files and non-tty char devices)
  // and the non-coroutine fallback. Drains queued feedInput bytes first
  // (FIFO before stream bytes), then reads the stream byte-by-byte until a
  // line terminator (\n, \r, or a kept \r\n/\n\r pair) or EOF. The returned
  // line KEEPS its terminator; "" means EOF with no bytes. Stream-sourced
  // bytes are BOM-stripped (queue bytes are not -- matching the queue path).
  std::string SyncReadLineKeepTerminator();

  // Builtin helpers for intrinsics
  std::string ReprValue(const Slot &val, int depth = 0);
  bool IsTruthy(const Slot &val);
  // Shared truth table for condition contexts (JumpTrue/JumpFalse/unary-not);
  // defined inline next to UNARY_NOT_OP below. Returns false when the slot
  // type is not usable as a condition.
  static bool SlotConditionTruth(const Slot &val, bool &out);
  Slot CallSlotFunction(const Slot &funcSlot, const std::vector<Slot> &args);

  // === Optimized instructions (instruction_opt.list order) ===
  void InstBinaryAddConst(ssize_t offset) __attribute__((always_inline));
  void InstBinarySubConst(ssize_t offset);
  void InstBinaryMulConst(ssize_t offset);
  void InstBinaryDivConst(ssize_t offset);
  void InstCompareJumpTrue(ssize_t offset);
  void InstCompareJumpFalse(ssize_t offset);
  void InstCompareLocalConstJumpFalse(ssize_t offset);
  void InstLoadLocalReturn(ssize_t offset);
  void InstBinaryAddReturn(ssize_t offset);
  void InstIncLocal(ssize_t offset);
  void InstIncLocalInt(ssize_t offset) __attribute__((always_inline));
  void InstIncLocalFloat(ssize_t offset);
  void InstArithAddLocal(ssize_t offset) __attribute__((always_inline));
  void InstArithSubLocal(ssize_t offset);
  void InstArithMulLocal(ssize_t offset);
  void InstArithDivLocal(ssize_t offset);
  void InstDecLocalInt(ssize_t offset);
  void InstDecLocalFloat(ssize_t offset);
  void InstMulLocalInt(ssize_t offset);
  void InstMulLocalFloat(ssize_t offset);
  void InstDivLocalInt(ssize_t offset);
  void InstDivLocalFloat(ssize_t offset);
  void InstCompareLocalLocalJumpFalse(ssize_t offset) __attribute__((always_inline));
  void InstTailCallSelf(ssize_t offset);
  void InstStoreLocalFast(ssize_t offset) __attribute__((always_inline));
  void InstBinaryAddInt(ssize_t offset);
  void InstBinarySubInt(ssize_t offset);
  void InstBinaryMulInt(ssize_t offset);
  void InstBinaryModInt(ssize_t offset);
  void InstBinaryMulConstInt(ssize_t offset);
  void InstBinaryDivConstInt(ssize_t offset);
#pragma GCC diagnostic pop

  void PrepareArguments(Frame &topFrame, const std::vector<Argument> &args);

  SlotStack &CurrentStack();
  std::vector<Slot> &LocalVars();
  std::vector<Slot> &GlobalVars();

  std::unordered_map<std::string, Slot> &names();

  GcStringPool &stringPool();

  const StableVector<Code> &codes() const;
  const Code &code() const;

  const std::vector<std::string> &LocalSyms() const;
  uint32_t LocalSymInternId(ssize_t offset);
  const std::vector<std::string> &GlobalSyms() const;

  const std::vector<Constant> &consts() const;
  const std::vector<InstCall> &insts() const;

  Slot *FindLoadedName(const std::string &str, bool *fromFrameVars = nullptr);
  bool SetLoadedName(const std::string &str, Slot &&slot);

  // Loop-body binding reset support: a slot the loop body creates whose body
  // also reads it before the first top-level assignment gets a ResetSlot
  // instruction at each iteration start. Reading such a slot before the
  // assignment is a NameError ("not defined symbol"), never a fall-through
  // to an outer frame's same-name binding (the body binding shadows it) and
  // never a stale value from the previous iteration.
  bool IsResetSlot(ssize_t offset);
  [[noreturn]] void ThrowResetSlotReadError(ssize_t offset);

  // True when the slot's binding is owned by a block of the current MODULE
  // code: the namespace sync paths (store-time attrs sync, main-module
  // mirror, the module-body exit back-fill) must skip it. The binding ends
  // at block or loop exit; the namespace would otherwise keep the last value
  // of an ended binding readable through dynamic lookup, and a later
  // block's same-name binding would look like a namespace write.
  bool IsBlockScopedSym(ssize_t offset);

  const std::string &filename() const;

 public:
  // Trackable containers (container read/write observation).
  // The tracked test is one header-flag mask (fast path); the callbacks live
  // in the container data's lazily allocated ContainerObservers.
  // One relaxed header-flag test; inline so hot paths (.len, native element
  // loops, iterator consumption) pay a load+and instead of a call when the
  // container is not tracked.
  bool ContainerTracked(const GcHeader *h) const {
    return h != nullptr && (h->sweepGrace.load(std::memory_order_relaxed) & kContainerTrackedFlag) != 0;
  }
  void SetContainerTracked(GcHeader *h, bool on);
  // Fire the write observer (if registered): callback([container, op, key,
  // newValue, oldValue]). Reads the callbacks through the container's own
  // observers (the temp root guards the container across the nested
  // execution). oldValue is the value the write replaced; void when the
  // write inserted (a new dict key, a list gap fill) or when the operation
  // has no single previous element (append, insert, clear, sort, reverse,
  // pop, remove). Callbacks that declare fewer parameters simply do not
  // receive the trailing arguments.
  void NotifyContainerWrite(Object *container, const char *op, const Slot &key, const Slot &newValue,
                            const Slot &oldValue, bool detachChild = false);
  // A pop/remove hands the removed child out of the container: the observers
  // the child inherited from this parent detach (mainstream detach semantics
  // - a detached subtree stops reporting to the old parent's watcher).
  // Observer functions the child registered directly (different function
  // objects from the parent's) stay in effect.
  void DetachObserversFromChild(Object *parent, Object *child);
  // Fire the read observer: callback([container, key]).
  void NotifyContainerRead(Object *container, const Slot &key);
  // One read event for a length/size dependency, keyed "#len": len(c) and
  // c.len depend on the container's size without reading any element, and a
  // dependent must still observe that dependency (the container observation rules).
  void NotifyContainerLen(Object *container);
  // Per-element read events for every element the container currently holds
  // (list indexes, dict keys, set members). Callers that consume the whole
  // content natively (min/max/sum/sorted/repr/json encoding, concatenation)
  // fire these so a content dependency stays observable; zero cost when the
  // container is not tracked (one header-flag test in the helper).
  void NotifyContainerContentRead(Object *container);
  // Registers observeWrite/observeRead callbacks on a container (or clears
  // with a void fn). Also sets/clears the tracked header flag and forces the
  // intMode flush (a tracked int list must be a cycle candidate).
  void AttachContainerObservers(Object *container, bool isWrite, const Slot &fn);
  // Lazily attaches THIS container's observer set to a child container read
  // out of / written into a tracked parent (deep state tracking).
  void PropagateObserversToChild(Object *parent, Object *child);
  // Same propagation keyed by the written value: a value that is not a list,
  // dict or set is not a child container and is left alone.
  void PropagateObserversToChild(Object *parent, const Slot &value);
  // Read event for one element the container hands to the program: a method
  // result, a callback argument, a loop variable or an iterator yield. After
  // the event it registers the container's observers on the element when that
  // is a list, dict or set. A read path that only consumes an element
  // internally (a scan, a render, a bulk copy) keeps calling
  // NotifyContainerRead, which raises the event alone.
  void NotifyContainerElementRead(Object *container, const Slot &key, const Slot &element);

  friend int64_t lang::jit::JitCallMethodRuntime(int64_t, int64_t, int64_t, int64_t, int32_t *, int64_t);
  friend int64_t lang::jit::JitDelegateMethodDispatch(lang::vm::VM *, uint32_t, int64_t, int64_t, int32_t *);
  friend int64_t lang::jit::JitLoadGlobal(int64_t, int32_t *);
  friend int64_t lang::jit::JitNewObject(int64_t, int64_t, int64_t, int32_t *);
  friend void lang::jit::JitSideExitHandler(size_t, uint32_t, uint32_t, uint32_t);
  const std::vector<std::string> &GetScriptOpts() const { return scriptOpts_; }
  // Public read-only access to the module registry (for sys.modules())
  const std::unordered_map<std::string, size_t> &GetModuleRegistry() const { return moduleRegistry_; }
  // Namespace object of an initialized source or precompiled module, or
  // nullptr while the VM has not finished loading it. The cache is written
  // when a module body frame retires, hence the import lock.
  Object *LoadedModuleNamespace(const std::string &moduleName) {
    std::lock_guard<std::mutex> lock(moduleImportMutex_);
    auto it = moduleRegistry_.find(moduleName);
    if (it == moduleRegistry_.end()) {
      return nullptr;
    }
    auto cached = moduleCache_.find(it->second);
    return cached != moduleCache_.end() ? cached->second.GetObject() : nullptr;
  }
  // Public read-only access to native module cache (for sys.modules())
  const std::unordered_map<std::string, NativeModuleEntry> &GetNativeModuleCache() const { return nativeModuleCache_; }
  // Shared loader behind InstImportNativeModule: cache-hit returns the
  // namespace, otherwise find/dlopen/init/caches it. Returns a borrowed
  // namespace pointer; throws ImportError on failure.
  Object *EnsureNativeModuleLoaded(const std::string &moduleName);
  // Public wrapper around the private CallNative for module-api helpers
  // (e.g. Import plus Call reaches a function of another native module).
  Slot CallNativePublic(LangNativeFunc nativeFunc, LangModuleApi *apiStruct, void *data, LangSlot *langArgs, int argc,
                        bool *yielded) {
    return CallNative(nativeFunc, apiStruct, data, langArgs, argc, yielded);
  }
  // Value of one declared argument default of a function. The module API's
  // keyword-call path fills the parameters an ALang callee leaves unfilled
  // with it.
  Slot DefaultArgumentValue(const Constant &cons) { return ConvertConstType(cons); }
  // Parameter names of a compiled function, for the module API's keyword-call path.
  const std::vector<std::string> &FunctionArgNames(size_t codeIndex) const { return codes_[codeIndex].argNames; }
  // Declared default of one parameter of a compiled function. Returns false
  // and leaves value untouched when the parameter has no default.
  bool FunctionArgDefault(size_t codeIndex, size_t paramIndex, Slot &value) {
    if (paramIndex >= codes_[codeIndex].argDefaults.size()) {
      return false;
    }
    const Constant &def = codes_[codeIndex].argDefaults[paramIndex];
    if (!HasArgDefault(def)) {
      return false;
    }
    value = ConvertConstType(def);
    return true;
  }
  // Native bindings on ALang classes (the BindMethod and BindConstructor
  // entries of the module API). The class value is identified by its code
  // index; value is the native function value built from the registration
  // row. LANG_INVALID_ARG when the class already has an ALang method of that
  // name, or already carries a binding under it.
  LangStatus BindNativeMethod(size_t classCodeIndex, const std::string &name, uint32_t methodId, Slot value);
  LangStatus BindNativeConstructor(size_t classCodeIndex, Slot value);
  // Runs the constructors bound to the class chain of a freshly built
  // instance, base classes first, with the construction arguments.
  void RunNativeConstructors(Object *obj, size_t classCodeIndex, const Slot *args, size_t argc);
  // Callback registration of the module API's OnShutdown entry. The
  // callbacks run once, last registered first, when the VM shuts down.
  void AddShutdownCallback(LangModuleApi *api, void (*cb)(LangModuleApi *api, void *ctx), void *ctx);
  void RunShutdownCallbacks();
  // Consume the api state's pending error report and raise the equivalent
  // typed exception (className, message, ext attrs; SystemExit stays
  // uncatchable under the capability gate) inside the VM's own frames at
  // the native-call boundary. The caller has already cleaned up the call
  // scope resources and discarded the returned value.
  void RaisePendingNativeError(LangModuleApi *apiStruct);
  const std::string &GetScriptFilename() const { return scriptFilename_; }
  void SetScriptOpts(const std::vector<std::string> &opts) { scriptOpts_ = opts; }
  void SetScriptFilename(const std::string &fn) { scriptFilename_ = fn; }
  void SetJitEnabled(bool enabled) { jitEnabled_ = enabled; }

  // Exit leak canary embedder switches (see gc_canary.cc): enable the
  // teardown census without the AL_GC_LEAKCANARY env var and override the
  // report path (a full file path; empty = the crash dump dir default).
  // Call before Run().
  void SetGcLeakCanary(bool on) { GcCollector::instance().EnableLeakCanary(on); }
  void SetGcLeakCanaryReportPath(const std::string &path) { GcCollector::instance().SetLeakCanaryReportPath(path); }

  // Allocation-site report helper (gc_sites.cc): resolve a recorded
  // (codeIndex, pc) pair to "<sourceFile>:<lineno>" (the GetCurrentLineno
  // convention: pc indexes 1..insts.size()). False when out of range.
  bool AllocSiteSourceLine(size_t codeIndex, size_t pc, std::string &out) const {
    if (codeIndex >= codes_.size()) {
      return false;
    }
    const Code &code = codes_[codeIndex];
    if (pc < 1 || pc > code.insts.size()) {
      return false;
    }
    const int lineno = code.insts[pc - 1].lineno;
    if (lineno <= 0) {
      return false;
    }
    out = (code.sourceFile.empty() ? std::string("<unknown>") : code.sourceFile) + ":" + std::to_string(lineno);
    return true;
  }

  // The calling thread's current VM frame (codeIndex, pc), for the
  // allocation-site tracker (same depth-bound discipline as the ref-ring
  // recorder). False outside a VM slice (no frame on this thread). Class
  // -init frames are pushed BY InstNewObject around the allocation, so the
  // creation site is the caller frame below them.
  bool CurrentAllocSite(size_t &code, uint32_t &pc) const {
    const VMExec &e = E();
    if (e.frameDepth_ == 0 || static_cast<size_t>(e.frameDepth_) > e.frameStack_.size() || e.frame_ == nullptr) {
      return false;
    }
    const Frame *f = e.frame_;
    if (f->type == CodeClass && e.frameDepth_ >= 2) {
      f = &e.frameStack_[e.frameDepth_ - 2];
    }
    code = f->code;
    pc = static_cast<uint32_t>(f->pc);
    return true;
  }

  // Root-unit ledger helper for the rc audit (defined in gc_root_walk.h):
  // counts the coordinator exec's root surfaces once - ForEachRootSlot
  // enumerates them twice and unit accounting subtracts this pass.
  void CountCoordinatorExecUnits(std::unordered_map<GcHeader *, int64_t> &expected);
  bool IsJitEnabled() const { return jitEnabled_; }
  void SetJitDump(bool enabled) { jitDump_ = enabled; }
  bool IsJitDump() const { return jitDump_; }

  // True while ALang code executes inside a nested native invocation (a
  // callback such as a streaming chunkCb running on the caller's stack while
  // the outer native call is still in flight). Blocking is refused in that
  // state - see E().nestedNativeDepth_.
  int nestedNativeDepth() const { return E().nestedNativeDepth_; }

  // JIT back-edge tick (LangJitLoopTick): true when the enclosing coroutine
  // slice must yield - wall-time deadline exceeded or a nested native
  // callback blew the deadline. Sets E().coroYieldRequested_ when returning true.
  bool JitTickShouldYield();

  int GetCurrentLineno() {
    if (E().frame_ != nullptr && E().frame_->pc > 0 && E().frame_->pc <= insts().size()) {
      return insts()[E().frame_->pc - 1].lineno;
    }
    return 0;
  }

  int GetCurrentColStart() {
    if (E().frame_ != nullptr && E().frame_->pc > 0 && E().frame_->pc <= insts().size()) {
      return insts()[E().frame_->pc - 1].colStart;
    }
    return -1;
  }

  int GetCurrentColLen() {
    if (E().frame_ != nullptr && E().frame_->pc > 0 && E().frame_->pc <= insts().size()) {
      int len = insts()[E().frame_->pc - 1].colLen;
      return len >= 0 ? len : 1;
    }
    return 1;
  }

  const std::string &GetCurrentFileName() { return filename(); }

  // Guiding-error helpers: closest known name for a failed lookup, or ""
  // when nothing is close enough (see common/spell.h). Candidates for
  // symbols come from the active frame stack's code symbols, module
  // namespace attrs, and the compiler intrinsic table; attribute
  // suggestions come from the object's class layout and attrs map.
  std::string SuggestLoadedName(const std::string &name);
  std::string SuggestAttrName(Object *obj, const std::string &name);

  // ALang-level call stack for the top-level uncaught-exception report:
  // every active frame as "at <function> (<file>:<line>)", innermost first.
  // Mirrors the watchdog's per-coroutine frame walk so a failed script shows
  // the whole call chain instead of only the throw point. Empty when the
  // AL_STACKTRACE env opt-out is set ("0"/"off"/"false").
  std::string FormatAlangStackTrace(size_t maxFrames = 32);

  // Captured-form call stack used by the exception surfaces (e.stack,
  // e.traceback(), traceback(e)) and by the uncaught report. Frames are
  // plain (code-table index, pc) pairs resolved on read; at most
  // kMaxExceptionStackFrames are kept, totalDepth records the depth at
  // capture time.
  void CaptureAlangStackFrames(ExceptionCallStack &out, size_t maxFrames = kMaxExceptionStackFrames);
  // Renders a captured call stack in the uncaught-report format.
  std::string RenderAlangStackFrames(const ExceptionCallStack &stack);
  // Fills info->stack from the live frames when the exception does not
  // carry one yet (a rethrow or a redelivered coroutine fault keeps its
  // original chain).
  void AttachExceptionCallStack(ExceptionInfo *info);
  // e.stack as ALang values: a list of dicts with the keys codeName,
  // filename and lineno, innermost first (empty list when nothing captured).
  Slot ExceptionStackToSlots(const ExceptionCallStack &stack);
  // Captures the live frames for an exception that reaches a handler search
  // (unless the exception already carries a chain) and stamps them on it, so
  // a rethrow through further searches keeps the original chain.
  void TakeExceptionCallStack(Exception &ex, ExceptionCallStack &out);

  // === Capability gate (execution governance, design/ai_safety_plan.md) ===
  // The allow-side policy is injected before Run(). Script code may narrow
  // it at runtime through the capability module; SetCapabilityPolicy and
  // every check take capabilityMutex_ so a narrowing from one M:N worker
  // never races a check on another. Checks return Allow/Deny/Audit;
  // EnforceCapability turns Deny into a catchable CapabilityError and Audit
  // into a stderr event line. Every check short-circuits to Allow when the
  // gate is disabled.
  void SetCapabilityPolicy(const CapabilityPolicy &policy);

  // === Verification runtime support (host-injected before Run) ===
  void SetDeterministicRuntime(bool enabled) { deterministicScheduler_ = enabled; }
  bool DeterministicRuntime() const { return deterministicScheduler_; }
  void SetVirtualClock(int64_t wallEpochNs, int64_t monoStartNs = 0);
  void SetDeterministicClock(int64_t wallEpochNs, int64_t monoStartNs = 0) {
    SetVirtualClock(wallEpochNs, monoStartNs);
  }
  void ClearVirtualClock();
  bool VirtualClockEnabled() const { return virtualClock_; }
  int64_t WallNowNs() const;
  int64_t MonotonicNowNs() const;
  void AdvanceVirtualTime(int64_t ms);
  void AdvanceTime(int64_t ms) { AdvanceVirtualTime(ms); }
  void PumpVirtual();
  void Pump() { PumpVirtual(); }
  void RunUntilIdle() { PumpVirtual(); }
  void WaitVirtualTime(int64_t targetMonoNs);
  // Clock of the language-level timeouts (wait, select and result deadlines):
  // under a host-driven virtual clock it reads the virtual monotonic time, so
  // a timeout passes only when the host advances time to it; otherwise it is
  // the steady clock. Time points of this clock compare with each other only.
  std::chrono::steady_clock::time_point TimeoutNow() const {
    if (virtualClock_) {
      return std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(MonotonicNowNs()));
    }
    return std::chrono::steady_clock::now();
  }
  void SetRandomSeed(uint64_t seed);
  uint64_t NextRandomU64();
  void SetTempRoot(const std::string &root);
  std::string TempRoot() const;
  const char *TempRootCStr() const { return tempRoot_.c_str(); }
  void SetCacheRoot(const std::string &root);
  std::string CacheRoot() const;
  const char *CacheRootCStr() const { return cacheRoot_.c_str(); }
  void SetPolicyLocked(bool locked) { policyLocked_ = locked; }
  bool PolicyLocked() const { return policyLocked_; }
  void SetPolicySource(const std::string &source) { policySource_ = source; }
  std::string PolicySource() const { return policySource_; }
  void SetSandboxInfo(const std::string &infoJson) {
    sandboxInfoJson_ = infoJson.empty() ? "{\"status\":\"disabled\",\"backend\":\"none\"}" : infoJson;
  }
  std::string SandboxInfoJson() const { return sandboxInfoJson_; }
  void SetWatchdogDumpMode(const std::string &mode) { watchdogDumpMode_ = mode; }
  std::string WatchdogDumpMode() const { return watchdogDumpMode_; }
  void SetWatchdogDumpPath(const std::string &path) { watchdogDumpPath_ = path; }
  std::string WatchdogDumpPath() const { return watchdogDumpPath_; }
  void SetEventFd(int fd) { eventFd_ = fd; }
  bool HasEventSink() const { return eventFd_ >= 0; }
  void EmitEvent(const std::string &type, const std::string &detailsJson = "null");
  void EmitExceptionEvent(const std::string &type, const std::string &className, const std::string &message,
                          const std::string &file, long line, uint64_t coroId = 0, const std::string &taskSource = "");
  void AddFaultRule(const std::string &operation, const std::string &target, int err, int count,
                    long long windowMs = 0);
  int FaultCheck(const std::string &operation, const std::string &target);
  bool FaultActive() const {
    std::lock_guard<std::mutex> lk(faultMutex_);
    for (const auto &rule : faultRules_) {
      if (rule.remaining != 0) {
        return true;
      }
    }
    return false;
  }
  void RegisterManagedProcess(long pid, long pgid);
  void UnregisterManagedProcess(long pid);
  bool IsManagedProcess(long pid) const;
  long ManagedProcessGroup(long pid) const;
  void ReapManagedProcesses();
#if !defined(_WIN32)
  // Starts the process guardian on demand and hands it one registration or
  // release. The guardian is a separate process that kills every registered
  // process group once the interpreter exits, which is the only reaping path
  // that survives an external SIGKILL of the interpreter itself.
  void EnsureProcessGuardian();
  void NotifyProcessGuardian(char op, long pid, long pgid);
  void ShutdownProcessGuardian();
#endif
  bool ConnectPermissionBroker(const std::string &endpoint, const std::string &policyDigest, std::string *error);
  int BrokerDecide(const std::string &capability, const std::string &resource);
  std::string EffectivePolicyJson() const;
  std::string PolicyDigest() const;
  // Locked copy for readers outside the check paths (capability.query and
  // friends): the reference form would race a concurrent narrowing.
  CapabilityPolicy SnapshotCapabilityPolicy() const;
  // True when gated mode is active (exit() uncatchable, handler budgets).
  bool CapabilityGateEnabled() const;
  // Wall-clock budget for the whole run (ms; 0 = none). Soft budgets throw
  // the catchable BudgetExceededError at tick checkpoints; hard budgets
  // escalate to the watchdog's dump+abort terminal.
  void SetTimeoutBudget(long timeoutMs, bool hard) {
    timeoutBudgetMs_ = timeoutMs;
    timeoutHard_ = hard;
  }
  long TimeoutBudgetMs() const { return timeoutBudgetMs_; }
  bool TimeoutHard() const { return timeoutHard_; }
  // Hard-budget terminal escalation (dispatch cadence -> watchdog abort).
  void SysMonAbortRunBudget() { sysmon_.AbortRunBudgetExpired(); }
  // Gated-mode per-handler wall-clock cap for the exit-handler run (ms).
  static constexpr int64_t kExitHandlerBudgetMs = 2000;

  // Resource quotas (design/ai_safety_plan.md section 4; host-injected, 0 = off).
  // output: bytes pushed to fd 1 (eprint/stderr is not counted); fsWrite:
  // per-call fs write size; coroutines: live-coroutine ceiling; heap: GC
  // slab footprint ceiling (cadence/sysmon checked). Script code can lower
  // these at runtime via capability.setQuota (narrow-only).
  void SetResourceQuotas(long maxOutputBytes, long maxFsWriteBytes, long maxCoroutines, long maxHeapBytes) {
    maxOutputBytes_.store(maxOutputBytes, std::memory_order_relaxed);
    maxFsWriteBytes_.store(maxFsWriteBytes, std::memory_order_relaxed);
    maxCoroutines_.store(maxCoroutines, std::memory_order_relaxed);
    maxHeapBytes_.store(maxHeapBytes, std::memory_order_relaxed);
  }
  long MaxOutputBytes() const { return maxOutputBytes_.load(std::memory_order_relaxed); }
  long MaxFsWriteBytes() const { return maxFsWriteBytes_.load(std::memory_order_relaxed); }
  long MaxCoroutines() const { return maxCoroutines_.load(std::memory_order_relaxed); }
  long MaxHeapBytes() const { return maxHeapBytes_.load(std::memory_order_relaxed); }

  // Runtime governance setters (capability module): narrow-only, script
  // reachable, effective immediately. NarrowQuota lowers one ceiling
  // (CAS-monotonic: concurrent lowerings never resurrect a higher value,
  // 0 = unlimited on the current side); ShortenRunBudget moves the run
  // deadline earlier (CAS-minimum; arms a self-imposed budget when the
  // host set none); LowerSliceBudget lowers the per-slice wall-clock
  // budget. All return false when the call would widen or repeat.
  bool NarrowQuota(RuntimeQuota which, long ceiling);
  void ShortenRunBudget(long ms);
  bool LowerSliceBudget(int ms);
  long RuntimeQuotaCeiling(RuntimeQuota which) const;
  long SliceBudgetMs() const { return coroSliceBudgetMs_.load(std::memory_order_relaxed); }

  // capability.revoke backend: irreversibly narrow the policy.
  // Empty resource revokes the whole door (toggle form); fs paths, net
  // hosts, env names, and native module names append to their deny lists
  // (deny wins over allow and over the blanket flags). Deny lists apply to
  // ungated runs too; already-open handles are not closed (Node revoke
  // semantics, documented).
  void RevokeCapability(CapabilityKind kind, const std::string &resource);
  bool IsToggleRevoked(CapabilityKind kind) const;
  // True when the native-call boundary must render args for a decision:
  // the gate is active, a revocation list is active, or the fs write-size
  // quota is set. Takes capabilityMutex_ (reads the revocation lists).
  bool CapabilityGateActive() const;

  // Unlocked toggle-revocation probe for the Check* helpers (they already
  // hold capabilityMutex_); the public IsToggleRevoked locks.
  bool IsToggleRevokedUnlocked(CapabilityKind kind) const;

  CapabilityDecision CheckFsPath(const std::string &path, bool write);
  CapabilityDecision CheckNetHost(const std::string &host, bool listen);
  // Unix-domain socket path connect: same lists as the net.connect host
  // rules, matched EXACTLY against the path (no host suffix folding, no
  // case folding) so a path grant cannot widen into a different spelling
  // on case-sensitive filesystems.
  CapabilityDecision CheckUnixSocketPath(const std::string &path);
  CapabilityDecision CheckEnvName(const std::string &name, bool write);
  // Whether a child process of this run may inherit the host environment
  // variable `name`: the env.read decision of an enforcing, denying policy.
  // Ungated, allow-all, doors-open and audit runs hand down everything.
  bool MayInheritEnv(const std::string &name);
  CapabilityDecision CheckSpawn(const std::string &executable);
  CapabilityDecision CheckToggle(CapabilityKind kind);
  CapabilityDecision CheckNativeModuleLoad(const std::string &moduleName);
  // `spawnEvent` false suppresses the process_spawn_denied companion event
  // for a run.spawn denial that is not a process creation (os.kill targets).
  void EnforceCapability(CapabilityDecision decision, CapabilityKind kind, const std::string &resource,
                         bool spawnEvent = true);
  void AuditCapability(CapabilityKind kind, const std::string &resource);
  // Native-call gate: (module, function) -> capability checks over the call
  // args. Two flavors for the two arg representations at the call sites.
  void GateNativeCall(const NativeFuncExt *ext, const Slot *args, size_t argc);
  // Renders one native-call argument for the capability gate. A
  // process-options argument that asks for a shell (its "shell" entry is
  // true) becomes the shell marker: the shell is then the program that
  // really runs, and the executable rules admit it as well as the named
  // executable. A fs.watch argument expands into its roots, the argv of a
  // spawn call contributes its executable, everything else is its string.
  void AppendGateArg(const NativeFuncExt *ext, const Slot &arg, size_t index, std::vector<std::string> &out);
  bool ProcessOptionsAskShell(const Slot &options) const;
  void GateNativeCall(const NativeFuncExt *ext, const LangSlot *langArgs, int argc);
  void GateNativeCallStr(const NativeFuncExt *ext, const std::vector<std::string> &args);
  // fs.watch's gate arguments: a string renders as itself, a list argument
  // expands into its string elements so every registered root is
  // authorized.
  void AppendWatchGateArgs(const Slot &arg, std::vector<std::string> &out);
  // "https://api.example.com:443/v1" -> "api.example.com"; bare host:port ok.
  std::string HostFromEndpoint(const std::string &endpoint);

  // Parameter-annotation validation: after a call binds args
  // into the callee frame, verify each PROVIDED argument against the Code's
  // annotation (argTypes for builtin types, argClassTypes for user classes
  // via MRO). Defaults and unannotated parameters are skipped. Mismatch
  // throws a catchable TypeError reported at the CALL-SITE position
  // (callLineno/colStart/colLen as captured by the caller). Cheap no-op when
  // the function carries no annotations.
  void ValidateParamTypes(const Code &code, const Frame &frame, size_t providedArgs, int callLineno, int callColStart,
                          int callColLen);

  // Element-level annotation check used by ValidateParamTypes for
  // parameterized containers (list[int], dict[str, int], list[list[str]]).
  // Sets mismatch to the offending value's type name and returns false when
  // the value violates the annotation; unconstrained slots (wildcards,
  // plain-name bases) always pass. Class names resolve through the MRO walk.
  bool ValidateElementValue(const Slot &val, const compiler::TypeAnnotation &ann, std::string *mismatch);

  // MRO match for a user-class annotation: true when the value is an object
  // whose class chain names the expected class.
  bool SlotMatchesClass(const Slot &val, const std::string &expected);

  // === Trace hook API (sys.setTrace) ===
  void SetTraceHook(const Slot &func);
  void CallTraceHook(const char *event, const Slot &arg);

  // === Debug module API ===
  void SetBreakPoint(const std::string &filename, int lineno);
  void ClearBreakPoint(const std::string &filename, int lineno);
  void ClearAllBreakPoints();
  int GetBreakPointCount();
  Slot GetBreakPointAt(int index);
  int GetFrameDepth();
  int GetPausedFrameDepth() const { return debugPausedFrameDepth_; }
  Slot GetFrameInfo(int depth);
  Slot EvalInFrame(int depth, const std::string &expr);
  void SetDebugStepMode(int mode);
  void SetDebugCallback(const Slot &func);
  Slot GetDebugCallback() const;
  void CheckDebugBreak();
  void UpdateDebugActive();
  size_t LoadAlcBytecode(const std::string &alcPath, const std::string &moduleName, const std::string &sourcePath = "",
                         const std::string &entryDir = "");

  // Canonical entry directory of the running script (the module search
  // root the import resolver installs). sys.path() reports it first.
  std::string EntryDirectory() const { return nativeModuleLoader_.GetEntryDirectory(); }

  void GcMarkRoots();
  // Creation-site cycle check (AL_GC_STATS token "ins-check", dev): from a
  // value about to be stored into `host` (a container entry or an object
  // attribute), run a budgeted DFS over the value's subgraph looking for the
  // host. A hit means the store would close a reference cycle - the exact
  // shape the RC-only default retains until exit - and raises a catchable
  // RuntimeError naming the storing site. Cheap no-op unless the token is
  // set (one static-bool read per call site). Defined in gc_cycle.cc.
  void CycleInsertionCheck(GcHeader *host, const Slot &value);
  // Shared root-set enumeration (vm/gc_root_walk.h): one walk over every C++
  // root structure, consumed by GcMarkRoots (mark sink) and the cycle
  // collector's root-anchor census (pointer-set sink). Declared here, defined
  // in the header so both translation units instantiate it against their own
  // sink type.
  template <typename Sink>
  void ForEachRootSlot(Sink &&sink);
  template <typename Sink>
  void ForEachFrameStackSlot(std::vector<Frame> &stack, Sink &sink);
  template <typename Sink>
  void ForEachExecStateSlot(VMExec *we, Sink &sink);
  // Trace every frame of a frame stack into the mark worklist (the FULL
  // mark-sweep's frame walk; the shared enumeration lives in gc_root_walk.h).
  void TraceFrameStack(GcCollector &gc, std::vector<Frame> &stack);
  // Forensic (AL_SWEEPLIVE_SCAN=1): for one sweep-live victim (unmarked +
  // refcount > 0), find which live GC objects or VM C++ structures still
  // reference it and walk the holder chain until it reaches a MARKED object
  // (that holder->victim edge is the root walk's missing edge) or ends with
  // no GC-object holder (the holder lives in C++ memory the roots cannot
  // see). Read-only; runs at the safepoint barrier with the heap quiesced.
  void SweepLiveScanIsland(GcHeader *victim);
  // RC-free-held probe (see gc.h rcFreeHeldProbeOn_): scans parked coro
  // frames, sync-primitive waiters, scheduler queues and executors for a
  // slot still referencing a just-rc-freed object; emits [RC-FREE-HELD]
  // with the holder frame + slot index on a hit.
  void ScanExecFramesForPtr(GcHeader *victim);
  // Concat length bust: a string byte length past 2 GiB cannot come from a
  // live GcString (the VM builds buffers far below that bound), so reading
  // one means the operand's GcString was freed and its memory reused - the
  // premature-free family surfacing as an opaque std::bad_alloc from the
  // concat reserve. Dumps both operand pointers with their raw GcHeader
  // words and ref-op histories, then aborts into the crash forensics.
  void BustConcatLength(const Slot &lhs, const Slot &rhs, size_t lhsBytes, size_t rhsBytes);
  // Weak-registry probe (see gc.h weakHolderProbeOn_): scans every raw
  // pointer registry (stdout/stdin/stdout-lock park lists, scheduler queues,
  // pending wakes, sync payloads and their waiter lists, native module
  // cache, the native-held handout registry) for a just-rc-freed object;
  // emits [WEAK-HELD] with the holder label and aborts on a hit. try_lock
  // per registry: a destroy fired from inside a registry critical section
  // skips instead of self-deadlocking.
  void ScanWeakRegistriesForPtr(GcHeader *victim);
  // Sweep-phase collection verdicts for the round's grace-expired victims
  // (unmarked, refcount still > 0), decided as one batch over the shared
  // per-type child traversal:
  //   - CycleCollectable: the victim's holder island closes entirely under
  //     unmarked GC holders - a true RC cycle, safe to sweep;
  //   - KeepAlive: PROVEN alive - a MARKED holder (the mark walk missed that
  //     field) or a holder-less node (the reference lives in C++ memory the
  //     roots cannot see). The caller caches this verdict (kSweepGraceKeep):
  //     the proof does not expire, only the rc path can free the object
  //     later;
  //   - Ambiguous: the batch could not complete (reverse-edge build overflow)
  //     - NOT cached, re-verdicted next round (a leak is recoverable, a
  //     premature free under a live holder is not).
  //   - Deferred: the island's closure reaches an unmarked holder that has
  //     NOT expired grace this round (a grace cohort split). Condemning now
  //     would free the victim while that member stays heap-linked holding a
  //     slot to it - the stale-child-slot creator (the next verdict/mark pass
  //     and the rc cascade then dereference freed memory). NOT cached; the
  //     whole component re-verdicts next round, when the member either parks
  //     (the island dies together) or marks (KeepAlive proof).
  // All victims are decided in ONE reverse-edge heap pass (the old per-victim
  // walk spent full-heap scans from a 64-pass budget, so cohort sizes beyond
  // a handful of victims exhausted the budget and the exhausted victims were
  // cached KeepAlive forever - the batch-cycle leak family). Runs at the
  // safepoint barrier with marks still intact; never prints. Out is parallel
  // to victims.
  enum class SweepVerdict { CycleCollectable, KeepAlive, Ambiguous, Deferred };
  void SweepBatchIslandVerdicts(const std::vector<GcHeader *> &victims, std::vector<SweepVerdict> &out);
  // Dead-object holder census for the SLABDEAD bust path (called from the
  // bust with the freed object's address; also from the crash-dump selftest
  // with a synthetic address). Runs once at process death, before the dump
  // exits: locates every raw pointer copy of the victim (slab containers,
  // thread stacks, module .data, malloc heap, native park contexts) and
  // identifies the enclosing GC object of each slab hit via safe reads. The
  // victim itself is never dereferenced; safe reads keep a concurrently
  // mutated heap from faulting the forensics.
  static void DumpDeadObjectHolders(GcHeader *victim);
  // Sweep-phase victim ordinal (1-based within the current round); the
  // island scan gates its expensive raw C++-memory passes to the first
  // victim of each sweep. Set by SweepPhase, read by SweepLiveScanIsland.
  int sweepLiveLogged_ = 0;
  // GC threshold callback from GcCollector::OnAlloc (public: the collector
  // calls it). Legacy mode collects inline; the parallel runtime requests a
  // safepoint barrier.
  void HandleGcThreshold(bool drainOnly = false);

  // Explicit collect request (the gc module's collect): registers a round of
  // the requested kind on the same barrier path as HandleGcThreshold, but
  // bypasses the min-interval window and the backlog pacing gate (a collect
  // the user asked for must not be dropped or delayed by rate limiting), and
  // arms the epilogue convergence loop (<= kMaxExplicitCollectRounds rounds).
  // Refused - recorded in the collector's lastCollect surface - when no
  // scheduler exists (pre-Run construction or teardown).
  void RequestExplicitCollect(GcRoundKind kind);

  // Explicit-collect arrival (the dispatch cadence hook, see
  // GcCollector::t_explicitCollectArrive): force a barrier arrival on the
  // registering thread so gc.collect is statement-level synchronous.
  // Deferral windows (GcGuard active, nested native callback) keep the
  // marker armed; it clears once no explicit work is outstanding.
  void MnArriveExplicitCollect();

  // Triggers the pending diagnostic round (the op/target were registered on
  // the collector by the gc module's diagnostics via GcCollector::RequestDiag
  // - this only sets the barrier request and arms the cadence hook; the
  // caller reads the report from the collector after the round, via
  // gc.result()).
  void RequestDiagRound();

  // Resolve a class name to its GC class-counter id (false when the name is
  // not a defined class). Cold path: the AL_GC_WATCH emitter and the gc
  // module's per-class liveCount.
  bool ResolveClassCounterId(const std::string &className, uint32_t &outId);

  // Reap upvalues with refcount == 0. Called from GcCollector::Collect after
  // SweepPhase so the heapValue Slot's GcUnref runs on a still-marked (live)
  // captured object, not on already-swept memory.
  void ReapDeadUpvalues() { upvaluePool_.ReapDeadUpvalues(); }

  // Number of closure upvalues declared by the Code at codeIndex (freeVarNames
  // size). Used to size the upvalue array of a closure when reconstructing a
  // CallableExt from a native-held LangFuncRef, so the GC can walk upvalues
  // without trusting a count field carried through the opaque struct.
  size_t GetFreeVarCount(ssize_t codeIndex) const;

  // Emergency cleanup for exit() paths that skip ~VM(). Releases GC heap and
  // manually-refcounted extensions so ASAN does not report leaks on error exit.
  void EmergencyReleaseAll();

  // Free native-module context held in HeapFrames' coroNativeContext via the
  // per-call cleanup registered with CoroBlockWithCleanup. Called before ReleaseAll.
  void CleanupCoroNativeContexts();

  // Resume a coroutine from I/O-waiting state (called by native module API)
  // Wake a coroutine parked on a native I/O wait. Delivers (returns 0) only
  // when the target is CORO_WAITING and its pending native wait matches
  // io_context; a mismatch (the coroutine is parked on a different wait, e.g.
  // an inner cooperative-stdout park inside a callback invoked by an earlier
  // resume) or a non-WAITING state returns 1 so the module can re-post the
  // wakeup instead of hijacking the foreign wait (which corrupted the
  // coroutine's single retryPc/native-context slot and crashed the VM).
  int CoroUnblock(HeapFrame *hf, void *io_context);
  // Cancellation wakeup: READY regardless of the pending wait context (the
  // abandoned operation's late completion is rejected by CoroUnblock's
  // matching rule). See the definition for the contract.
  void CoroForceWake(HeapFrame *hf);

  // Call a function and collect its return value (local execution loop)
  // Made public for native module API (Call).
  // closureAnchor is the called closure's slot; a generator target anchors it
  // into the suspended frame (the frame borrows the closure's upvalue array),
  // other targets just hold the extra reference for the call's duration.
  Slot CallFunctionAndReturn(size_t codeIndex, Object *moduleObject, Upvalue **upvalues,
                             const std::vector<Slot> &callArgs, Slot closureAnchor);

  // Run one deferred method-form __finalize (the deferred-finalize drain's
  // execution leg). A class-declared method code (parentClassCodeIndex
  // != 0) receives the dying object as self in vars[0]; a closure form runs
  // without a receiver. Exceptions propagate to the drain, which swallows
  // them per the finalizer contract.
  void RunMethodFinalizer(Object *obj, ssize_t codeIndex, Object *module, Upvalue **upvalues);

  // Resolve the __finalize dispatch for an exclusively-owned dying object
  // (the deferred-finalize pipeline): dynamic attribute closures, per-class
  // flat-attribute closures, then the class method table (own and linked
  // inherited methods). Lock-free on purpose - destroy cascades can run
  // while a caller holds the container lock, and the condemned object has
  // no concurrent mutator. Returns 0 when no method-form finalizer exists,
  // 1 when a native-handle registration occupies the slot (the cascade's
  // inline CallFinalizer leg handles it), 2 when a method dispatch was
  // resolved into (codeIndex, module, upvalues).
  // cacheSlot names the per-class Code field that remembers the verdict
  // (the finalizer slot by default; the __equals slot for value equality).
  int ResolveFinalizer(Object *obj, uint32_t attrId, ssize_t &codeIndex, Object *&module, Upvalue **&upvalues,
                       PublishedIndex Code::*cacheSlot = &Code::finalizeMethodIndex_);

  // Value equality. Two objects are equal when they are the same instance, or
  // when the left operand's class declares __equals and it returns true; any
  // other pair of objects compares by identity, and every other value keeps
  // the built-in == semantics.
  bool ValuesEqual(const Slot &lhs, const Slot &rhs);
  // CompareSlots with the object rule of ValuesEqual applied to == and !=.
  bool CompareValues(const Slot &lhs, const Slot &rhs, ssize_t compareOp);
  bool ObjectEquals(Object *lhs, Object *rhs);
  // True when the object's class declares __equals (or an instance attribute
  // holds a callable one); resolves the per-class cache on first use.
  bool ObjectHasEquals(Object *obj);
  bool ResolveEquals(Object *obj, ssize_t &codeIndex, Object *&module, Upvalue **&upvalues);

  // Run a function to completion as a fresh child coroutine and return its
  // result. Unlike CallFunctionAndReturn (which executes on the caller's
  // E().frameStack_ and cannot handle coroutine yields), this spawns a dedicated
  // HeapFrame coroutine and runs it via RunCoroUntilDone, so the function may
  // use async I/O (blocking natives like fs.readFile) that yields and resumes
  // through the event loop. Made public for the internal exec/drive paths and
  // the C++ test harness.
  Slot RunFunctionToCompletion(size_t codeIndex, Object *moduleObject, Upvalue **upvalues,
                               const std::vector<Slot> &callArgs);

 private:
  Slot ConvertConstType(const Constant &cons);
  // Container-literal default fill: builds a fresh list/set/dict Object
  // from the constant aggregate tree (per-call new value).
  Slot ConvertConstAggregate(const Constant &cons);
  // Cold diagnostic builder for the fused binary-const handlers - kept out of
  // their always_inline bodies so the dispatcher loop does not absorb the
  // ToString/stringstream expansion.
  std::string __attribute__((noinline)) BuildBinopConstTypeMessage(const char *prefix, const Slot &lhs,
                                                                   const Constant &cons);
  static bool HasArgDefault(const Constant &cons);

  bool ReplaceEscapeStr(std::string &dst);

  void RunClassInit();  // Execute class initialization instructions

  // Class init vars fast path: if the class init bytecode was already run once
  // (cachedClassInitVars built), copy the cached vars (retaining closures) into
  // the current frame's vars and return true. Otherwise returns false.
  bool TryUseCachedClassInitVars(const Code &classCode);
  // After a class init bytecode run, snapshot the vars if all methods are
  // free-var-free (safe to reuse across instances). Returns whether snapshot was built.
  bool BuildClassInitVarsCache(const Code &classCode);

  bool SkipFuncDefine(const InstCall &inst, size_t &funcDefDepth);
  Slot ApplyModuleInitializerOverride(const std::string &name, Slot slot);
  void SyncModuleAttr(const std::string &name, const Slot &slot);
  // Lock guard for module-global state (namespace attrs + moduleVarsMirror_)
  // shared across parallel workers. Returns an unlocked guard when the
  // parallel runtime is off (legacy single-worker paths need no lock).
  std::unique_lock<std::mutex> LockGlobalVars();
  // Pull authoritative module-global values (namespace attrs) into a
  // coroutine's module-root frame (parallel runtime only; see SyncModuleAttr).
  // liveInExecutor: true when the caller knows the frame's live stack sits in
  // this executor's frameStack_ (mid-slice callers); false when the frames are
  // still parked in hf->stack (slice-start callers run before the stack swap).
  void SyncModuleRootFromAttrs(HeapFrame *hf, const char *site, bool liveInExecutor);
  // Frame-depth invariant bust (forensic builds; defined in memdbg.cc): the
  // swapped-in frame depth outran the frame vector - dump the swap bookkeeping
  // and the coroutine state, then die through the crash chain. The pc/code
  // arguments carry the resume-pc anchor mismatch when the bust is a resume
  // check (0 = not applicable).
  void BustFrameConfusion(const char *site, size_t expectPc = 0, size_t actualPc = 0, size_t expectCode = 0,
                          size_t actualCode = 0);
  // Frame-code invariant (forensic builds; defined in memdbg.cc): the
  // executing frame's cached instruction base must match its code index's
  // instruction array and pc must stay inside it. A desynced base/pc pair
  // dispatches a foreign function's instruction stream (the orphaned-operand
  // / double-destroy corruption face).
  bool FrameCodeSane() const;
  // Instruction flight-recorder dump (AL_FRAME_TRACE; defined in memdbg.cc):
  // the calling thread's last 64 dispatched instructions as (coro, pc, depths).
  void DumpFrameTrace(const char *site);
  // Bytecode dump (AL_DUMP_CODE; defined in memdbg.cc): all Code instruction
  // arrays as (pc, mnemonic, offset) - once per process, Run entry.
  void DumpBytecode();
  // Sync a fused in-place arithmetic mutation of a module-frame local into the
  // module namespace attrs (module locals ARE module globals). Self-guarded:
  // non-module frames return without doing anything.
  void SyncMutatedModuleLocal(size_t localIndex, const Slot &slot);

  // Check private access restriction: _-prefix members blocked from outside
  void CheckPrivateAccess(Object *obj, const std::string &memberName);
  // True when the current frame owns the target object: same module namespace
  // or the method receiver itself (this). Single source of truth for the
  // allow-list shared by CheckPrivateAccess and the reflection builtins.
  bool IsInternalObjectAccess(Object *obj);
  // Recover the symbol-pool index a fused attr-imm instruction was compiled
  // from. AttrImmFusionPass rewrites LoadAttr/StoreAttr offsets into flat
  // attr indexes, dropping the symbol index the generic attr handlers key
  // on; the fused handlers' slow paths re-derive it from the method's
  // parent-class layout (the flat index names the attr's slot there, and
  // that layout survives .alc cache loads) and the method's own symbol
  // pool. False when the index is out of the parent layout or the name is
  // absent from the method pool (generic-path instruction).
  bool RecoverAttrSymIdx(size_t flatIdx, ssize_t &symIdxOut);
  // Slow paths of the fused attr handlers: re-enter the generic handlers
  // with the recovered symbol index, inheriting their duck-typed receiver
  // forms, dynamic-attr fallback and diagnostics.
  void LoadAttrThroughSymIdx(size_t flatIdx);
  void StoreAttrThroughSymIdx(size_t flatIdx);

  // Find class code index by class name
  size_t FindClassCodeIndex(const std::string &className);
  // Scoped variant for explicit parent calls: the compiler prefixes the
  // defining module on the target class constant (module\x1fclass); this
  // searches only that module's code range (registry base to the next
  // registered module's base). 0 when the module is unknown or the class is
  // not inside its range - the caller falls back to FindClassCodeIndex.
  size_t FindClassInModuleRange(const std::string &moduleName, const std::string &className);

  // Lightweight args view - avoids heap allocation in hot method dispatch paths.
  // Points into the VM stack or a local buffer; does NOT own the slots.
  struct SlotArgsView {
    const Slot *data_;
    size_t size_;
    SlotArgsView(const Slot *data, size_t size) : data_(data), size_(size) {}
    bool empty() const { return size_ == 0; }
    size_t size() const { return size_; }
    const Slot &operator[](size_t i) const { return data_[i]; }
    const Slot *begin() const { return data_; }
    const Slot *end() const { return data_ + size_; }
    const Slot *data() const { return data_; }
  };

  // Handle string method dispatch
  Slot HandleStringMethod(GcString *gs, const std::string &method, const SlotArgsView &args);

  // Handle bytes method dispatch
  Slot HandleBytesMethod(GcBytes *gb, const std::string &method, const SlotArgsView &args);

  // Handle array/list method dispatch
  Slot HandleListMethod(Object *arr, const std::string &method, const SlotArgsView &args);
  // Handle dict/map method dispatch
  Slot HandleDictMethod(Object *dict, const std::string &method, const SlotArgsView &args);

  // Handle set method dispatch
  Slot HandleSetMethod(Object *set, const std::string &method, const SlotArgsView &args);
  Slot HandleWaitGroupMethod(Object *wg, const std::string &method, const SlotArgsView &args);
  // WeakRef method dispatch (get()). The registry upgrade hands out the
  // referent with one unit added, or void once the referent is gone.
  Slot HandleWeakRefMethod(Object *wr, const std::string &method, const SlotArgsView &args);
  // Weak-container method dispatch (WeakKeyDict/WeakValueDict/WeakDict/
  // WeakSet): delegates storage to the inner dict/set, pruning lazily.
  Slot HandleWeakContainerMethod(Object *self, const std::string &method, const SlotArgsView &args);
  // Live-entry snapshot of a weak container for iter(): a fresh list the
  // iterator owns (weak-keyed entries yield their live referents).
  List *WeakContainerSnapshot(Object *self);
  // Lazy prune of a weak container's dead entries (len()'s hook).
  void WeakPruneContainer(Object *self);

  // `weak` attribute support (class-body `weak name` declarations). A weak
  // slot stores a WeakRef-shaped holder (MakeWeakRefHolder) instead of the
  // value itself; reads upgrade the holder back to the target (void once
  // the target is gone), so the attribute never keeps the value alive.
  // High bit of the accessor dispatch handle: set = the value is the
  // accessor's Code index (shared closure), clear = the instance's flat
  // slot index. Flat slot indexes stay far below this bit (symbol pools
  // are small).
  static constexpr uint32_t kAccessorViaCodeFlag = 0x80000000u;
  // Property accessor dispatch lookup: bit 0 (1) = getter available,
  // bit 1 (2) = setter available; the out params hold either the instance's
  // flat index of a hidden accessor closure stored per instance (free-var
  // accessors) or the accessor's Code index with kAccessorViaCodeFlag set
  // (free-var-less accessors: the VM resolves their shared closure from the
  // class code). 0 = no accessor for attrId.
  int PropertyAccessorLookup(const Object *obj, uint32_t attrId, uint32_t &getSlotFlat, uint32_t &setSlotFlat) const {
    if (obj->classCodeIndex == 0 || obj->classCodeIndex >= codes_.size()) {
      return 0;
    }
    const Code &cc = codes_[obj->classCodeIndex];
    if (cc.getterSlotFlat.Empty() && cc.setterSlotFlat.Empty()) {
      return 0;
    }
    int flags = 0;
    if (const uint32_t *g = cc.getterSlotFlat.Find(attrId)) {
      getSlotFlat = *g;
      flags |= 1;
    }
    if (const uint32_t *s = cc.setterSlotFlat.Find(attrId)) {
      setSlotFlat = *s;
      flags |= 2;
    }
    return flags;
  }
  // Runs the hidden accessor method closure. The handle is the value
  // PropertyAccessorLookup produced: with kAccessorViaCodeFlag set it names
  // the accessor's Code (the closure is the per-class-code shared one,
  // built on first use with the class's defining module); otherwise it is
  // the instance's flat slot of an instance-stored closure (free-var
  // accessors, bound at class init). The receiver is args[0] (`this`);
  // setters pass the value as args[1]. Same nested-execution contract as
  // the map/filter callback path (CallSlotFunction).
  Slot CallPropertyAccessor(Object *obj, uint32_t accessorHandle, std::vector<Slot> &&args);
  // Flat-index form for the fused/imm paths (no name on the stack - the
  // receiver's class symbol at that index decides).
  bool WeakAttrFlatOn(const Object *obj, size_t flatIdx) const {
    if (obj->classCodeIndex == 0 || obj->classCodeIndex >= codes_.size()) {
      return false;
    }
    const Code &cc = codes_[obj->classCodeIndex];
    if (flatIdx >= cc.symInternIds.size()) {
      return false;
    }
    return cc.weakAttrInternIds.Find(cc.symInternIds[flatIdx]) != nullptr;
  }

 public:
  // True when module-global state is shared across threads that may execute
  // ALang concurrently: parallel workers exist, or module-API host threads
  // joined the execution (pool membership). Same predicate LockGlobalVars
  // uses to engage the lock; native finalizers consult it to decide between
  // inline dispatch and the deferred finalize drain.
  bool ModuleAttrLocksEngaged() const;

  // Read-side unwrap for a `weak` attr: a holder upgrades back to its
  // target (void when dead); non-holder slots read back exactly as stored.
  // Public because the reflection readers and the native module API's
  // attribute read resolves weak-declared fields to their targets, same as the
  // interpreter's attribute paths.
  // Whether the receiver's class declares this attr weak (attr-id form,
  // used by the name-keyed load/store paths). Public because the native
  // module API's attribute read and the module-API consumers share the same
  // weak-declaration gate as the interpreter's read paths.
  bool WeakAttrOn(const Object *obj, uint32_t attrId) const {
    if (obj->classCodeIndex == 0 || obj->classCodeIndex >= codes_.size()) {
      return false;
    }
    return codes_[obj->classCodeIndex].weakAttrInternIds.Find(attrId) != nullptr;
  }

  static Slot WeakAttrUnwrap(Slot s);

  // Store-side wrap for a `weak` attr: heap values (object/string/bytes/
  // coroutine/iterator get a header holder; callable values get the
  // callable holder), scalars and void store as-is (no heap lifetime
  // involved, and the read must round-trip them). Public because the JIT's
  // compiled constructor path wraps positional arguments like the
  // interpreter does.
  static Slot WeakAttrWrap(const Slot &value);

  // The upgrade entry every weak reader uses: routes by node kind (header
  // targets vs callable values) and reconstructs the slot form; a dead or
  // dying target yields void.
  static Slot UpgradeWeakToSlot(WeakRefData *wr);

  // Build the weak holder over a GcHeader-managed target (the weakref()
  // intrinsic and the weak-attribute wrap share this).
  static Slot MakeWeakRefHolder(GcHeader *target);
  // The callable twin: function/graph/class values are refcounted outside
  // the GC header world; slotKind reconstructs the callable slot form on
  // upgrade.
  static Slot MakeWeakCallableHolder(CallableExt *target, uint8_t slotKind);

  // The header-target upgrade behind UpgradeWeakToSlot (interned-string
  // exemption and per-GcType slot reconstruction).
  static Slot WeakUpgradeToSlot(GcHeader *target);

 private:
  // Weak-container internals (weak_container.cc): the prune walks the inner
  // dict/set and removes entries whose wrapper lost its referent; the inner
  // get resolves a stored wrapper through the registry's upgrade protocol.
  static void WeakContainerPrune(VM *vm, Object *self);
  static Slot WeakContainerInnerGet(VM *vm, Object *self, const Slot &key);
  // Coroutine-handle method dispatch (c.wait([timeoutMs])).
  Slot HandleCoroMethod(HeapFrame *hf, const std::string &method, const SlotArgsView &args);
  // Generator object method dispatch (next()/iter()) and the step driver.
  Slot HandleGeneratorMethod(Object *gen, const std::string &method, const SlotArgsView &args);
  // Runs a generator frame until its next `yield expr` (returns the yielded
  // value) or completion (throws StopIteration carrying the return value).
  // Pumps the event loop while the body blocks on I/O.
  Slot DriveGeneratorStep(HeapFrame *hf);
  // Builds the suspended generator HeapFrame + generator object for a call
  // to a Code.isGenerator function. callArgs are bound positionally (after
  // an optional self binding); missing parameters fall back to defaults.
  // closureAnchor moves the called closure's slot into the generator frame:
  // the frame borrows the closure's upvalue array, so the closure must stay
  // alive for the generator's whole life even when the call popped the last
  // operand-stack reference (a temporary generator closure).
  Slot MakeGeneratorFromCall(size_t codeIndex, Object *moduleObject, Upvalue **upvalues, Object *selfObj,
                             std::vector<Slot> &&callArgs, Slot closureAnchor);
  // Wraps a generator HeapFrame in an Iterator (IteratorGenerator) so for-in,
  // map/filter/zip/enumerate can consume it through the iterator protocol.
  Slot MakeGeneratorIteratorSlot(Object *genObj);
  // True when the slot is an object carrying a generator payload.
  static bool IsGeneratorObject(const Slot &slot);
  // Removes hf's channel waiter entries (cancellation cleanup).
  void ChannelDetachParked(HeapFrame *hf);
  // Dispose a coroutine's parked channelSelect state (cancel injection,
  // coroutine DONE teardown). Delete handshake identical to the in-intrinsic
  // paths - a poll timer may be firing concurrently.
  void ChannelSelectTeardown(HeapFrame *hf);
  // Channel method dispatch (send/recv/tryRecv/close/len/closed). Returns
  // false when the call parked the current coroutine (CoroBlock); the
  // caller must rewind the instruction like the CoroBlock pattern.
  Slot HandleChannelMethod(Object *chan, const std::string &method, const SlotArgsView &args, bool *parked);
  // channelSelect(cases[, timeoutMs]) intrinsic.
  // InstCallIntrin dispatch: per-category intrinsic handlers (case bodies
  // moved verbatim from the original switch; each returns the result slot).
  Slot IntrConv(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrPrint(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrRead(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrEvalExec(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrObj(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrSeq(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrLifecycle(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrSync(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  // WeakRef(target): capture without a unit (see gc_weak.h for the protocol).
  Slot IntrWeakRef(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrReload(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  // traceback(e): the caught exception's ALang call chain rendered in the
  // uncaught-report format. Exception values render their captured chain;
  // raw thrown values (throw "str") render the chain recorded when the
  // value's exception was caught, empty when none applies.
  Slot IntrTraceback(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  // WeakKeyDict/WeakValueDict/WeakDict/WeakSet: empty weak containers.
  Slot IntrWeakContainer(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrAttr(size_t argsSize, size_t posCount, size_t kwPairCount, const Slot &intrinsicSlot);
  Slot IntrinsicChannelSelect(const SlotArgsView &args);
  // panic(value) / recover().
  [[noreturn]] void IntrinsicPanic(const Slot &value);
  // Spawns a coroutine from the stack layout `co f(args)` ([fn, args...]);
  // returns the spawned handle with the creation GcRef held by the caller.
  HeapFrame *SpawnCoroFromStack(size_t offset);
  // The quota-unit holder behind SpawnCoroFromStack: validation and frame
  // setup after the ceiling gate consumed one live-coroutine unit. A
  // validation throw releases the unit before propagating.
  HeapFrame *SpawnCoroFromStackImpl(size_t offset);
  // Spawn a child coroutine from (codeIndex, module, upvalues, args) without
  // an ALang stack: schedOwned, rooted by the scheduler, driven by workers.
  // onComplete (optional) fires exactly once at CORO_DONE with the result
  // slot, on the thread that ran the final slice. Returns the coro handle
  // slot (the scheduler's reference is balanced by the completion path).

  // Builds the module-context root frame shared by coroutine and generator
  // frame construction (globals access + copied global values).
  Frame MakeCoroRootFrame(Object *moduleObject);
  Slot IntrinsicRecover();
  // waitAll/waitAny intrinsics.
  Slot IntrinsicWaitAll(const SlotArgsView &args);
  Slot IntrinsicWaitAny(const SlotArgsView &args);
  enum class MultiWaitMode { kAny, kAll };
  // Worker-context multi-target result wait (see IntrinsicWaitAny /
  // IntrinsicWaitAny): parks the caller as a result observer of every
  // unfinished target instead of running a blocking pump inside its own
  // slice. The argument list pins every target for the whole call, so the
  // park only tracks waiter registrations plus the deadline timer - no
  // resultPinFor juggling. The park state lives for the whole call so the
  // cancel/DONE teardowns find it even when the frame dies mid-loop
  // unparked.
  Slot MultiTargetWorkerWait(MultiWaitMode mode, const std::vector<HeapFrame *> &targets,
                             const std::chrono::steady_clock::time_point *deadline);
  // Dispose a parked waitAny's deadline timer and waiter registrations
  // (FinishCoro DONE bookkeeping and the cancel injection).
  void WaitAnyParkTeardown(HeapFrame *hf);
  // Extract a coroutine handle slot, nullptr on anything else.
  static HeapFrame *CoroHandleFromSlot(const Slot &slot);
  // Wave 5: mutex/atomic/coScope method dispatch.
  Slot HandleMutexMethod(Object *m, const std::string &method, const SlotArgsView &args, bool *parked);
  // FIFO ownership hand-off for an unlock or a dead-owner release (data->mu
  // held by the caller): the front live waiter acquires, or the lock frees.
  void MutexTransferOwnership(MutexData *data);
  Slot HandleAtomicMethod(Object *a, const std::string &method, const SlotArgsView &args);
  Slot HandleScopeMethod(Object *sc, const std::string &method, const SlotArgsView &args, bool *parked);
  // Optional trailing timeoutMs argument (int >= 0). Returns false when absent.
  bool ParseWaitTimeout(const SlotArgsView &args, std::chrono::steady_clock::time_point *outDeadline);
  void WakeWaitGroupWaiters(WaitGroupData *data);
  void MarkUnobservedFault(HeapFrame *hf);
  // Worker-side fatal panic handoff: the caller has already printed the panic
  // line. EnterFatalPanic flags the coordinator, kicks a blocked event loop,
  // and returns once the coordinator is killing the process (falling back to
  // a direct exit when the coordinator cannot be woken at all). The
  // coordinator-side kill runs RunFatalPanicExit - teardown + exit(1) - and
  // never returns.
  void EnterFatalPanic();
  [[noreturn]] void RunFatalPanicExit();
  // Formats the deferred unobserved-fault record for the watchdog dump
  // (SysMon is a friend). Empty string when no unobserved fault is pending.
  std::string FormatUnobservedFaults();
  // One-line eager unobserved-fault print (MarkUnobservedFault): follows the
  // ReportError line<=0 convention - a position-less fault renders as
  // "file: class: message" with no fabricated ":0:0" coordinates.
  std::string FormatUnobservedFaultLine(const HeapFrame *hf) const;
  void WgWaitTeardown(HeapFrame *hf);
  // Drops a finished coroutine's stdout park registry entry and releases
  // stdout ownership if it died holding the stream (cancelled/faulted
  // writer). Idempotent; see FinishCoro.
  void StdoutTeardown(HeapFrame *hf);

  // Core eval/exec implementation with optional dict-based namespaces
  Slot EvalOrExec(const char *codeStr, Object *globalDict, Object *localDict, bool isEval);

  // Dynamically compile and execute a code string at runtime (eval intrinsic)
  Slot EvalString(const char *codeStr);

  // Execute code string for side effects (exec intrinsic)
  void ExecString(const char *codeStr, Object *globalDict, Object *localDict);

  void DumpStack();

  bool StartGraph(const Code &code);
  void FinishGraph(const Frame &frame);
  void AddGraphParameter(const Code &code, const Slot &arg);
  // Runs a code in a new frame. upvalues is the callee closure's upvalue
  // array (borrowed); closureAnchor carries the called closure's slot from
  // call sites that popped the func slot before this call (keyword calls,
  // direct self-calls): non-null means the operand stack holds ONLY the args,
  // and the generator branch anchors the closure from *closureAnchor; null
  // means the func slot still sits below the args and the generator branch
  // pops and anchors it from there. Non-generator calls ignore it.
  bool CallCode(size_t codeIndex, size_t argsSize, Object *moduleObject, Upvalue **upvalues, Slot *closureAnchor);
  bool TryRunRecursiveAddSub(size_t codeIndex, const Slot &arg, Slot &result);

  // Sync eval frame's names dict entries to GlobalVars. Called on frame
  // exhaustion in EvalOrExec and also from the exception handler when a
  // throw/error escapes the eval's own try/catch.
  void SyncNamesToGlobalVars(size_t savedDepth);
  void SyncNamesToDict(Object *dict);

  // Deeply re-intern all strings inside an Object (dict keys/values, array elements, set members)
  void InternDeep(Object *obj);

  StableVector<Code> codes_;
  // Serializes every mutation of codes_ and every InternCodeSymbols pass
  // (module import under moduleImportMutex_, eval/exec under
  // lazyCacheMutex_, CLI preload with neither). Recursive because
  // InternCodeSymbols takes it itself and runs under callers that already
  // hold it. LOCK ORDER: codesAppendMutex_ first, lazyCacheMutex_ may be
  // taken while holding it (Intern inside the intern pass) - never the
  // reverse. Readers rely on the code table's atomic published length
  // instead of this mutex.
  std::recursive_mutex codesAppendMutex_;
  // Per-code intern stamp: the symbol count the last InternCodeSymbols pass
  // built flat tables for. A code whose symbol table has not grown since is
  // skipped entirely - its flat tables stay untouched while workers read
  // them on every name resolution (the rebuild clears and rewrites the
  // tables, and a reachable code's tables must never be torn down at
  // runtime). Grown alongside codes_ under codesAppendMutex_.
  std::vector<size_t> codeInternStamp_;

  std::string filename_;

  // Slots a code resets at each loop iteration (loop-body bindings read
  // before their first top-level assignment). Derived lazily from the code's
  // Inst_ResetSlot instructions; guarded because parallel workers can derive
  // the same code's set concurrently.
  std::mutex resetSlotsMutex_;
  std::unordered_map<size_t, std::unordered_set<ssize_t>> resetSlotsByCode_;

  // Native class registration.
  struct NativeClassEntry {
    std::string name;
    std::vector<std::string> attrNames;
    std::function<Slot(VM *, const std::vector<Slot> &, const std::string &, int, int, int)> factory;
  };
  std::unordered_map<std::string, size_t> nativeClassIndex_;
  std::vector<NativeClassEntry> nativeClasses_;

  // Native bindings on ALang classes made through the module API, guarded by
  // the container lock. Methods are keyed by class code index and interned
  // method-name id; each class holds at most one constructor.
  std::unordered_map<uint64_t, Slot> nativeClassMethods_;
  std::unordered_map<size_t, Slot> nativeClassConstructors_;
  // Set by the first binding: construction and method dispatch skip the
  // binding lookups while no class carries one.
  std::atomic<bool> nativeClassBindings_{false};
  // Native method bound under methodId on the class chain of a class code
  // index (the class itself, then its cached base classes); nullptr when
  // none is bound.
  const Slot *FindNativeClassMethod(size_t classCodeIndex, uint32_t methodId);
  // Native method bound to the class chain of an object, or an invalid slot
  // when the class method table has the name or no binding exists.
  Slot FindBoundNativeMethod(Object *obj, uint32_t methodId);
  // Calls a bound native function on a receiver with positional arguments.
  void CallNativeBound(const Slot &nativeValue, Object *receiver, const Slot *args, size_t argc);

  // Shutdown callbacks of the module API's OnShutdown entry, in
  // registration order. shutdownMutex_ guards the list; the flag makes the
  // run idempotent across the destructor and the exit-time release path.
  struct ModuleShutdownCallback {
    LangModuleApi *api;
    void (*cb)(LangModuleApi *api, void *ctx);
    void *ctx;
  };
  std::mutex shutdownMutex_;
  std::vector<ModuleShutdownCallback> shutdownCallbacks_;
  bool shutdownCallbacksRun_ = false;

  parser::ModuleLoader nativeModuleLoader_;
  GcStringPool stringPool_;
  StringInternTable nameIntern_;
  UpvaluePool upvaluePool_;
  Upvalue *FindOrCreateOpenUpvalue(Slot *stackPtr);
  // Capture a free variable whose source is NOT a frame var slot (module or
  // object attrs maps - FlatHashMap bucket slots that Rehash/Erase invalid-
  // ate). Creates or reuses a cell upvalue that snapshots the value at capture
  // time; shared by sibling closures created during the same frame's execution
  // so get/set bindings observe one another.
  Upvalue *FindOrCreateCellUpvalue(uint32_t internId, const Slot &source);
  void InsertOpenUpvalue(Upvalue *uv);
  void CloseUpvaluesForFrame(Frame *frame);
  // Closes the one open upvalue aliasing a single frame slot (per-iteration
  // loop binding isolation; no-op when none is open).
  void CloseUpvalueForSlot(Slot *stackPtr);
  // Grows the current frame's vars array to cover slotIdx, closing the
  // frame's open upvalues first (a realloc would leave them pointing at the
  // old storage). Only eval/exec paths hit the growth branch.
  void GrowFrameVars(size_t slotIdx);
  // Binds one closure upvalue from its compile-time record (slot-accurate
  // capture): EnclosingLocal aliases the executing frame's slot, EnclosingUpvalue
  // shares the executing frame's own upvalue, EnclosingSelf closes a cell on the
  // executing frame's running closure. Returns nullptr when the record
  // cannot be honored; the caller falls back to BindUpvalueByName.
  Upvalue *BindUpvalueFromSource(const compiler::CaptureSource &src);
  // Name-based binding fallback: current frame slot, the frame's own
  // upvalues, then a parent-frame search. Returns nullptr when unresolvable.
  Upvalue *BindUpvalueByName(const std::string &freeVarName);
  // Binds the full upvalue array for a closure over `func` (a function or
  // class code) from its compile-time records, falling back to a name search
  // per record. Returns nullptr when the code needs no bound array (no free
  // variables, or a module frame with only runtime-lookup records). Throws
  // NameError when a variable cannot be resolved.
  Upvalue **BindClosureUpvalues(const compiler::Code &func);

  // Per-thread interpreter execution context (see VMExec). Single-threaded
  // runs use the embedded default; the parallel scheduler swaps execCtx_ to a
  // per-worker instance so each thread dispatches with its own frame stack,
  // caches and JIT state while sharing one heap.
  // E() binds per THREAD (t_exec), not per call site: parallel workers share
  // this VM object and each must observe its own execution state. A null
  // t_exec (every thread except spawned workers) falls back to execCtx_,
  // which points at the embedded default on the constructing thread.
  VMExec &E() const {
    VMExec *e = t_exec;
    return e != nullptr ? *e : *execCtx_;
  }

  static thread_local VMExec *t_exec;
  // The VM whose executor this thread currently is (set by the constructor
  // for the coordinating thread and by BindExec for worker/pool threads;
  // cleared on unbind and at teardown). The native wait-point primitives
  // resolve the scheduler through it: module threads that never ran a slice
  // (work queues) resolve to null and their wait points are no-ops.
  static thread_local VM *t_boundVm;

  // JIT fallback dispatch entry: runs the interpreter's own method dispatch
  // over the operand layout [obj, methodName, args...] already on the current
  // stack (the fallback helper re-pushed them). Exposes InstCallMethod's
  // dispatch to the fallback helper without widening the instruction-handler
  // surface; native module methods, builtin container/coro/exception methods
  // and dynamic attribute callables all resolve here exactly as they do in
  // the interpreter.
  void CallMethodFromJit(ssize_t argsSize) { InstCallMethod(argsSize); }

  // Native wait-point protocol (see native_wait.h and the LangModuleApi
  // BeginNativeWait/EndNativeWait surface) - free functions defined in
  // scheduler.cc, friended for scheduler/mainThreadId_/execCtx_ access.
  friend void ExecutorNativeWaitBegin();
  friend void ExecutorNativeWaitEnd();

 public:
  // True when the header is a module namespace object (its class code is a
  // CodeModule). The cycle collector's island verdict breadcrumbs use it to
  // name which module graphs an island contains; native-module namespaces
  // carry no AL code entry and are not identified here.
  bool IsModuleNamespace(const GcHeader *h) const;
  // Declared-field read for native modules: resolves a class instance's
  // declared field by name through the class's interned symbol ids (the
  // same resolution the interpreter's attr inline cache uses on a miss)
  // and copies the field slot into `out`. False when the instance carries
  // no such declared field (dynamic attrs and dict keys stay on the
  // ApiGetAttr path). Weak-declared fields are not unwrapped here: native
  // readers see raw storage (plain data fields only).
  bool FlatFieldOn(const Object *obj, const char *name, Slot &out) {
    if (obj->flatAttrs.empty() || obj->classCodeIndex == 0 || obj->classCodeIndex >= codes_.size()) {
      return false;
    }
    const uint32_t attrId = nameIntern_.Intern(name);
    const Code &cc = codes_[obj->classCodeIndex];
    const size_t n = cc.symInternIds.size() < obj->flatAttrs.size() ? cc.symInternIds.size() : obj->flatAttrs.size();
    for (size_t fi = 0; fi < n; ++fi) {
      if (cc.symInternIds[fi] == attrId) {
        // A deleted (delattr) declared slot holds no value: report absent.
        // void is a real value and returns below.
        if (obj->flatAttrs[fi].Type() == SlotInvalid) {
          return false;
        }
        out = obj->flatAttrs[fi];
        return true;
      }
    }
    return false;
  }

  // Void flat slots are ambiguous: the attribute holds the void value, or
  // the slot is a void placeholder for an inherited non-attribute symbol
  // (nested-class names copied into a derived symbol pool stay unstored, and
  // class init fills un-stored symbols with void). Only the former reads as
  // void; the latter must resolve through the hash/hierarchy machinery,
  // which reveals the base nested class. True when the slot's symbol is a
  // class attribute of the receiver's class (void is a real value there).
  bool VoidFlatSlotIsAttrValue(const Object *obj, size_t flatIdx) const {
    if (obj->classCodeIndex == 0 || obj->classCodeIndex >= codes_.size()) {
      return true;
    }
    const Code &cc = codes_[obj->classCodeIndex];
    if (flatIdx >= cc.symbols.size()) {
      return true;
    }
    return cc.classAttrNames.count(cc.symbols[flatIdx]) > 0;
  }

  // Attribute reflection helpers for the getattr/hasattr/setattr/delattr
  // builtins and the native module API. Declared attributes resolve from
  // flatAttrs (the authoritative store, void included); the attrs hash
  // backs dynamic names. Public: the native module bridge and coroutine
  // spawn resolve attributes through them outside the VM core.
  bool HasObjectAttr(Object *obj, const char *attrName);
  bool FindObjectAttr(Object *obj, const char *attrName, Slot &out);
  void SetObjectAttr(Object *obj, const char *attrName, const Slot &val);
  bool DelObjectAttr(Object *obj, const char *attrName);
  // The class method surface behind an attribute read: the name resolves to
  // a method of the object's class through the flat method table (own
  // entries, compile-merged same-module inherited entries and the
  // runtime-linked cross-module inherited entries). The dot read, hasattr
  // and getattr answer from this one predicate so reflection agrees with
  // access for inherited methods whichever module declares the base class;
  // FindClassMethodValue hands out the unbound function value bound to the
  // method's defining class module. Callers hold the container guard (the
  // method table is runtime-linked under it).
  bool IsClassMethod(Object *obj, uint32_t methodId);
  bool FindClassMethodValue(Object *obj, uint32_t methodId, Slot &out);
  // Forensic access for non-VM call sites (the slab dead-object bust runs on
  // SlabAllocator): the calling thread's executor state, null when the thread
  // never ran a slice (pool workers before first dispatch).
  static VMExec *CurrentThreadExec() { return t_exec; }
  // Async preemption plumbing: FlagThreadAsyncPreempt is signal-safe (the
  // SIGURG handler runs on the target thread and only writes that thread's
  // own TLS word); ConsumeThreadAsyncPreempt runs on the interpreter's
  // slice-cadence check and converts the flag into a slice yield. Threads
  // not executing VM code keep the flag set until they do.
  static void FlagThreadAsyncPreempt();
  static bool ConsumeThreadAsyncPreempt();

 private:
  VMExec execDefault_;
  VMExec *execCtx_ = &execDefault_;
  // Bind this thread's execution context (worker threads call this once at
  // startup; exec must outlive the binding). Records the binding thread's
  // pthread handle in the exec: the SysMon's targeted-preemption SIGURG
  // destination (POSIX; the main thread is signaled via vmPthread_).
  void BindExec(VMExec *exec) {
    t_exec = exec;
    t_boundVm = exec != nullptr ? this : nullptr;
#ifndef _WIN32
    if (exec != nullptr) {
      exec->sysThread_ = pthread_self();
    }
#endif
    if (exec != nullptr) {
      RecordNativeStackFloor(*exec);
    }
  }

  // Capture the binding thread's native-stack floor (stack base plus a
  // reserve) into the exec for the wait-drive guard. Best-effort: a failed
  // platform query leaves the floor unset and the per-level cap alone
  // applies.
  void RecordNativeStackFloor(VMExec &exec);
  // Lazily bind a private exec for non-main threads that execute VM code
  // (BlockingWorkQueue pool threads running chunk callbacks). Registered for
  // GC-root tracing. No-op on the coordinator thread (uses execDefault_).
  void EnsureExecBound();

  // Frame pool - preallocated array for O(1) push/pop, no unique_ptr indirection.
  static constexpr size_t kFrameStackCap = 1024;
  // ALang function-recursion depth cap (AL_RECURSION_LIMIT, default 10000;
  // counts the entry frame). Frames are heap-backed, so without the cap a
  // runaway recursion would end in an undiagnosed memory-exhaustion abort.
  static constexpr size_t kDefaultMaxRecursionDepth = 10000;
  size_t maxFrameDepth_{kDefaultMaxRecursionDepth};

  // Nested wait-drive pump depth cap (AL_CO_WAIT_CHAIN_DEPTH). Each nested
  // pump level pins tens of KB of native frames (RunCoroUntilDone assist
  // loop + RunCoroSlice giant frame): ~90KB/level uninstrumented (91 levels
  // was the measured 8MB exhaustion point -> 64 leaves ~2.5MB headroom),
  // and 21-64KB/level under ASan (a 512 KiB worker completed depth 8 and
  // blew before depth 24). Worker stacks match main since kMnWorkerStackBytes,
  // so the budget is reachable on every executor; 48 ASan levels cost <= 3MB
  // of the 8MB stack (covers the ~32-level fire-and-forget observer chain of
  // the result-waiters regression test in the single-worker round).
#if defined(LANG_ASAN_ACTIVE)
  static constexpr size_t kDefaultMaxWaitDriveDepth = 48;
#else
  static constexpr size_t kDefaultMaxWaitDriveDepth = 64;
#endif
  // Worker stacks are sized to match the main thread so the wait-drive
  // depth budget above means the same thing on every executor: the budget
  // must always be reachable BEFORE the stack guard page - the depth check
  // throws its catchable RuntimeError only while stack headroom remains.
  static constexpr size_t kMnWorkerStackBytes = 8u * 1024u * 1024u;
  size_t maxWaitDriveDepth_{kDefaultMaxWaitDriveDepth};

  // Push a new frame for the given codeIndex. Returns pointer to the new frame.
  // Grows the executor frame stack if needed (rare after warmup due to reserve).
  __attribute__((always_inline)) Frame *PushFrame(size_t codeIndex) {
    // The caller's own self tail-call chain occupies virtual depth above
    // frameDepth_ (InstTailCallSelf reuses the frame): count it so a chain
    // followed by a real call still trips the limit at the same virtual
    // depth.
    if (E().frameDepth_ >= maxFrameDepth_ || (E().frameDepth_ > 0 && E().frame_ != nullptr &&
                                              E().frameDepth_ + E().frame_->tailCallDepth_ >= maxFrameDepth_)) {
      // AL_RECURSION_LIMIT guard: fail BEFORE the frame goes on the stack so a
      // caught RuntimeError unwinds from an intact state (runaway-recursion
      // runaway-recursion guard; frames are heap-backed so the alternative is
      // memory exhaustion with no diagnostic).
      throw RuntimeError("maximum recursion depth exceeded (limit " + std::to_string(maxFrameDepth_) + ")",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (E().frameDepth_ >= E().frameStack_.size()) {
      E().frameStack_.resize(E().frameStack_.size() * 2 + 1);
    }
    Frame &frame = E().frameStack_[E().frameDepth_];
    ++E().frameDepth_;
    const auto &callCode = codes_[codeIndex];
    frame.type = callCode.type;
    frame.code = codeIndex;
    frame.pc = 0;
    frame.tailCallDepth_ = 0;
    frame.slots.Clear();
    size_t nVars = callCode.symbols.size();
    size_t oldVars = frame.vars.size();
    frame.vars.resize(nVars);
    // Reset only overlapping old vars; new vars are already Slot() from resize.
    size_t needReset = std::min(nVars, oldVars);
    for (size_t i = 0; i < needReset; ++i) {
      frame.vars[i] = Slot();
    }
    frame.names.reset();
    frame.moduleObject = nullptr;
    frame.returnModuleToCaller = false;
    frame.cacheModule = false;
    // A reused stack slot must not inherit the previous occupant's reload
    // flag: an import frame landing on it would keep existing namespace
    // values instead of storing, and re-bind callables through the reload
    // retire path.
    frame.reloadPreserveState = false;
    frame.initializerOverrides.reset();
    frame.usedInitializerOverrides.reset();
    frame.instsBase = callCode.insts.data();
    frame.instsCount = callCode.insts.size();
    frame.numVars = nVars;
    frame.numArgs = callCode.argNames.size();
    frame.symbolIndex.reset();
    frame.returnStack.reset();
    frame.savedVars.reset();
    frame.retainedCallable = Slot();  // Release any closure held from a previous call
    frame.traceLocalHook = Slot();    // A fresh call starts without a frame-local tracer
    frame.lastDebugLineno = 0;        // The debug line gate fires on this frame's first line
    // Release the previous occupant's capture-cell index (cells referenced by
    // surviving closures keep their own retains). Must mirror the upvalues reset
    // below: both fields would otherwise leak the previous call's state into a
    // frame that never touches them.
    frame.captureCells.reset();
    // Reset the upvalue array too: the field is not covered by the resets above
    // and would leak the previous occupant's array into a frame that never binds
    // one (method-table dispatch) - a stale non-null array here is worse than a
    // null one (silent wrong reads instead of a deterministic fault).
    frame.upvalues = nullptr;
    return &frame;
  }

  // Pop the current frame. No cleanup - caller must consume result before pop.
  // unwinding=true marks an exception-driven pop: owned-mutex entries whose
  // acquisition frame is being discarded can never reach their unlock(), so
  // they are released (transferred to queued waiters or freed). NORMAL
  // returns must NOT release: a lock acquired in a helper frame may outlive
  // it by contract (atui's _TimerLock acquires in a helper, the caller runs
  // the critical section and unlocks) - releasing at the helper's return
  // left the critical section unprotected and revived the shared-state race.
  void PopFrame(bool unwinding = false) {
    CHECK_IF_FAIL(E().frameDepth_ > 0);
    --E().frameDepth_;
    if (unwinding) {
      HeapFrame *hf = E().currentCoro_;
      if (hf != nullptr && hf->ownedMutexes != nullptr) {
        MutexReleaseFramesAbove(hf);
      }
      // An import module frame killed by the unwind: release the namespace
      // anchor (the normal retirement path releases it) and mark the module
      // failed so a retry reports the failure instead of replaying the body
      // (side effects would run twice and the anchor would leak per retry).
      Frame &dead = E().frameStack_[E().frameDepth_];
      if (dead.returnModuleToCaller && dead.moduleObject != nullptr) {
        if (dead.reloadPreserveState) {
          // Hot-reload rollback: an unwind crossing a reload body frame
          // restores the previous revision's namespace state (reload
          // atomicity). The rollback runs first because it relies on the
          // frame's own namespace reference keeping the object alive; the
          // cache entry moves back under the pre-reload base inside the
          // rollback. The module stays importable - no failed-set entry
          // (the rolled-back revision still works).
          RollbackReloadBody(&dead);
          GcUnref(reinterpret_cast<GcHeader *>(dead.moduleObject));
          // One in-flight reload body retires through the failure unwind:
          // parked plain imports re-run against the restored revision.
          RetireModuleInit(dead.code);
        } else {
          // Copy the import name BEFORE the unref: on the failure path the
          // frame holds the namespace's last reference (rc 1 -> 0 frees the
          // object immediately), and the failed-set is keyed by the import
          // name the className carries.
          std::string failedName = dead.moduleObject->className;
          // The failed body's exit-handler registrations revoke with the
          // failure: the body's other side effects roll back (the namespace
          // dies below), so a registerExitHandler executed by a body whose
          // import failed must not fire at exit either.
          RevokeExitHandlersForNs(dead.moduleObject, UINT64_MAX);
          exitHandlerGenByNs_.erase(dead.moduleObject);
          GcUnref(reinterpret_cast<GcHeader *>(dead.moduleObject));
          // The namespace object's className is the import name the registry
          // and the failed-set are keyed by (the module code's name is the
          // canonical file path, not the import name).
          failedModuleNames_.insert(std::move(failedName));
          // One in-flight body retires through the failure unwind: parked
          // plain imports re-run, land on the failed-set entry, and report
          // the recorded failure instead of parking forever.
          RetireModuleInit(dead.code);
        }
      }
    }
  }

  // Release a dead frame's reference-bearing contents. PopFrame only rewinds
  // frameDepth_; the vector entries above it keep their vars/slots until the
  // next EstablishFrame reuses that index. Whenever such residue would be
  // frozen somewhere longer-lived than the executor's frame vector (a parked
  // coroutine stack), it must be cleared first: the mark walk visits every
  // hf->stack frame, so residue pins its references as GC roots, and the
  // resume-side stale-frame audit re-detects the same residue every cycle.
  static void ClearDeadFrame(Frame &frame) {
    frame.slots.Clear();
    frame.vars.clear();
    frame.names.reset();
    frame.symbolIndex.reset();
    frame.captureCells.reset();
    frame.upvalues = nullptr;
    frame.retainedCallable = Slot();
    frame.moduleObject = nullptr;
    frame.returnModuleToCaller = false;
    frame.cacheModule = false;
    frame.reloadPreserveState = false;
    frame.initializerOverrides.reset();
    frame.usedInitializerOverrides.reset();
    frame.returnStack.reset();
    frame.savedVars.reset();
  }

#ifndef SKIP_RUN_TENSOR
  std::unique_ptr<runtime::GraphExecutor> graphExecutor_;  // Lazily initialized
#endif

  bool singleFunctionMode_{false};
  std::unordered_map<size_t, Slot> moduleCache_;

  std::vector<std::string> scriptOpts_;
  std::string scriptFilename_;

  // Single-char subscript cache state (the cache array itself lives in VMExec).

  // Method name cache for pointer-comparison dispatch in InstCallMethod.
  // Lazy-initialized via CachedMethodName(). Each entry is the interned char* for
  // a well-known built-in method name, enabling O(1) method dispatch.
  mutable const char *methodNameCache_[8]{nullptr};
  // GcString pointer -> interned name ID cache for InstCallMethod.
  // GcStrings are stable (interned in string pool), so the same method name
  // const always produces the same pointer. This avoids re-hashing the method
  // name string on every call. Pointer 0 (null) is never a valid GcString,
  // so "not found" from Find() correctly means "not cached".

  // Interned type-name strings for the type() intrinsic, keyed by literal pointer
  // (binary address, stable). Avoids rebuilding a temporary std::string + hash +
  // memcmp on every type() call. Non-literal pointers must not be passed.
  // Content-keyed (std::string) - a pointer-keyed cache here was unsound:
  // keys were ExceptionInfo className buffer addresses, and recycled GC
  // ExceptionInfo objects reuse addresses, so type(e).name could return a
  // previous exception's class name.
  std::unordered_map<std::string, GcString *> typeNameCache_;
  // Serializes the lazily-filled shared caches (type-name caches below,
  // CachedMethodName, evalCache_): type()/method dispatch/eval run on any M:N
  // worker, and two workers filling a cache concurrently race the
  // unordered_map's rehash against a reader's bucket walk (use-after-free on
  // the freed bucket array). Recursive: Intern may allocate, and a GC round
  // can re-enter from GcNew.
  mutable std::recursive_mutex lazyCacheMutex_;
  GcString *CachedTypeName(const char *name);
  // Per-class fast path over CachedTypeName: the interned name object is
  // cached on the class's Code entry itself, so repeated type()/isinstance()
  // calls on instances of the same class answer with one atomic load and no
  // mutex, temporary string or hash lookup.
  GcString *CachedCodeTypeName(Code &code);
  // O(1) interned type-name lookup indexed by SlotType (excluding SlotObject
  // subtypes list/set/dict which are resolved via CachedTypeName). Filled lazily.
  GcString *slotTypeNameCache_[SlotEnd]{nullptr};
  GcString *SlotTypeName(SlotType t);
  uint32_t lenNameId_{0};
  uint32_t byteLenNameId_{0};
  uint32_t nameAttrId_{0};
  uint32_t resultAttrId_{0};
  uint32_t doneAttrId_{0};
  uint32_t stateAttrId_{0};
  uint32_t messageAttrId_{0};
  uint32_t filenameAttrId_{0};
  uint32_t linenoAttrId_{0};
  uint32_t colStartAttrId_{0};
  uint32_t colLenAttrId_{0};
  uint32_t classNameAttrId_{0};
  uint32_t stackAttrId_{0};
  const char *CachedMethodName(int id) {
    std::lock_guard<std::recursive_mutex> lock(lazyCacheMutex_);
    if (methodNameCache_[id] == nullptr) {
      GcString *gs = stringPool_.Intern(kBuiltinMethodNames_[id]);
      methodNameCache_[id] = gs->data.c_str();
    }
    return methodNameCache_[id];
  }

  // Eval/exec compilation cache: key = code string, value = the RESIDENT
  // base index of the codes appended to codes_ on first compile. Repeats
  // reuse the resident codes directly. The old copy-then-append flow
  // appended a fresh code set on every call and re-interned the whole
  // module symbol table, so a loop over the same eval string grew codes_
  // without bound and slowed down quadratically.
  struct EvalCacheEntry {
    size_t baseIdx;  // first resident code index in codes_
  };
  std::unordered_map<std::string, EvalCacheEntry> evalCache_;

  // Map: class code index -> defining module namespace object.
  // Used in InstCallMethod to set the correct moduleObject for instance method calls,
  // ensuring InstLoadGlobal resolves symbols against the defining module's symbol pool
  // rather than inheriting from the caller's module.
  Uint64FlatMap<Object *> classDefiningModule_;

  // Module registry: maps module name to its loaded code entry index in codes_.
  // Modules are loaded dynamically at runtime (like eval/exec), appended to codes_
  // with index remapping. Each module's .alc cache contains module-local indices only.
  std::unordered_map<std::string, size_t> moduleRegistry_;  // moduleName -> codeIndex of module entry code in codes_
  // Modules whose import-time body threw: InstImportModule reports the
  // failure on retry instead of re-executing the body (side effects replay).
  std::unordered_set<std::string> failedModuleNames_;
  // In-flight module body executions keyed by code index, and the coroutines
  // waiting for one to finish. Both are guarded by moduleImportMutex_. The
  // registry lists a module's codes at load time, but the namespace cache is
  // written only when the body frame retires; without the wait, a plain
  // import landing in that window pushed a second body frame, replaying the
  // top-level side effects and binding each coroutine to a different
  // namespace object.
  std::unordered_map<size_t, int> moduleInitPending_;
  std::unordered_map<size_t, std::vector<HeapFrame *>> moduleInitWaiters_;
  // Serializes InstImportModule's registry/dedup/code-pool mutations across
  // workers (double first-import used to compile the module twice).
  std::mutex moduleImportMutex_;

  std::unordered_map<std::string, size_t>
    moduleSourcePathToIndex_;  // canonical .al path -> codeIndex (file-path dedup)

  // Keep BytecodeCache objects alive for standalone .alc module string lifetime
  std::vector<std::unique_ptr<compiler::BytecodeCache>> alcCachePool_;

  // Dynamically load a module's codes into codes_ and remap indices.
  // Returns the absolute code index of the module's entry code in codes_.
  // This follows the same pattern as EvalOrExec: append + remap.
  size_t LoadModuleCodes(const std::vector<Code> &moduleCodes, const std::string &moduleName);
  // Hot reload (module hot reload): recompile one module and
  // re-run its body against the existing namespace. The module's state
  // (namespace attrs, live instances) is preserved; the body's side effects
  // run again, like Python's importlib.reload. Functions/classes re-bind to
  // the fresh code after the body retires; a class structure change refuses
  // with a guiding error before anything is installed.
  void ReloadModule(const std::string &moduleName);
  // Canonical dedup key for a source path (weakly_canonical; case-folded on
  // case-insensitive filesystems). Shared by the import dedup map and the
  // reload path-form lookup.
  static std::string CanonicalPathKey(const std::string &pathStr);
  // Resolves a reload path argument to the registry name of the loaded
  // module whose recorded source matches. Tries the argument as a file path
  // (relative paths anchor on the working directory), then with a .al suffix
  // appended, then as an entry-relative id with literal ".." segments (the
  // form an import statement writes; the registry stores the encoded form).
  std::string ResolveLoadedModuleByPath(const std::string &arg);
  // One module source file compiled for lazy loading / hot reload: codes
  // with compiler-owned string pointers stabilized into per-Code storage
  // (self-contained after the compiler dies), plus the diagnostics and the
  // dependency-closure fingerprints the bytecode-cache save path consumes.
  struct CompiledModuleSource {
    std::vector<Code> codes;
    std::vector<compiler::CachedDiagnostic> warnings;
    std::unordered_map<std::string, std::vector<compiler::DepFingerprintEntry>> closureEntries;
  };
  // Compile one .al source with the import compile path (scratch compiler,
  // entry dir anchored, the module's own directory added as an import path).
  // errorPrefix empty rethrows the original frontend error (lazy import
  // path); non-empty wraps it as "<prefix>syntax/compile error in '<mod>'"
  // (hot reload). Throws RuntimeError on any compile failure.
  CompiledModuleSource CompileModuleSourceFile(const std::string &moduleName, const std::string &sourcePath,
                                               const std::string &errorPrefix);
  // Structural class gate: rejects attr-layout / method-set / accessor-set /
  // weak-set / base-chain changes between the old and new revisions of one
  // module.
  void CheckModuleStructureCompatible(const std::vector<compiler::Code> &oldCodes,
                                      const std::vector<compiler::Code> &newCodes, const std::string &moduleName);
  // Re-runs one module body against its EXISTING namespace (state preserved:
  // functions/classes re-bind, variables keep their pre-reload values).
  // Failure snapshot for an in-flight reload body (namespace -> attr copy).
  std::unordered_map<Object *, std::unordered_map<uint32_t, Slot>> reloadSnapshots_;
  // The pre-reload base index per in-flight reload namespace (failure rollback).
  std::unordered_map<Object *, size_t> reloadOldBaseByNs_;
  // The source-path keys each in-flight reload moved off the old base
  // (rollback restores exactly these; modules loaded later keep their own).
  std::unordered_map<Object *, std::vector<std::string>> reloadMovedPathKeys_;
  // Retire one module body frame (import or reload): push the namespace to
  // the caller, re-home body globals, release the bookkeeping, pop the frame.
  void RetireModuleFrame();
  // Called at the module-retire handler for a reloadPreserveState frame:
  // re-binds callables from the retired frame's vars and drops the snapshot.
  void FinishReloadBody(Frame *frame);
  // Rolls an in-flight reload back (body fault unwind crosses the frame).
  void RollbackReloadBody(Frame *frame);

  // Intern string constant pointers into VM's stringPool_ for lifetime stability.
  void StabilizeConstants(std::vector<Constant> &constants);
  // Container-literal aggregate recursion for StabilizeConstants: re-points
  // nested str/bytes payloads into the VM's interned pool.
  void StabilizeAggregate(const std::shared_ptr<ConstantAggregate> &agg);

  // === Trace hook (sys.setTrace) ===
  Slot traceHook_;           // The installed trace function (SlotFunction when active, SlotVoid when not)
  bool traceActive_{false};  // Quick check - zero-cost branch when false
  // (The last-line tracker for redundant "line" event suppression lives in
  // VMExec - the hook fires on whichever thread executes the coroutine.)

  // Mirror of the main module frame's global variables, kept fresh by
  // MirrorMainModuleVar (hooked into InstStoreLocal/InstStoreGlobal for stores
  // that target the main module frame). The real module frame is cleared when
  // the main coroutine finishes (RunCoroSlice's DONE path), so exit handlers
  // copy globals from here. GC-rooted in GcMarkRoots and cleared before ReleaseAll.
  std::vector<Slot> moduleVarsMirror_;
  void MirrorMainModuleVar(ssize_t offset, const Slot &slot);

  // === Debug module (breakpoint, stepping) ===
  struct BreakPoint {
    std::string filename;
    int lineno;
  };
  std::vector<BreakPoint> breakPoints_;
  Slot debugCallback_;            // The debug hook function (called when breakpoint/step triggers)
  bool debugActive_{false};       // Quick check - zero-cost branch when no hook installed
  int debugStepMode_{0};          // 0=continue, 1=step into, 2=step over
  int stepOverFrameDepth_{0};     // For step-over: original frame depth at step command
  int debugPausedFrameDepth_{0};  // Frame depth at the point where debug paused (excluding callback frames)
  bool debugPaused_{false};       // True when VM is paused at a breakpoint/step

  // === JIT (Just-In-Time Compilation) ===
  // Config flags are VM-wide; the hot-path caches and the recorder live in
  // VMExec (each executor thread records/compiles its own traces). Evicted
  // traces from every executor are collected here for shutdown freeing.
  bool jitEnabled_{true};
  bool jitDump_{false};
  // Prime on purpose: a threshold that shares factors with a loop's trip
  // count makes the 1000th back-edge land on the same position every time
  // (observed: trip=100 loop where recording always started on the
  // loop-exit arrival - the first recorded instruction was the fused
  // compare taking the exit branch, aborting the attempt deterministically,
  // forever). A prime threshold rotates the start position across attempts.
  static constexpr uint32_t kHotThreshold = 1021;
  // Traces evicted from a VMExec jitTraceCache via a side exit. They cannot be
  // freed immediately: HandleJitSideExit runs from inside the trace's own
  // native code (the side-exit stub), so `delete` would munmap the code we
  // are returning into. A long-lived service evicts continuously, so parking
  // until shutdown would grow without bound; instead the pressure counter
  // triggers reclamation at trace-entry points, where the reclaiming thread
  // is outside JIT code and every executor's jitExecDepth_ is zero (no
  // thread can be executing any trace, so the parked mmaps are freeable).
  static constexpr size_t kMaxOrphanedTraces = 64;
  std::vector<jit::Trace *> orphanedTraces_;
  std::atomic<size_t> jitOrphanPressure_{0};
  // Frees parked orphaned traces when the pressure cap is exceeded and no
  // executor is inside JIT code. Called from the trace-entry sites.
  void ReclaimOrphanedTracesIfSafe();
  static thread_local VM *currentVmForJit_;
  static VM *currentForDump_;
  static constexpr uint64_t JitHotKey(size_t codeIndex, size_t pc) {
    return (static_cast<uint64_t>(codeIndex) << 32) | static_cast<uint64_t>(pc);
  }
  // AL_JIT=0 escape hatch: disables trace recording without a rebuild
  // (diagnosing compiled-trace misbehavior against the interpreter).
  static bool JitDisabled() {
    static const bool disabled = [] {
      const char *env = std::getenv("AL_JIT");
      return env != nullptr && std::atoi(env) == 0;
    }();
    return disabled;
  }
  bool IsJitTraceableLoop(size_t codeIndex, size_t loopPc);
  // Eviction request: bumps jitEvictEpoch_ and drops the calling executor's
  // cached traces (parked like side-exit evictions). Debug attach and a
  // container becoming observed both need every compiled trace gone: a
  // debug callback needs each line interpreted, and compiled traces bypass
  // the container observation layer. The other executors drop theirs in
  // JitSyncEviction, each on its own thread.
  void EvictJitTracesForDebug();
  // Drop the trace caches of one executor. Only ever called on that
  // executor's own thread: the caches are plain containers.
  void EvictJitTracesOnExec(VMExec *exec);
  // Bring the calling executor's trace caches up to date with
  // jitEvictEpoch_. An eviction requested from another thread is applied
  // here, on the thread that owns the caches. Called before a cached trace
  // is entered, so a trace invalidated by an eviction never runs again.
  void JitSyncEviction();
  std::atomic<uint64_t> jitEvictEpoch_{1};

 public:
  static VM *GetCurrentVmForJit() { return currentVmForJit_; }

  // The process's running VM for crash-dump name resolution (set at Run
  // entry, cleared at shutdown). Single running VM per process by contract
  // (CLI and embedded hosts); the dump replay only needs the code table.
  static VM *CurrentForDump() { return currentForDump_; }

  // Forensic name resolution for crash-dump replays: a recorded code index
  // (free-ring / frame-recorder stamps) maps back to its source function
  // name. Returns nullptr when the index is out of range - the dump came
  // from a different binary layout - so callers print the bare index.
  const char *CodeNameForDump(size_t codeIndex) const {
    if (codeIndex >= codes_.size()) {
      return nullptr;
    }
    return codes_[codeIndex].name.c_str();
  }
  void HandleJitSideExit(size_t codeIndex, uint32_t pc, uint32_t exitId, uint32_t tracePc);
  // Re-arm a failed compiled attr store for interpreter execution: pushes
  // the value (and, when the store pops its object off the stack, the raw
  // object slot) onto the operand stack so the store instruction can re-run
  // at its own pc with the interpreter's full semantics. Called from the
  // store's JIT side-exit stub via JitReplayStoreAttr.
  void JitReplayStoreAttrFromJit(uint64_t objRawSlot, uint64_t valueRawSlot, int32_t isFloat);
};

#define BINARY_OP(OpName, OpSymbol)                                                                                  \
  void VM::InstBinary##OpName(ssize_t offset) {                                                                      \
    if (CurrentStack().Size() < 2) {                                                                                 \
      throw TypeError("stack too small for binary " #OpSymbol " (" #OpName ")", GetCurrentFileName(),                \
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());                                 \
    }                                                                                                                \
    Slot rhs = std::move(CurrentStack().Back());                                                                     \
    CurrentStack().PopBack();                                                                                        \
    Slot lhs = std::move(CurrentStack().Back());                                                                     \
    if (lhs.IsInt() && rhs.IsInt()) {                                                                                \
      auto lhsVal = lhs.GetInt();                                                                                    \
      auto rhsVal = rhs.GetInt();                                                                                    \
      if (rhsVal == 0 && strcmp(#OpSymbol, "/") == 0) {                                                              \
        throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                                GetCurrentColLen());                                                                 \
      }                                                                                                              \
      if (strcmp(#OpSymbol, "/") == 0) {                                                                             \
        auto res = (double)lhsVal / (double)rhsVal;                                                                  \
        Slot slot = Slot::Float(res);                                                                                \
        LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot); \
        CurrentStack().Back() = std::move(slot);                                                                     \
      } else {                                                                                                       \
        /* Unsigned arithmetic: well-defined two's-complement wraparound; */                                         \
        /* signed overflow would be UB now that full int64 values exist. */                                          \
        auto res = static_cast<int64_t>(static_cast<uint64_t>(lhsVal) OpSymbol static_cast<uint64_t>(rhsVal));       \
        Slot slot = Slot::Int(res);                                                                                  \
        LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot); \
        CurrentStack().Back() = std::move(slot);                                                                     \
      }                                                                                                              \
    } else if (lhs.IsDouble() && rhs.IsDouble()) {                                                                   \
      auto lhsVal = lhs.GetFloat();                                                                                  \
      auto rhsVal = rhs.GetFloat();                                                                                  \
      if (rhsVal == 0.0 && strcmp(#OpSymbol, "/") == 0) {                                                            \
        throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                                GetCurrentColLen());                                                                 \
      }                                                                                                              \
      auto res = lhsVal OpSymbol rhsVal;                                                                             \
      Slot slot = Slot::Float(res);                                                                                  \
      LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().Back() = std::move(slot);                                                                       \
    } else if (lhs.IsInt() && rhs.IsDouble()) {                                                                      \
      auto lhsVal = lhs.GetInt();                                                                                    \
      auto rhsVal = rhs.GetFloat();                                                                                  \
      if (rhsVal == 0.0 && strcmp(#OpSymbol, "/") == 0) {                                                            \
        throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                                GetCurrentColLen());                                                                 \
      }                                                                                                              \
      auto res = ((double)lhsVal)OpSymbol rhsVal;                                                                    \
      Slot slot = Slot::Float(res);                                                                                  \
      LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().Back() = std::move(slot);                                                                       \
    } else if (lhs.IsDouble() && rhs.IsInt()) {                                                                      \
      auto lhsVal = lhs.GetFloat();                                                                                  \
      auto rhsVal = rhs.GetInt();                                                                                    \
      if (rhsVal == 0 && strcmp(#OpSymbol, "/") == 0) {                                                              \
        throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),  \
                                GetCurrentColLen());                                                                 \
      }                                                                                                              \
      auto res = lhsVal OpSymbol((double)rhsVal);                                                                    \
      Slot slot = Slot::Float(res);                                                                                  \
      LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().Back() = std::move(slot);                                                                       \
    } else if (lhs.IsString() || rhs.IsString()) {                                                                   \
      if (strcmp(#OpSymbol, "+") != 0) {                                                                             \
        throw TypeError("only '+' is supported for string operation", GetCurrentFileName(), GetCurrentLineno(),      \
                        GetCurrentColStart(), GetCurrentColLen());                                                   \
      }                                                                                                              \
      {                                                                                                              \
        const size_t _lhsBytes = GetSlotStrLen(lhs);                                                                 \
        const size_t _rhsBytes = GetSlotStrLen(rhs);                                                                 \
        if (_lhsBytes > (1u << 31) || _rhsBytes > (1u << 31)) {                                                      \
          BustConcatLength(lhs, rhs, _lhsBytes, _rhsBytes);                                                          \
        }                                                                                                            \
      }                                                                                                              \
      GcGuard _g;                                                                                                    \
      std::string result;                                                                                            \
      result.reserve(GetSlotStrLen(lhs) + GetSlotStrLen(rhs));                                                       \
      AppendSlotStr(lhs, result);                                                                                    \
      AppendSlotStr(rhs, result);                                                                                    \
      GcString *gs = stringPool_.StoreUnique(std::move(result));                                                     \
      Slot slot = Slot::String(gs);                                                                                  \
      LOG_D << "result: " << ToString(lhs) << ' ' << #OpSymbol << ' ' << ToString(rhs) << " = " << ToString(slot);   \
      CurrentStack().Back() = std::move(slot);                                                                       \
    } else {                                                                                                         \
      throw TypeError(                                                                                               \
        "unsupported types for binary operation[" #OpSymbol "]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",     \
        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());                         \
    }                                                                                                                \
  }

// Unary minus operation (negate value)
#define UNARY_MINUS_OP()                                                                                     \
  void VM::InstUnaryMinus(ssize_t offset) {                                                                  \
    if (CurrentStack().Empty()) {                                                                            \
      throw TypeError("stack is empty for unary minus", GetCurrentFileName(), GetCurrentLineno(),            \
                      GetCurrentColStart(), GetCurrentColLen());                                             \
    }                                                                                                        \
    Slot val = std::move(CurrentStack().Back());                                                             \
    Slot result;                                                                                             \
    if (val.IsInt()) {                                                                                       \
      /* Unsigned negate: INT64_MIN wraps to itself (two's complement), not UB. */                           \
      result = Slot::Int(static_cast<int64_t>(0 - static_cast<uint64_t>(val.GetInt())));                     \
    } else if (val.IsFloat()) {                                                                              \
      result = Slot::Float(-val.GetFloat());                                                                 \
    } else {                                                                                                 \
      throw TypeError("unary minus only supports int or float, got: " + ToString(val), GetCurrentFileName(), \
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());                         \
    }                                                                                                        \
    LOG_D << "unary minus: -" << ToString(val) << " = " << ToString(result);                                 \
    CurrentStack().Back() = std::move(result);                                                               \
  }

// Unary logical not operation (invert boolean)
// Shared truth table for condition contexts (InstJumpTrue / InstJumpFalse /
// InstUnaryNot): strings and bytes use the carried byte length (embedded NUL
// safety), containers stay rejected so every truthiness site agrees
// Returns false when the type is not usable as a
// condition, in which case the caller raises its own guiding TypeError.
inline bool VM::SlotConditionTruth(const Slot &val, bool &out) {
  switch (val.Type()) {
    case SlotBool: {
      out = val.GetBool();
      return true;
    }
    case SlotVoid: {
      out = false;
      return true;
    }
    case SlotInt: {
      out = (val.GetInt() != 0);
      return true;
    }
    case SlotFloat: {
      out = (val.GetFloat() != 0.0);
      return true;
    }
    case SlotString: {
      // Truthiness must use the carried byte length, not strlen: strings may
      // legally contain embedded NUL bytes, and a NUL-leading
      // non-empty string would read as falsy through strlen.
      out = (val.GetString() != nullptr && val.GetString()->ByteLen() > 0);
      return true;
    }
    case SlotBytes: {
      out = (val.GetBytes() != nullptr && val.GetBytes()->ByteLen() > 0);
      return true;
    }
    case SlotTypeType: {
      out = true;
      return true;
    }
    case SlotException: {
      out = true;
      return true;
    }
    case SlotNativeClass: {
      out = true;
      return true;
    }
    case SlotPtr: {
      out = (val.GetPtr() != nullptr);
      return true;
    }
    default:
      return false;
  }
}

#define UNARY_NOT_OP()                                                                                                \
  void VM::InstUnaryNot(ssize_t offset) {                                                                             \
    if (CurrentStack().Empty()) {                                                                                     \
      throw TypeError("stack is empty for unary not", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), \
                      GetCurrentColLen());                                                                            \
    }                                                                                                                 \
    Slot val = std::move(CurrentStack().Back());                                                                      \
    Slot result;                                                                                                      \
    bool truth = false;                                                                                               \
    if (SlotConditionTruth(val, truth)) {                                                                             \
      result = Slot::Bool(!truth);                                                                                    \
    } else {                                                                                                          \
      throw TypeError("unary not only supports bool, int, float, string or bytes, got: " + ToString(val),             \
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());            \
    }                                                                                                                 \
    LOG_D << "unary not: not " << ToString(val) << " = " << ToString(result);                                         \
    CurrentStack().Back() = std::move(result);                                                                        \
  }

#define COMPARE_OP(CompareOpSymbol)                                                                                   \
  bool operator CompareOpSymbol(const Slot &lhs, const Slot &rhs) {                                                   \
    if (lhs.IsInlineInt() && rhs.IsInlineInt()) {                                                                     \
      /* Hot path: both inline Int47 - branch-free decode, no box test. */                                            \
      auto lhsVal = lhs.GetInlineInt();                                                                               \
      auto rhsVal = rhs.GetInlineInt();                                                                               \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                       \
      LOG_D << "compare II result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsInt() && rhs.IsInt()) {                                                                          \
      /* One or both heap-boxed int64 - box-aware decode. */                                                          \
      auto lhsVal = lhs.GetInt();                                                                                     \
      auto rhsVal = rhs.GetInt();                                                                                     \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                       \
      LOG_D << "compare II result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsDouble() && rhs.IsDouble()) {                                                                    \
      auto lhsVal = lhs.GetFloat();                                                                                   \
      auto rhsVal = rhs.GetFloat();                                                                                   \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                       \
      LOG_D << "compare FF result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsInt() && rhs.IsDouble()) {                                                                       \
      auto lhsVal = lhs.GetInt();                                                                                     \
      auto rhsVal = rhs.GetFloat();                                                                                   \
      auto res = ((double)lhsVal)CompareOpSymbol rhsVal;                                                              \
      LOG_D << "compare IF result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsDouble() && rhs.IsInt()) {                                                                       \
      auto lhsVal = lhs.GetFloat();                                                                                   \
      auto rhsVal = rhs.GetInt();                                                                                     \
      auto res = lhsVal CompareOpSymbol((double)rhsVal);                                                              \
      LOG_D << "compare FI result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsString() && rhs.IsString()) {                                                                    \
      int cmp_res;                                                                                                    \
      if (lhs.GetString() == rhs.GetString()) {                                                                       \
        cmp_res = 0;                                                                                                  \
      } else {                                                                                                        \
        /* NUL-safe full-content ordering; GcStrData is a */                                                          \
        /* basic_string, so compare() is char_traits memcmp semantics */                                              \
        cmp_res = lhs.GetString()->data.compare(rhs.GetString()->data);                                               \
      }                                                                                                               \
      auto res = cmp_res CompareOpSymbol 0;                                                                           \
      LOG_D << "compare STR result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsBool() && rhs.IsBool()) {                                                                        \
      auto lhsVal = lhs.GetBool();                                                                                    \
      auto rhsVal = rhs.GetBool();                                                                                    \
      auto res = lhsVal CompareOpSymbol rhsVal;                                                                       \
      LOG_D << "compare BB result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsTypeType() && rhs.IsTypeType()) {                                                                \
      auto res = strcmp(lhs.GetString()->c_str(), rhs.GetString()->c_str()) CompareOpSymbol 0;                        \
      LOG_D << "compare TT result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsVoid() && rhs.IsVoid()) {                                                                        \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0);                                                               \
      LOG_D << "compare VV result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsBytes() && rhs.IsBytes()) {                                                                      \
      const auto *lgb = lhs.GetBytes();                                                                               \
      const auto *rgb = rhs.GetBytes();                                                                               \
      size_t lLen = (lgb != nullptr) ? lgb->ByteLen() : 0;                                                            \
      size_t rLen = (rgb != nullptr) ? rgb->ByteLen() : 0;                                                            \
      int cmpRes = 0;                                                                                                 \
      if (lgb == rgb) {                                                                                               \
        cmpRes = 0;                                                                                                   \
      } else {                                                                                                        \
        size_t minLen = (lLen < rLen) ? lLen : rLen;                                                                  \
        cmpRes = (minLen > 0) ? memcmp(lgb->data.data(), rgb->data.data(), minLen) : 0;                               \
        if (cmpRes == 0) {                                                                                            \
          cmpRes = (lLen < rLen) ? -1 : (lLen > rLen) ? 1 : 0;                                                        \
        }                                                                                                             \
      }                                                                                                               \
      bool res = (cmpRes CompareOpSymbol 0);                                                                          \
      LOG_D << "compare BTS result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsVoid() || rhs.IsVoid()) {                                                                        \
      bool res = (strcmp(#CompareOpSymbol, "!=") == 0);                                                               \
      LOG_D << "compare VX result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsException() && rhs.IsException()) {                                                              \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.GetObject() == rhs.GetObject()) : true;                 \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.GetObject() != rhs.GetObject());                            \
      LOG_D << "compare EX result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.IsPtr() && rhs.IsPtr()) {                                                                          \
      bool res = (strcmp(#CompareOpSymbol, "==") == 0) ? (lhs.GetObject() == rhs.GetObject()) : true;                 \
      if (strcmp(#CompareOpSymbol, "!=") == 0) res = (lhs.GetObject() != rhs.GetObject());                            \
      LOG_D << "compare PP result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else if (lhs.Tag() == rhs.Tag()) {                                                                              \
      /* Same unhandled type (objects, functions, ...): == / != compare */                                            \
      /* identity; ordering is not supported and returns false (the     */                                            \
      /* fused local-local form answers the same - one semantics).      */                                            \
      bool res;                                                                                                       \
      if (strcmp(#CompareOpSymbol, "==") == 0) {                                                                      \
        res = (lhs.GetOffset() == rhs.GetOffset());                                                                   \
      } else if (strcmp(#CompareOpSymbol, "!=") == 0) {                                                               \
        res = (lhs.GetOffset() != rhs.GetOffset());                                                                   \
      } else {                                                                                                        \
        res = false;                                                                                                  \
      }                                                                                                               \
      LOG_D << "compare TT result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    } else {                                                                                                          \
      /* Different types: != is true, == is false, ordering is false */                                               \
      bool res = (strcmp(#CompareOpSymbol, "!=") == 0);                                                               \
      LOG_D << "compare XX result: " << (res ? "true" : "false") << ", " << ToString(lhs) << ' ' << #CompareOpSymbol  \
            << ' ' << ToString(rhs);                                                                                  \
      return res;                                                                                                     \
    }                                                                                                                 \
  }
// Slot conversion helpers (defined in module_api.cc)
LangSlot ConvertVmSlotToLangSlot(VM *vm, const Slot &slot);
Slot ConvertLangSlotToVmSlot(VM *vm, const LangSlot &aslot);
void CleanupUnconsumedArgs(LangSlot *args, size_t count);
void FreeLangSlotString(const char *str);
void ConsumeIteratorProducedRef(const LangSlot &out);
// Sweep of the scope a native iterator advance opened (see
// VM::AdvanceIterator): releases every handout of the advance except the
// produced object or iterator, whose creation reference the caller consumes.
void CleanupIteratorAdvanceHandouts(const LangSlot *produced);
void SnapshotCallResultRetainers(std::vector<Object *> &out);
void ClearCallResultRetainers();
void SnapshotNativeHeldRefs(std::vector<GcHeader *> &out);
// Native-held closures (LangFuncRef handouts): the root walk's Callable
// surface. Native threads mutate without parking, so it snapshots under its
// own mutex.
void SnapshotNativeHeldCallables(std::vector<CallableExt *> &out);
void ClearNativeHeldCallables();
// Leak-canary capture (see gc_canary.cc): (header, site) pairs, stamped
// entries only - taken in ~VM before the registry clears.
void SnapshotNativeHeldSites(std::vector<std::pair<GcHeader *, const char *>> &out);
// StdoutWriteState lifecycle audit: every allocation and free walks one
// ring; the shutdown-side deletes validate liveness and skip an
// already-freed state (reporting it) instead of aborting, flushing the
// ring beside the crash dumps for post-mortem attribution.
void StdoutStateAuditAlloc(void *st, const char *site);
void StdoutStateAuditFree(void *st, const char *site);
bool StdoutStateAuditIsLive(void *st);
void StdoutStateAuditReportStale(void *st, const char *site);
void StdoutStateAuditFlush(const char *why);
// Weak-registry probe support (AL_RAWHOLDER_PROBE): registry membership check
// for VM::ScanWeakRegistriesForPtr.
bool GcNativeHeldRegistryContains(GcHeader *h);
void ClearNativeHeldRefs();
void PushLangSlotScope();
void PopLangSlotScope();

// Crash-path terminal restore (defined in terminal.cc, one arm per platform): undoes
// setRawMode(true) from the signal/abort/SEH crash handlers before the
// forensics run. Those handlers _Exit past atexit, so without this a TUI app
// dying in raw mode leaves the user's terminal without echo or line
// discipline. Async-signal-safe on POSIX (tcsetattr + pthread_sigmask only);
// WinAPI-only on Windows.
void CrashRestoreTerminal();

// RAII guard for LangSlot scope - ensures PopLangSlotScope is called on scope exit
// (including exception paths).
class LangSlotScopeGuard {
 public:
  LangSlotScopeGuard() { PushLangSlotScope(); }
  ~LangSlotScopeGuard() { PopLangSlotScope(); }
  LangSlotScopeGuard(const LangSlotScopeGuard &) = delete;
  LangSlotScopeGuard &operator=(const LangSlotScopeGuard &) = delete;
};

}  // namespace vm
}  // namespace lang
#endif  // __VM_VM_H__
