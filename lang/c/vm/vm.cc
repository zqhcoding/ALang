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

#include "vm/vm.h"
#include "vm/crash_dump.h"
#include "vm/terminal.h"
#include "core/builtin/builtin_internal.h"
#include "common/logger.h"
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <atomic>
#include <mutex>
#include <cmath>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#include <intrin.h>
#include "native/win_module_loader.h"
#define read _read
#define STDIN_FILENO 0
#ifndef STDOUT_FILENO
#define STDOUT_FILENO 1
#endif
#else
#include <dlfcn.h>
#include <sys/stat.h>
#endif

// Caller return address for COROTRACE debug traces. MSVC spells the builtin
// _ReturnAddress() (intrin.h); gcc/clang use __builtin_return_address.
#if defined(_MSC_VER)
#define AL_RETURN_ADDRESS() _ReturnAddress()
#else
#define AL_RETURN_ADDRESS() __builtin_return_address(0)
#endif
#include <functional>
#include <numeric>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <filesystem>

#include "common/common.h"
#include "common/crash_stack.h"
#include "common/env_limits.h"

#include "lexer/lexer.h"
#include "parser/parser.h"
#include "compiler/compiler.h"
#include "compiler/cache/bytecode_cache.h"
#include "compiler/cache/module_path.h"
#include "vm/intrinsic.h"
#include "jit/ir.h"
#include "jit/trace_recorder.h"
#include "jit/trace_compiler_arch.h"
#include "jit/jit_runtime.h"

#if !defined(_WIN32)
#include <termios.h>
#include <unistd.h>
#include <sys/select.h>
#include <fcntl.h>
#include <errno.h>
#endif  // !_WIN32

// Starvation guard (RunAndBlock): minimum spacing between non-blocking stdin
// polls while coroutine activity is continuous and a reader waits. Generous
// enough that normal workloads never hit it more than a few times per second.
namespace {
constexpr uint64_t kStarvedStdinPollIntervalMs = 50;
constexpr uint64_t kStarvedStdoutPollIntervalMs = 20;
}  // namespace

// Coroutine state names used by the coroutine/event-loop scheduling traces.
static const char *CoroStateStr(lang::vm::CoroState s) {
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

namespace lang {
namespace native {

void RegisterNativeClassHandlers(vm::VM &vm) {
  for (const auto &def : NativeClassRegistry::Instance().All()) {
    if (def.factory) {
      vm.RegisterNativeClass(def.name, def.attrNames, def.factory);
    }
  }
}

}  // namespace native

namespace vm {

// HeapFrame leak-diagnosis counters (see vm.h). AL_FRAME_TRACE=1 prints the
// create/destroy deltas every 5000th construction to stderr.
std::atomic<uint64_t> HeapFrame::traceCreated{0};
std::atomic<uint64_t> HeapFrame::traceDestroyed{0};

namespace {
bool FrameTraceEnabled() {
  static const bool on = std::getenv("AL_FRAME_TRACE") != nullptr;
  return on;
}
// Short thread-id string for coroutine-lifecycle traces (raw thread id, so
// main/worker slices are distinguishable in AL_CO_TRACE output). Only used
// under AL_CO_TRACE.
std::string GetTidStr() {
  std::ostringstream oss;
  oss << std::this_thread::get_id();
  return oss.str();
}
}  // namespace

// Exception-safe save/restore of the slice fault-classification markers
// (VMExec::observerDriveTarget_ / VMExec::sliceNoObserver_) around a nested
// RunCoroSlice drive. An observer-driven fault rethrows out of RunCoroSlice;
// a plain restore sequence after the call is skipped by that unwind and the
// stale marker leaks into the ambient scheduler state. A leaked drive target
// can later alias a DIFFERENT coroutine (SlabAllocator reuses frame
// addresses), misclassifying its pump-run fault as an observation drive - the
// rethrow then unwinds with no observer on the stack and kills the process -
// or it can swallow a main-coroutine SystemExit into the pump-containment
// branch, turning a clean exit into a deferred fatal report. The destructor
// restores both markers on every exit path.
class SliceFaultClassifyGuard {
 public:
  SliceFaultClassifyGuard(VMExec &exec, HeapFrame *driveTarget, bool noObserver)
      : exec_(exec), savedDrive_(exec.observerDriveTarget_), savedNoObserver_(exec.sliceNoObserver_) {
    exec_.observerDriveTarget_ = driveTarget;
    exec_.sliceNoObserver_ = noObserver;
  }
  ~SliceFaultClassifyGuard() {
    exec_.observerDriveTarget_ = savedDrive_;
    exec_.sliceNoObserver_ = savedNoObserver_;
  }
  SliceFaultClassifyGuard(const SliceFaultClassifyGuard &) = delete;
  SliceFaultClassifyGuard &operator=(const SliceFaultClassifyGuard &) = delete;

 private:
  VMExec &exec_;
  HeapFrame *savedDrive_;
  bool savedNoObserver_;
};

HeapFrame::HeapFrame() {
  refcount = 0;
  if (FrameTraceEnabled()) {
    uint64_t n = traceCreated.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n % 5000 == 0) {
      std::fprintf(
        stderr, "[FRAMETRACE] created=%llu destroyed=%llu live=%lld\n",
        (unsigned long long)traceCreated.load(std::memory_order_relaxed),
        (unsigned long long)traceDestroyed.load(std::memory_order_relaxed),
        (long long)(traceCreated.load(std::memory_order_relaxed) - traceDestroyed.load(std::memory_order_relaxed)));
      std::fflush(stderr);
    }
  }
}

HeapFrame::~HeapFrame() {
  if (FrameTraceEnabled()) {
    traceDestroyed.fetch_add(1, std::memory_order_relaxed);
  }
  // Close and release the frame's parked open-upvalue chain: the frame may
  // be GC-freed while parked (cancelled, abandoned, or DONE-unswept), and
  // its chain references would otherwise leak - or, once another holder
  // releases, dangle into the reaper's free path. Closing materializes the
  // captured value (the frame's stack is still readable in the destructor
  // body); releasing drops this chain's reference exactly like the pop-time
  // CloseUpvaluesForFrame.
  Upvalue *uv = openUpvalues;
  while (uv != nullptr) {
    Upvalue *next = uv->next;
    if (!uv->isClosed && uv->stackPtr != nullptr) {
      uv->heapValue = *uv->stackPtr;
      uv->isClosed = true;
      uv->stackPtr = nullptr;
    }
    uv->next = nullptr;
    uv->release();
    uv = next;
  }
  openUpvalues = nullptr;
}

void VM::RegisterNativeClass(const std::string &name, const std::vector<std::string> &attrNames,
                             native::NativeClassFactory factory) {
  nativeClassIndex_[name] = nativeClasses_.size();
  nativeClasses_.push_back(
    {name, attrNames,
     [factory](VM *vm, const std::vector<Slot> &args, const std::string &filename, int lineno, int colStart,
               int colLen) -> Slot { return factory(args, filename, lineno, colStart, colLen); }});
}

VM::VM(Compiler *compiler, bool singleFunctionMode)
    : filename_{compiler->filename()}, singleFunctionMode_{singleFunctionMode} {
  // AL_RECURSION_LIMIT: ALang function-recursion depth (VM frame depth),
  // incl. the entry frame. Shared strict resolver (warn + fallback).
  maxFrameDepth_ = static_cast<size_t>(ResolveEnvLimit("AL_RECURSION_LIMIT", kDefaultMaxRecursionDepth));
  // AL_CO_WAIT_CHAIN_DEPTH: nested coroutine wait-drive pump depth (native
  // recursion of RunCoroUntilDone -> RunCoroSlice -> HandleCoroMethod ->
  // RunCoroUntilDone). Same strict resolver contract as AL_RECURSION_LIMIT.
  maxWaitDriveDepth_ = static_cast<size_t>(ResolveEnvLimit("AL_CO_WAIT_CHAIN_DEPTH", kDefaultMaxWaitDriveDepth));
  // The constructing thread is the VM's main thread (Run() must be called
  // from it). Recorded here - not in Run() - so a module-API host binding a
  // pool exec BEFORE the first Run() does not race the assignment when
  // EnsureExecBound compares against it.
  mainThreadId_ = std::this_thread::get_id();
  E().thrownValue_ = Slot::Void();
  GcCollector::instance().SetVM(this);
  native::RegisterNativeClassHandlers(*this);
  for (const auto &c : compiler->codes()) {
    codes_.push_back(c);
  }
  // Fix string pointers after copy: Compiler's Code.stringPool storage may be freed
  for (auto &code : codes_) {
    StabilizeConstants(code.constants);
    StabilizeConstants(code.argDefaults);
    PreInternCodeStringConstants(code);
  }
  InitNameInternIds();
  InitEventLoop();
}

VM::VM(const std::vector<Code> &codes, const std::string &filename, bool singleFunctionMode)
    : filename_{filename}, singleFunctionMode_{singleFunctionMode} {
  maxFrameDepth_ = static_cast<size_t>(ResolveEnvLimit("AL_RECURSION_LIMIT", kDefaultMaxRecursionDepth));
  maxWaitDriveDepth_ = static_cast<size_t>(ResolveEnvLimit("AL_CO_WAIT_CHAIN_DEPTH", kDefaultMaxWaitDriveDepth));
  // See the Compiler-ctor comment: the constructing thread is the main
  // thread; recording it here avoids a race with pre-Run pool-exec binding.
  mainThreadId_ = std::this_thread::get_id();
  E().thrownValue_ = Slot::Void();
  GcCollector::instance().SetVM(this);
  native::RegisterNativeClassHandlers(*this);
  for (const auto &c : codes) {
    codes_.push_back(c);
  }
  for (auto &code : codes_) {
    StabilizeConstants(code.constants);
    StabilizeConstants(code.argDefaults);
    PreInternCodeStringConstants(code);
  }
  InitNameInternIds();
  InitEventLoop();
}

void VM::CleanupCoroNativeContexts() {
  // Walk the GC heap and free native-module context held in any HeapFrame's
  // coroNativeContext. Called from ~VM/EmergencyReleaseAll before ReleaseAll so
  // native modules can free their timer/IO state (e.g., TimeAsyncContext).
  // Without this, coroutines abandoned in CORO_WAITING at process exit leak
  // their native context (ASAN reports).
  //
  // coroNativeContext may be either a raw void* (no cleanup registered) or a
  // heap-allocated CoroNativeContextEntry wrapping (ctx, cleanup). The entry
  // is only present when CoroBlock ran with a registered cleanup; otherwise
  // the raw pointer belongs to the native module and is not freed here.
  auto &gc = GcCollector::instance();
  gc.ForEachObject([](GcHeader *obj) {
    if (obj->type != GcType_HeapFrame) {
      return;
    }
    auto *hf = reinterpret_cast<HeapFrame *>(obj);
    if (hf->coroNativeContext == nullptr) {
      return;
    }
    // Only free if CoroBlock wrapped it in an entry (coroNativeContextWrapped
    // flag set). Raw contexts (no cleanup registered, or already unwrapped by
    // CoroUnblock) are left alone - their native module owns them.
    if (hf->coroNativeContextWrapped) {
      auto *entry = static_cast<CoroNativeContextEntry *>(hf->coroNativeContext);
      if (entry->cleanup != nullptr) {
        entry->cleanup(entry->ctx);
      }
      delete entry;
      hf->coroNativeContext = nullptr;
      hf->coroNativeContextWrapped = false;
    }
  });
  // Cancel-consumed parks whose module could not release mid-run deferred
  // their shutdown cleanup here (the frames' entries were detached at
  // cancel time, so the heap walk above no longer sees them).
  std::vector<CoroNativeContextEntry *> deferred;
  {
    std::lock_guard<std::mutex> lock(abandonedParksMutex_);
    deferred.swap(abandonedParks_);
  }
  for (auto *entry : deferred) {
    if (entry->cleanup != nullptr) {
      entry->cleanup(entry->ctx);
    }
    delete entry;
  }
}

void VM::EmergencyReleaseAll() {
  // Shutdown stdout flush FIRST: parked writers' remainders must be pushed
  // and fd 1 restored to blocking before anything frees the park registry
  // (see RestoreStdoutAtExit - the blocking restore is what keeps the kernel
  // from discarding a just-completed nonblocking write's tail at exit).
  RestoreStdoutAtExit();
  // Detached module background threads (async connect/DNS/work-queue
  // completions) may still be mid-flight: from here on they must not touch
  // the api structs or the event loop.
  MarkModuleShutdownLatch();
  // Release cached native module namespace objects and coroutine queues, then
  // run ReleaseAll to free every GC heap object. Mirrors ~VM() cleanup but is
  // safe to call before exit() (no double-cleanup: ~VM() won't run after exit).
  for (auto &code : codes_) {
    if (code.cachedPlainMethodClosure != nullptr) {
      static_cast<CallableExt *>(code.cachedPlainMethodClosure)->release();
      code.cachedPlainMethodClosure = nullptr;
    }
    if (code.cachedClassInitVars != nullptr) {
      delete static_cast<std::vector<Slot> *>(code.cachedClassInitVars);
      code.cachedClassInitVars = nullptr;
    }
    if (code.cachedClosure != nullptr) {
      auto *closureMap = static_cast<std::unordered_map<std::string, Slot> *>(code.cachedClosure);
      delete closureMap;
      code.cachedClosure = nullptr;
    }
  }
  for (auto &[name, entry] : nativeModuleCache_) {
    entry.namespaceObj = nullptr;
  }
  readyQueue_.clear();
  stdinBlockedCoros_.clear();
  stdoutBlockedCoros_.clear();
  stdoutLockWaiters_.clear();
  stdoutWriteOwner_ = nullptr;
  for (auto &f : E().frameStack_) {
    f.slots.Clear();
    f.vars.clear();
    f.names.reset();
    f.savedVars.reset();
    f.initializerOverrides.reset();
    f.usedInitializerOverrides.reset();
    f.retainedCallable = Slot();
  }
  moduleVarsMirror_.clear();
  moduleCache_.clear();
  E().openUpvalues_ = nullptr;
  E().exceptionHandlers_.clear();
  E().thrownValue_ = Slot();
  E().coroExceptionValue = Slot();
  traceHook_ = Slot();
  stringPool_.Clear();
  CleanupCoroNativeContexts();
  // Free JIT state. ~VM() does this at vm.cc:280-284, but exit()/std::exit()
  // (and the unhandled-exception path) skip stack unwinding, so ~VM() never
  // runs; without this, ASAN reports E().jitTraceCache_ traces and E().jitRecorder_
  // as leaks on every program that exits via exit() (common in test scripts).
  E().jitTraceCache_.ForEach([](const uint64_t &key, jit::Trace *&trace) { delete trace; });
  E().jitTraceCache_.Clear();
  for (auto *t : orphanedTraces_) {
    delete t;
  }
  orphanedTraces_.clear();
  delete E().jitRecorder_;
  E().jitRecorder_ = nullptr;
  currentVmForJit_ = nullptr;
  // Free pool-thread execs (chunk callbacks etc.): threads may still be
  // alive at exit; the execs' heap vectors are reclaimed here to keep ASAN
  // clean, matching the jit state teardown above.
  for (auto *pe : poolExecs_) {
    delete pe;
  }
  poolExecs_.clear();
  GcCollector::instance().ReleaseAll();
  // Release exit handlers after all GC objects are freed: registered handlers
  // are function slots whose ~Slot releases CallableExts (and their upvalues),
  // so the upvalue pool below must still be valid (mirrors debugCallback_ in ~VM).
  exitHandlers_.clear();
  // Release upvalues after all GC objects are freed (mirrors ~VM at
  // vm.cc:281-287). GC-object slots hold closures whose ~CallableExt calls
  // release() on their upvalues; freeing upvalues first would leave those
  // slots referencing already-deleted upvalues (use-after-free).
  upvaluePool_.Clear();
  // Release native module handles after ReleaseAll (CallFinalizer in
  // ReleaseAll may still touch module namespaces during __finalize).
  // ~VM() does the same cleanup, but it does not run after exit(); without
  // this, ASAN would report api as leaks on error-exit paths.
  //
  // The dlopen handles are intentionally NOT released here (no
  // dlclose/FreeLibrary). A module's blocking-work-queue worker may still be
  // blocked inside that module's code (e.g. fopen on a FIFO whose writer
  // never comes) with no way to wake or join it; unloading the DSO would
  // make the worker return into unmapped code when the I/O does complete.
  // The handles are reclaimed by the OS at process exit.
  for (auto &[name, entry] : nativeModuleCache_) {
    delete entry.api;
  }
  nativeModuleCache_.clear();
}

VM::~VM() {
  sysmon_.Stop();
  // Shutdown stdout flush (normal-completion path): the last cooperative
  // write may have completed microseconds ago with its tail still sitting
  // un-transferred in the tty outq; RestoreStdoutAtExit drains parked
  // remainders and flips fd 1 back to blocking so the process end cannot
  // discard them.
  RestoreStdoutAtExit();
  // Detached module background threads may still be mid-flight: from here on
  // they must not touch the api structs or the event loop.
  MarkModuleShutdownLatch();
  for (auto &code : codes_) {
    if (code.cachedPlainMethodClosure != nullptr) {
      static_cast<CallableExt *>(code.cachedPlainMethodClosure)->release();
      code.cachedPlainMethodClosure = nullptr;
    }
    if (code.cachedClassInitVars != nullptr) {
      delete static_cast<std::vector<Slot> *>(code.cachedClassInitVars);
      code.cachedClassInitVars = nullptr;
    }
    if (code.cachedClosure != nullptr) {
      auto *closureMap = static_cast<std::unordered_map<std::string, Slot> *>(code.cachedClosure);
      delete closureMap;
      code.cachedClosure = nullptr;
    }
  }
  // Detach cached native module namespace objects from the cache. They were
  // GcRef'd in InstImportNativeModule; ReleaseAll below frees them (and their
  // attrs' NativeFuncExt slots) unconditionally. Do NOT GcUnref here - if Run()
  // completed, mainCoro's stack Slot already GcUnref'd them to 0 and freed
  // them, making this pointer dangling.
  for (auto &[name, entry] : nativeModuleCache_) {
    entry.namespaceObj = nullptr;
  }
  // Detach coroutines still in the scheduler queues. mainCoro is normally
  // freed by RunCoroUntilDone's cleanup (balanced by the GcRef in Run), but
  // if Run() was never called or threw before completion, it remains in the
  // heap and ReleaseAll will free it. Do NOT GcUnref - let ReleaseAll handle
  // all objects uniformly.
  readyQueue_.clear();
  stdinBlockedCoros_.clear();
  stdoutBlockedCoros_.clear();
  stdoutLockWaiters_.clear();
  stdoutWriteOwner_ = nullptr;
  // Clear E().frameStack_ slots (frames may hold GC refs). Note: Run() clears
  // E().frameStack_ itself, so this is mainly for the never-run case.
  for (auto &f : E().frameStack_) {
    f.slots.Clear();
    f.vars.clear();
    f.names.reset();
    f.savedVars.reset();
    f.initializerOverrides.reset();
    f.usedInitializerOverrides.reset();
    f.retainedCallable = Slot();
  }
  moduleVarsMirror_.clear();
  moduleCache_.clear();
  E().openUpvalues_ = nullptr;  // Upvalue objects are owned by upvaluePool_
  E().exceptionHandlers_.clear();
  E().thrownValue_ = Slot();
  E().coroExceptionValue = Slot();
  traceHook_ = Slot();  // May hold a CallableExt; clear before final sweep
  stringPool_.Clear();
  CleanupCoroNativeContexts();
  ClearCallResultRetainers();  // Clear thread-local retainer set before ReleaseAll
  // Release all remaining GC heap objects unconditionally. All roots above
  // have been cleared, so this frees every Object/List/Dict/GcString/HeapFrame
  // and their malloc-backed internal buffers (FlatHashMap buckets, std::vector
  // elements, std::string data) which ASAN tracks. __finalize is run on objects
  // with native resources. Must run before SetVM(nullptr) - CallFinalizer
  // needs vm_ to look up __finalize.
  GcCollector::instance().ReleaseAll();
  GcCollector::instance().SetVM(nullptr);
  // Clear debugCallback_ after ReleaseAll (which freed all GC objects) but
  // before upvaluePool_.Clear(). The Slot destructor calls GcUnref on the
  // CallableExt's upvalues; those upvalues must still be valid (in the pool).
  debugCallback_ = Slot();
  // Release exit handlers after ReleaseAll (function slots whose ~Slot releases
  // CallableExts and their upvalues; same timing as debugCallback_ above).
  exitHandlers_.clear();
  // Release upvalues after all GC objects are freed: closure upvalues are
  // referenced from both GC-object slots (released above) and upvalue
  // heapValues. Freeing upvalues first would leave GC-object slots referencing
  // already-deleted upvalues (use-after-free in ~CallableExt).
  upvaluePool_.Clear();
  // The dlopen handles are intentionally NOT released here (no
  // dlclose/FreeLibrary) - same rationale as in EmergencyReleaseAll: a
  // module's blocking-work-queue worker may still be blocked inside that
  // module's code, and unloading the DSO would make it return into unmapped
  // code. The handles are reclaimed by the OS at process exit.
  for (auto &[name, entry] : nativeModuleCache_) {
    delete entry.api;
  }
  nativeModuleCache_.clear();
  E().jitTraceCache_.ForEach([](const uint64_t &key, jit::Trace *&trace) { delete trace; });
  E().jitTraceCache_.Clear();
  for (auto *t : orphanedTraces_) {
    delete t;
  }
  orphanedTraces_.clear();
  delete E().jitRecorder_;
  E().jitRecorder_ = nullptr;
  currentVmForJit_ = nullptr;
  if (eventLoop_ != nullptr) {
    lang::FreeEventLoop(eventLoop_);
    eventLoop_ = nullptr;
  }
}

// Release the closure's reference on each upvalue and free the upvalue array.
// The upvalue's release() decrements its refcount; the GC's upvalue-reaping
// pass (GcCollector::Collect, after SweepPhase) frees upvalues whose refcount
// reaches 0. The array deletion is safe because the call mechanism retains
// the closure in the callee frame's `retainedCallable` field (see InstDoCall),
// preventing ~CallableExt from running while E().frame_->upvalues is in use.
CallableExt::~CallableExt() {
  if (upvalues != nullptr) {
    for (int i = 0; i < upvalueCount; ++i) {
      if (upvalues[i] != nullptr) {
        upvalues[i]->release();
      }
    }
    delete[] upvalues;
    upvalues = nullptr;
  }
}

}  // namespace vm
}  // namespace lang

namespace lang {
namespace vm {

// Ceiling for the gap-fill auto-extend in InstStoreSubscript: a store past
// the end grows the list with int 0 gaps, so a garbage index must hit a
// bounded IndexError instead of an unbounded allocation (16-byte slots at
// 1M elements = ~16MB worst case).
constexpr ssize_t kListMaxElements = 1000000;

thread_local VM *VM::currentVmForJit_ = nullptr;
thread_local VMExec *VM::t_exec = nullptr;

// Async preemption: the per-target-thread flag set by the SIGURG handler and
// consumed by RunCoroSlice's slice-cadence check. TLS access from a signal
// handler running on the same thread is async-signal-safe in practice
// (glibc/musl/macOS); the store is relaxed because the consuming thread is
// the storing thread.
namespace {
thread_local bool t_asyncPreempt = false;
}  // namespace

void VM::FlagThreadAsyncPreempt() { t_asyncPreempt = true; }

bool VM::ConsumeThreadAsyncPreempt() {
  if (!t_asyncPreempt) {
    return false;
  }
  t_asyncPreempt = false;
  return true;
}

// Hook slot defined in module_api.cc (LangModuleApi::SetWindowResizeHook).
// A module registers here to receive console window-resize records instead
// of losing them to the drain below. Declared at lang::vm scope (outside the
// anonymous namespace below) so it links against the external definition.
extern void (*gWindowResizeHook)(void *ctx);
extern void *gWindowResizeHookCtx;

namespace {
// Strip a leading UTF-8 BOM (EF BB BF) from a fully assembled stdin string.
// Parent processes that pipe input through a UTF-8-encoded StreamWriter
// (e.g. .NET's StandardInput, which emits a preamble) prepend the BOM; the
// language should treat input identically regardless of whether it carries
// one. Used by the synchronous line reader (which assembles the stream bytes
// before stripping) and by the POSIX event-loop callback (whose read returns
// the whole stream for regular-file and single-write pipe inputs). The
// WINDOWS event-loop callback must instead use VM::StripStdinBomCrossChunk:
// a byte-mode pipe ReadFile can complete with only part of the buffered data,
// delivering the 3-byte BOM split across two chunks that a single-string
// prefix test cannot reassemble.
inline void StripStdinBom(std::string &s) {
  if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF && static_cast<unsigned char>(s[1]) == 0xBB &&
      static_cast<unsigned char>(s[2]) == 0xBF) {
    s.erase(0, 3);
  }
}

#ifdef _WIN32
// Forward a consumed WINDOW_BUFFER_SIZE_EVENT console record to the
// registered hook. No hook registered (or no module bridges it): the event
// is dropped, matching the enable-gated semantics of every other signal.
static void NotifyConsoleWindowResized() {
  if (gWindowResizeHook != nullptr) {
    gWindowResizeHook(gWindowResizeHookCtx);
  }
}

// The VT escape sequence a given virtual key maps to in VT input mode (arrows,
// Home/End, Delete/Insert, Tab...), or null when the key carries no VT
// sequence. VT-convertible keys arrive as KEY_EVENT records with UnicodeChar==0
// but still produce character bytes through the conversion path, so they count
// as "character input" everywhere a character/no-character decision is made.
static const char *VtKeySequence(DWORD vk) {
  switch (vk) {
    case VK_UP:
      return "\x1b[A";
    case VK_DOWN:
      return "\x1b[B";
    case VK_RIGHT:
      return "\x1b[C";
    case VK_LEFT:
      return "\x1b[D";
    case VK_HOME:
      return "\x1b[H";
    case VK_END:
      return "\x1b[F";
    case VK_PRIOR:
      return "\x1b[5~";
    case VK_NEXT:
      return "\x1b[6~";
    case VK_DELETE:
      return "\x1b[3~";
    case VK_INSERT:
      return "\x1b[2~";
    case VK_TAB:
      // Shift+Tab carries no character and would otherwise be dropped; plain
      // Tab normally arrives as a '\t' character event instead. The shift state
      // is decided by the caller (DrainConsoleRecords), which only this
      // sequence's BackTab/plain-Tab split depends on.
      return "\t";
    default:
      return nullptr;
  }
}

// True when a pending console record would yield character bytes for the VT
// ReadFile path: a key-down with a character, or a VT-convertible special key.
// Non-producing records (key-up, focus, window, mouse) that merely keep the
// console signaled are drained so a later ReadFile cannot block behind them;
// the producing record, if any, is left in the queue for the ReadFile to pick
// up. Returns false when no producing record remains (ReadFile would block).
static bool HasCharInputOnConsole(HANDLE hConsole) {
  while (true) {
    DWORD numEvents = 0;
    if (!GetNumberOfConsoleInputEvents(hConsole, &numEvents) || numEvents == 0) {
      return false;
    }
    INPUT_RECORD rec;
    DWORD peeked = 0;
    if (!PeekConsoleInput(hConsole, &rec, 1, &peeked) || peeked != 1) {
      return false;
    }
    if (rec.EventType == KEY_EVENT && rec.Event.KeyEvent.bKeyDown) {
      const KEY_EVENT_RECORD &k = rec.Event.KeyEvent;
      if (k.uChar.UnicodeChar != 0 || VtKeySequence(k.wVirtualKeyCode) != nullptr) {
        return true;
      }
    }
    DWORD consumed = 0;
    if (!ReadConsoleInput(hConsole, &rec, 1, &consumed) || consumed != 1) {
      return false;
    }
    if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
      NotifyConsoleWindowResized();
    }
  }
}

// Consume pending console input records and push character-bearing key-downs.
// Non-character records (key-up, focus, mouse) are drained so the queue cannot
// stall behind them. read() is never used here: on a console it blocks whenever
// only non-character records are pending.
static void DrainConsoleRecords(VM *vm, HANDLE hConsole) {
  while (true) {
    DWORD numEvents = 0;
    if (!GetNumberOfConsoleInputEvents(hConsole, &numEvents) || numEvents == 0) {
      break;
    }
    INPUT_RECORD rec;
    DWORD numRead = 0;
    if (!ReadConsoleInput(hConsole, &rec, 1, &numRead) || numRead != 1) {
      break;
    }
    if (rec.EventType == WINDOW_BUFFER_SIZE_EVENT) {
      LOG_D << "DrainConsoleRecords: resize record consumed, hook=" << (gWindowResizeHook != nullptr);
      NotifyConsoleWindowResized();
      continue;
    }
    if (rec.EventType != KEY_EVENT || !rec.Event.KeyEvent.bKeyDown) {
      continue;
    }
    // In VT input mode, special keys (arrows, Home/End...) arrive as key
    // events with no character; translate them to the same escape sequences a
    // real terminal emits so the language's _ReadKey handles them uniformly.
    if (rec.Event.KeyEvent.uChar.UnicodeChar == 0) {
      const char *seq = VtKeySequence(rec.Event.KeyEvent.wVirtualKeyCode);
      if (seq != nullptr) {
        if (rec.Event.KeyEvent.wVirtualKeyCode == VK_TAB && (rec.Event.KeyEvent.dwControlKeyState & SHIFT_PRESSED)) {
          seq = "\x1b[Z";
        }
        vm->PushInputQueue(std::string(seq));
      }
      continue;
    }
    wchar_t wbuf[2] = {rec.Event.KeyEvent.uChar.UnicodeChar, 0};
    int nw = 1;
    // Combine a surrogate pair (e.g. emoji) spanning two key records
    if (wbuf[0] >= 0xD800 && wbuf[0] <= 0xDBFF) {
      INPUT_RECORD nextRec;
      DWORD nextNum = 0;
      if (PeekConsoleInput(hConsole, &nextRec, 1, &nextNum) && nextNum >= 1 && nextRec.EventType == KEY_EVENT &&
          nextRec.Event.KeyEvent.bKeyDown && nextRec.Event.KeyEvent.uChar.UnicodeChar >= 0xDC00 &&
          nextRec.Event.KeyEvent.uChar.UnicodeChar <= 0xDFFF) {
        DWORD nextRead = 0;
        if (ReadConsoleInput(hConsole, &nextRec, 1, &nextRead) && nextRead == 1) {
          wbuf[1] = nextRec.Event.KeyEvent.uChar.UnicodeChar;
          nw = 2;
        }
      }
    }
    char mb[8];
    int len = WideCharToMultiByte(CP_UTF8, 0, wbuf, nw, mb, sizeof(mb), nullptr, nullptr);
    if (len > 0) {
      vm->PushInputQueue(std::string(mb, static_cast<size_t>(len)));
    }
  }
}
#endif  // _WIN32
}  // namespace

#ifdef _WIN32
// VM context for the event-loop resize sweep below: set when the VM creates
// its event loop. The sweep uses it to run the same full console drain the
// stdin watcher uses, so producing key-down records are relocated into the VM
// input queue instead of staying at the console buffer head - where any
// record queued behind them (a WINDOW_BUFFER_SIZE_EVENT in particular) would
// never be reached while no stdin reader drains the buffer. Null when no VM
// owns the loop (unit-test bridges): the sweep then does nothing.
static VM *gResizeSweepVm = nullptr;

// Event-loop-side console sweep for the window-resize hook (armed into
// RunEventLoop by ApiSetWindowResizeHook when a module registered a hook).
// Runs even when no coroutine watches stdin - otherwise a
// WINDOW_BUFFER_SIZE_EVENT would sit in the console input buffer forever
// while coroutines park on signal waits. One-time setup first: the input
// source must exist and ask for resize records (ENABLE_WINDOW_INPUT is off
// by default, so without this the console never generates them at all). The
// sweep itself is the standard console drain: it fires the hook for each
// resize record, discards records the standard drains discard anyway (key-up,
// focus, menu, mouse), and relocates producing key-downs into the VM input
// queue - so a keystroke typed while nothing reads stdin still reaches the
// next stdin reader and can no longer block the resize record queued behind
// it at the buffer head.
void PollWindowResizeHook() {
  static bool consolePrepared = false;
  if (!consolePrepared) {
    consolePrepared = true;
    HANDLE h = static_cast<HANDLE>(GetConsoleInputSource());
    LOG_D << "PollWindowResizeHook: one-time setup, h=" << (h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD mode = 0;
      if (GetConsoleMode(h, &mode)) {
        SetConsoleMode(h, mode | ENABLE_WINDOW_INPUT);
      }
    }
  }
  if (gWindowResizeHook == nullptr || gResizeSweepVm == nullptr) {
    return;
  }
  HANDLE hConIn = static_cast<HANDLE>(GetConsoleInputSource());
  if (hConIn == INVALID_HANDLE_VALUE) {
    return;
  }
  LOG_D << "PollWindowResizeHook: sweeping conin";
  DrainConsoleRecords(gResizeSweepVm, hConIn);
  LOG_D << "PollWindowResizeHook: sweep done";
}
#endif  // _WIN32

// Cross-chunk stream-head UTF-8 BOM strip (see the declaration in vm.h and
// vm/stdin_bom.h for the state machine). Windows event-loop path only.
#ifdef _WIN32
void VM::StripStdinBomCrossChunk(std::string &chunk) { stdinBomState_.Strip(chunk); }
#endif  // _WIN32

// One-byte pushback for the synchronous stdin line reader (see
// VM::SyncReadLineKeepTerminator): after a line terminator, the byte that
// follows must stay unread when it is not the CR/LF pair partner -- it is
// the first byte of the NEXT line. The fd-0 byte consumers consult this
// slot before reading: ReadByte and the POSIX StdinReadyCallback drain it
// explicitly; on Windows the synchronous reader (SyncReadByte below) is
// the only fd-0 consumer in its context -- embedder-driven, where no
// coroutine ever parks on stdin, so no watcher can race it.
// (The slot itself lives in terminal.cc; access goes through
// Take/SetStdinSyncPushback.)

// Stdin ready callback for lang::EventLoop - reads available data and wakes all blocked coroutines
// On EOF, pushes empty string to signal EOF so coroutines can detect it. The
// sentinel is re-pushed on every firing (a closed pipe / exhausted file keeps
// firing), so coroutines that read again after EOF keep getting "" instead of
// hanging - matching the POSIX path.
static void StdinReadyCallback(void *vmCtx, int fd, uint32_t events) {
  auto *vm = static_cast<VM *>(vmCtx);
#ifdef _WIN32
  (void)fd;
  // When the poll reports only pending console records (kEventWrite), skip
  // the pipe peek entirely: a pipe query right after a console API ran blocks
  // while the pseudo-console parser is mid-conversion. The records are drained
  // below; pipe bytes (if any arrive meanwhile) are picked up by the next poll
  // - whose own peek runs first and stays safe.
  const bool recordsOnly = (events & lang::kEventWrite) != 0;
  // Use the actual fd-0 handle: with stdin redirected (`< file`), GetStdHandle
  // still returns the console while the fd is the file/pipe.
  HANDLE hStdin = (HANDLE)_get_osfhandle(STDIN_FILENO);
  DWORD consoleMode = 0;
  if (hStdin != INVALID_HANDLE_VALUE && GetConsoleMode(hStdin, &consoleMode)) {
    // Real console. Two kinds:
    if ((consoleMode & ENABLE_VIRTUAL_TERMINAL_INPUT) != 0) {
      // VT input mode: raw UTF-8 bytes and VT sequences arrive on the input
      // pipe unparsed, so ReadFile gives clean bytes - draining console
      // records instead re-decodes each byte through the legacy console
      // codepage (e.g. cp1252) via ReadConsoleInputW, producing mojibake for
      // CJK input. Read single-shot: a second ReadFile would block waiting for
      // more data (the poll's WaitForSingleObject token was already consumed),
      // so never loop here. When not signalled (a spurious firing) read
      // nothing - never fall back to the record drain, which would mix the two
      // paths.
      const bool signaled = (WaitForSingleObject(hStdin, 0) == WAIT_OBJECT_0);
      // Only read character bytes when a pending record actually yields them.
      // WaitForSingleObject on a console handle signals on ANY pending record
      // (key-up, focus, window, mouse...), while ReadFile in VT mode returns
      // only character bytes; reading on a signal-only record would block the
      // scheduler. HasCharInputOnConsole drains the non-producing records so
      // ReadFile here sees only real character input.
      if (signaled && HasCharInputOnConsole(hStdin)) {
        char buf[256];
        DWORD n = 0;
        if (ReadFile(hStdin, buf, sizeof(buf), &n, nullptr) && n > 0) {
          std::string chunk(buf, static_cast<size_t>(n));
          vm->StripStdinBomCrossChunk(chunk);
          if (!chunk.empty()) {
            vm->PushInputQueue(std::move(chunk));
          }
        }
      } else {
        LOG_D << "StdinReadyCallback: VT skip read (signal=" << (int)signaled << ", no character record)";
      }
    } else {
      // Drain input records (never read(); read() blocks whenever only
      // non-character records are pending)
      DrainConsoleRecords(vm, hStdin);
    }
  } else {
    // Piped stdin - either an ordinary redirect or a pseudo-console (ConPTY)
    // input pipe.
    //
    // IMPORTANT ordering under a pseudo-console: ReadFile on the input pipe
    // BLOCKS while the parser is mid-conversion (an Enter/CR batch in
    // particular leaves it waiting for the next input byte). PeekNamedPipe
    // with a zero buffer never blocks (it only queries the available count),
    // so it is used first to detect the pipe and available bytes. Before
    // calling ReadFile, CONIN$ is checked for pending console records: if
    // records exist, the parser is mid-conversion and ReadFile would block.
    // The records are drained first and the pipe read is skipped this
    // iteration. The next poll will see the parser idle and safely read the
    // pipe. The parser hands unrecognized VT sequences (\e[B etc.) through
    // the pipe immediately, while characters are converted into console
    // records with a delay; draining records before reading pipe bytes
    // preserves input order ("hi" records before the Enter byte that submits
    // them).
    bool stdinIsPipe = false;
    std::string pipeChunk;
    bool coninDrained = false;
    if (hStdin != INVALID_HANDLE_VALUE && !recordsOnly) {
      DWORD avail = 0;
      if (PeekNamedPipe(hStdin, nullptr, 0, nullptr, &avail, nullptr)) {
        stdinIsPipe = true;
        if (avail > 0) {
          // Check CONIN$ for pending records before reading the pipe. If the
          // ConPTY parser has pending records, it is mid-conversion and a
          // ReadFile on the input pipe would block. Drain the records first
          // and skip the pipe read - the next poll will safely read the pipe.
          HANDLE hConIn = static_cast<HANDLE>(GetConsoleInputSource());
          DWORD conMode = 0;
          if (hConIn != INVALID_HANDLE_VALUE && GetConsoleMode(hConIn, &conMode) && hConIn != hStdin) {
            DWORD pending = 0;
            if (GetNumberOfConsoleInputEvents(hConIn, &pending) && pending > 0) {
              DrainConsoleRecords(vm, hConIn);
              coninDrained = true;
            }
          }
          if (!coninDrained) {
            LOG_D << "PollStdinOnce: reading input pipe avail-bytes";
            char buf[256];
            DWORD n = 0;
            if (ReadFile(hStdin, buf, sizeof(buf), &n, nullptr) && n > 0) {
              pipeChunk.assign(buf, static_cast<size_t>(n));
            }
          }
        }
        // Never infer EOF from WaitForSingleObject: on a pseudo-console input
        // pipe the wait is signalled spuriously whenever the conpty's internal
        // queue is drained, which would end the REPL prematurely. Only a failed
        // PeekNamedPipe (ERROR_BROKEN_PIPE) means the pipe is really closed.
      } else if (GetLastError() == ERROR_BROKEN_PIPE) {
        // Pipe closed. Bytes written just before the close may still be in
        // the pipe buffer -- drain them FIRST (a write+close race losing
        // them would starve a reader that parked before the data arrived),
        // then push the EOF sentinel and mark the stream closed.
        stdinIsPipe = true;
        char buf[256];
        DWORD n = 0;
        while (ReadFile(hStdin, buf, sizeof(buf), &n, nullptr) && n > 0) {
          std::string chunk(buf, static_cast<size_t>(n));
          vm->StripStdinBomCrossChunk(chunk);
          if (!chunk.empty()) {
            vm->PushInputQueue(std::move(chunk));
          }
        }
        // A prefix still held at EOF is real data (the stream cannot
        // continue to decide the BOM) - emit it before the EOF sentinel.
        std::string pending;
        if (vm->FlushStdinBomPending(pending)) {
          vm->PushInputQueue(std::move(pending));
        }
        vm->PushInputQueue("");
        vm->MarkInputClosed();
      } else {
        // Non-pipe handle (regular file redirection, etc.): read directly -
        // such handles never block and report EOF via ok&&n==0
        char buf[256];
        DWORD n = 0;
        BOOL ok = ReadFile(hStdin, buf, sizeof(buf), &n, nullptr);
        if (ok && n > 0) {
          std::string chunk(buf, static_cast<size_t>(n));
          vm->StripStdinBomCrossChunk(chunk);
          if (!chunk.empty()) {
            vm->PushInputQueue(std::move(chunk));
          }
        } else {
          // EOF (n == 0) or read failure: sentinel + close marker so the
          // readers' kEof/void mapping engages. A prefix still held at EOF
          // is real data - emit it before the sentinel.
          std::string pending;
          if (vm->FlushStdinBomPending(pending)) {
            vm->PushInputQueue(std::move(pending));
          }
          vm->PushInputQueue("");
          vm->MarkInputClosed();
        }
      }
    } else if (hStdin != INVALID_HANDLE_VALUE && recordsOnly) {
      // Records-only firing: do NOT touch the pipe (a pipe query right after a
      // console API ran blocks while the parser is mid-conversion). Establish
      // the pipe test via GetConsoleMode - which never blocks.
      DWORD cm = 0;
      if (!GetConsoleMode(hStdin, &cm)) {
        stdinIsPipe = true;
      }
    }
    // Drain CONIN$ records when stdin is a pipe (ConPTY) and we haven't
    // already drained above. This covers the recordsOnly case and any
    // records that arrived between the pipe read and now. Draining only
    // when stdinIsPipe avoids leaking the user's keystrokes into the
    // program's input with a plain redirect (`prog < file`).
    if (stdinIsPipe && !coninDrained && hStdin != INVALID_HANDLE_VALUE) {
      HANDLE hConIn = static_cast<HANDLE>(GetConsoleInputSource());
      DWORD conMode = 0;
      if (hConIn != INVALID_HANDLE_VALUE && GetConsoleMode(hConIn, &conMode) && hConIn != hStdin) {
        DWORD pending = 0;
        if (GetNumberOfConsoleInputEvents(hConIn, &pending) && pending > 0) {
          DrainConsoleRecords(vm, hConIn);
        }
      }
    }
    // Strip a leading UTF-8 BOM before deciding whether to push. A parent that
    // pipes input through a UTF-8 StreamWriter (e.g. .NET's StandardInput,
    // which emits a BOM preamble) may write only the 3-byte BOM before closing
    // the pipe; treating that stripped-to-empty chunk as input would push a
    // false "" EOF sentinel and wake feedInput-driven coroutines with void
    // before the feeder runs. Only push when real bytes remain.
    vm->StripStdinBomCrossChunk(pipeChunk);
    if (!pipeChunk.empty()) {
      vm->PushInputQueue(std::move(pipeChunk));
    }
  }
  // Wake all coroutines blocked on stdin - they'll re-check inputQueue_ on resume
  for (auto *hf : vm->TakeStdinBlockedCoros()) {
    vm->CoroUnblock(hf, nullptr);
  }
  lang::StopEventLoop(vm->GetEventLoop());
  return;
#endif
  // A pending synchronous-reader pushback byte belongs to the stream: drain
  // it into the queue before any direct fd read so it cannot be overtaken.
  int pushedBack = TakeStdinSyncPushback();
  if (pushedBack >= 0) {
    vm->PushInputQueue(std::string(1, static_cast<char>(pushedBack)));
  }
  char buf[256];
  int n = ::read(fd, buf, sizeof(buf));
  LOG_D << "StdinReadyCallback: read n=" << n << " inputClosed=" << vm->IsInputClosed()
        << " parkedWaiters=" << vm->CopyStdinBlockedCoros().size();
  if (n > 0) {
    std::string chunk(buf, static_cast<size_t>(n));
    // POSIX keeps the per-chunk strip: a regular-file redirect (`< file`,
    // tests/run.sh) and a single small pipe write return the whole stream in
    // one read(), so a complete BOM is always in the chunk. Only Windows
    // byte-mode pipes can deliver the BOM split across two reads (see
    // StripStdinBomCrossChunk), so that path uses the cross-chunk variant.
    StripStdinBom(chunk);
    vm->PushInputQueue(std::move(chunk));
  } else if (n == 0) {
    // EOF - push the empty sentinel so coroutines know stdin is closed, and
    // mark the close: the readers' kEof/void mapping keys off inputClosed_.
    if (vm->IsInputClosed()) {
      // Repeat EOF (e.g. stdin=/dev/null reports readable forever): the
      // sentinel is already queued and no further data can arrive. Detach
      // the watcher and return WITHOUT stopping the loop - stopping here
      // made RunEventLoop exit/re-enter on every firing, spamming the
      // scheduler and dropping one-shot timer deliveries (coroutine hangs).
      LOG_D << "StdinReadyCallback: repeat-EOF while closed, DETACH stdin watcher";
      vm->DetachStdinWatcher();
      return;
    }
    LOG_D << "StdinReadyCallback: EOF sentinel pushed, marking input closed";
    vm->PushInputQueue("");
    vm->MarkInputClosed();
  }
  // Wake all coroutines blocked on stdin - they'll re-check inputQueue_ on resume
  {
    auto waiters = vm->TakeStdinBlockedCoros();
    LOG_D << "StdinReadyCallback: waking " << waiters.size() << " parked stdin reader(s)";
    for (auto *hf : waiters) {
      vm->CoroUnblock(hf, nullptr);
    }
  }
  lang::StopEventLoop(vm->GetEventLoop());
}

// Stdout writable callback for lang::EventLoop - drives every coroutine
// parked on a full stdout buffer (cooperative stdout, see
// VM::WriteStdoutCooperative). The VM thread is here OUTSIDE any coroutine
// bytecode, so the parked write can drain synchronously right in the
// callback: no coroutine needs to run for the buffer to make progress. A
// writer whose remainder is fully written is unblocked (its instruction
// re-executes, sees the completed state, and releases ownership); one that
// hits EAGAIN again stays parked with its context untouched. Mirrors
// StdinReadyCallback: stop the loop so the blocking pump returns to the
// scheduler.
static void StdoutWritableCallback(void *vmCtx, int fd, uint32_t events) {
  auto *vm = static_cast<VM *>(vmCtx);
  std::vector<HeapFrame *> drained;
  vm->CompleteParkedStdoutWrites(&drained);
  for (auto *hf : drained) {
    void *ctx = hf->coroNativeContext;
    if (hf->coroNativeContextWrapped && ctx != nullptr) {
      // Unwrap like CoroUnblock does: the entry is deleted there and the
      // raw StdoutWriteState moves back to the coroutine.
      ctx = static_cast<CoroNativeContextEntry *>(ctx)->ctx;
    }
    vm->CoroUnblock(hf, ctx);
  }
  if (vm->StdoutWatchDismissIfIdle()) {
    // No parked writers remain: the watch (and the stdoutWatching_ flag) were
    // dropped under the park-decision lock. fd 1 is always writable on a
    // terminal, so a persistent watch would re-fire this callback on every
    // poll pass and keep the blocking pump from resting.
    if (!drained.empty()) {
      lang::StopEventLoop(vm->GetEventLoop());
    }
    return;
  }
  if (!drained.empty()) {
    // Completed writers were unblocked: hand control back to the scheduler.
    // A partial drain (EAGAIN mid-drain) keeps looping instead - the
    // level-triggered watch re-fires as the reader frees buffer space.
    lang::StopEventLoop(vm->GetEventLoop());
  }
}

namespace {
inline bool EnableDummyRun() {
  static const char dummyRunEnvName[] = "AL_GRAPH_DUMMY_RUN";
  static const char *dummyRunCStr = std::getenv(dummyRunEnvName);
  static const bool dummyRunGraph = (dummyRunCStr != nullptr) && (std::string_view(dummyRunCStr) == "on");
  return dummyRunGraph;
}
}  // namespace

// Branch-hint macro (used by the hot attribute-access instructions). The
// raw-mode terminal block that used to live here moved to terminal.cc.
#ifdef _WIN32
#define ALANG_LIKELY(x) (x)
#else
#define ALANG_LIKELY(x) __builtin_expect(!!(x), 0)
#endif

// ---- Slot lifecycle slow paths - now defined inline in vm.h ----
// (SlotDestroySlow / SlotCopySlow / SlotAssignSlow / SlotMoveAssignSlow
// are inlined in vm.h to remove the out-of-line call overhead for hot
// paths like vector<Slot>::emplace_back which perf showed at ~5%.)

// ─────────────────────────────────────────────────────────────────────

void AppendSlotStrRecursive(const Slot &slot, std::string &result, int depth) {
  if (depth >= 10) {
    result += "<...>";
    return;
  }
  switch (slot.Type()) {
    case SlotBool: {
      result += (slot.GetBool() ? "true" : "false");
      break;
    }
    case SlotInt: {
      result += std::to_string(slot.GetInt());
      break;
    }
    case SlotFloat: {
      std::stringstream ss;
      ss << std::setprecision(std::numeric_limits<double>::max_digits10) << slot.GetFloat();
      result += ss.str();
      break;
    }
    case SlotString: {
      result += slot.GetString()->c_str();
      break;
    }
    case SlotBytes: {
      GcBytes *gb = slot.GetBytes();
      if (gb != nullptr) {
        result.append(gb->data.data(), gb->data.size());
      }
      break;
    }
    case SlotTypeType: {
      result += slot.GetString()->c_str();
      break;
    }
    case SlotVoid: {
      result += "void";
      break;
    }
    case SlotObject: {
      Object *obj = static_cast<Object *>(slot.GetPtr());
      if (obj == nullptr) {
        result += "null";
        break;
      }
      if (obj->listData != nullptr) {
        result += "[";
        if (obj->listData->intMode) {
          const auto &ints = obj->listData->intElements;
          for (size_t i = 0; i < ints.size(); ++i) {
            if (i > 0) {
              result += ", ";
            }
            result += std::to_string(ints[i]);
          }
        } else {
          const auto &elems = obj->listData->elements;
          for (size_t i = 0; i < elems.size(); ++i) {
            if (i > 0) {
              result += ", ";
            }
            AppendSlotStrRecursive(elems[i], result, depth + 1);
          }
        }
        result += "]";
      } else if (obj->dictData != nullptr) {
        result += "{";
        size_t i = 0;
        obj->dictData->entries.ForEach([&](const Slot &key, Slot &val) {
          if (i > 0) {
            result += ", ";
          }
          AppendSlotStrRecursive(key, result, depth + 1);
          result += ": ";
          AppendSlotStrRecursive(val, result, depth + 1);
          ++i;
        });
        result += "}";
      } else if (obj->setData != nullptr) {
        result += "{";
        const auto &members = obj->setData->members;
        size_t i = 0;
        for (const Slot &m : members) {
          if (i > 0) {
            result += ", ";
          }
          AppendSlotStrRecursive(m, result, depth + 1);
          ++i;
        }
        result += "}";
      } else {
        result += "<object:" + obj->className + ">";
      }
      break;
    }
    case SlotFunction: {
      result += "function";
      break;
    }
    case SlotGraph: {
      result += "graph";
      break;
    }
    case SlotClass: {
      result += "class";
      break;
    }
    case SlotModule: {
      result += "module";
      break;
    }
    case SlotPtr: {
      char buf[32];
      snprintf(buf, sizeof(buf), "<ptr:%p>", slot.GetPtr());
      result += buf;
      break;
    }
    case SlotIntrinsic: {
      result += "intrinsic";
      break;
    }
    case SlotTensor: {
      result += "tensor";
      break;
    }
    case SlotOps: {
      result += "ops:";
      result += ops::ToStr(slot.GetOp());
      break;
    }
    case SlotException: {
      auto *ex = static_cast<ExceptionInfo *>(slot.GetPtr());
      if (ex != nullptr) {
        result += ex->filename;
        result += ':';
        result += std::to_string(ex->lineno);
        result += ':';
        result += std::to_string(ex->colStart);
        result += ':';
        result += ' ';
        // Spec sec.18.1.6 row 2: Error-subclass instances include the class name
        // (see ExceptionStrIncludesClassName in vm.h).
        if (ExceptionStrIncludesClassName(ex)) {
          result += ex->className;
          result += ": ";
        }
        result += ex->message;
      } else {
        result += "<null exception>";
      }
      break;
    }
    case SlotIterator: {
      result += "<iterator>";
      break;
    }
    case SlotInvalid: {
      result += "<invalid>";
      break;
    }
    default:
      result += "<unknown>";
  }
}

void VM::RunClassInit() {
  const Code &classCode = codes_[E().frame_->code];
  const auto &insts = classCode.insts;

  LOG_D << "RunClassInit: " << classCode.name << " has " << insts.size() << " instructions";

  while (E().frame_->pc < insts.size()) {
    const InstCall &inst = insts[E().frame_->pc];
    LOG_D << "pc: " << E().frame_->pc << ", inst: " << GetInstStr(inst.inst) << ", offset: " << inst.offset;

    E().frame_->pc++;

    // Execute instruction using switch dispatch
    switch (inst.inst) {
#define INSTRUCTION(I)    \
  case Inst_##I:          \
    Inst##I(inst.offset); \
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
  }

  LOG_D << "RunClassInit completed for " << classCode.name;
}

// Build a snapshot of a class's init vars after the init bytecode has run once.
// Subsequent instantiations skip re-running the bytecode and copy this snapshot
// instead. The snapshot holds borrowed refs: closures are kept alive by their
// cachedPlainMethodClosure refcount (>=1 for the VM's lifetime), and value slots
// (ints/bools/floats) are value types.
//
// Copies into vars use direct data_ assignment (NOT Slot::operator=): the slow
// path leaves vars slots as borrowed refs to cache-owned closures (refcount is
// owned by cachedPlainMethodClosure, not the vars slot), so re-retaining on
// copy would leak +1 per instance. The vars slot is subsequently move-assigned
// into flatAttrs and RawClear'd on GC, so no refcount churn is wanted.
bool VM::TryUseCachedClassInitVars(const Code &classCode) {
  Code &classCodeMut = const_cast<Code &>(classCode);
  auto *cached = static_cast<std::vector<Slot> *>(classCodeMut.cachedClassInitVars);
  if (cached == nullptr) {
    return false;
  }
  if (cached->size() > E().frame_->vars.size()) {
    return false;
  }
  for (size_t i = 0; i < cached->size(); ++i) {
    E().frame_->vars[i] = (*cached)[i];
  }
  return true;
}

// Validate and store the class init vars snapshot. Returns true if the snapshot
// was built (subsequent instantiations can use the fast path). Only snapshots
// when every method slot references its cachedPlainMethodClosure (free-var-free);
// otherwise the class init stays on the slow path forever.
bool VM::BuildClassInitVarsCache(const Code &classCode) {
  Code &classCodeMut = const_cast<Code &>(classCode);
  if (classCodeMut.cachedClassInitVars != nullptr) {
    return true;
  }
  const auto &vars = E().frame_->vars;
  for (const Slot &s : vars) {
    if (s.Type() != SlotFunction && s.Type() != SlotClass && s.Type() != SlotGraph) {
      continue;
    }
    CallableExt *callable = s.GetCallable();
    if (callable == nullptr) {
      continue;
    }
    if (callable->codeIndex < 0 || static_cast<size_t>(callable->codeIndex) >= codes_.size()) {
      return false;
    }
    Code &methodCode = codes_[static_cast<size_t>(callable->codeIndex)];
    if (static_cast<CallableExt *>(methodCode.cachedPlainMethodClosure) != callable) {
      // Method has free variables (fresh closure per instance) -- unsafe to cache.
      return false;
    }
  }
  auto *snapshot = new std::vector<Slot>(vars);
  classCodeMut.cachedClassInitVars = snapshot;
  return true;
}

Slot VM::ConvertConstType(ConstType type, const std::string &value) {
  Slot slot;
  switch (type) {
    case ConstType_void: {
      slot = Slot::Void();
      return slot;
    }
    case ConstType_bool: {
      slot = Slot::Bool(value == "true" ? true : false);
      return slot;
    }
    case ConstType_int: {
      slot = Slot::Int(ParseInt64Literal(value));
      return slot;
    }
    case ConstType_float: {
      slot = Slot::Float(std::stof(value));
      return slot;
    }
    case ConstType_str: {
      GcString *gs = stringPool_.Intern(value);
      slot = Slot::String(gs);
      return slot;
    }
    case ConstType_fstr: {
      // F-string constants are handled by fstr intrinsic, not as regular constants
      GcString *gs = stringPool_.Intern(value);
      slot = Slot::String(gs);
      return slot;
    }
    case ConstType_bytes: {
      auto *gb = GcNew<GcBytes>(value);
      slot = Slot::Bytes(gb);
      return slot;
    }
    case ConstType_list:
    case ConstType_set:
    case ConstType_dict: {
      // These types are not used as constants, they are created via intrinsics
      throw TypeError("unexpected constant type " + std::to_string(type), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
      slot = Slot();
      return slot;
    }
    case ConstType_tensor: {
      slot = Slot::Tensor(nullptr);  // TODO(xmoqian): convert string value to tensor value later.
      return slot;
    }
    default:
      throw TypeError("unexpected constant type " + std::to_string(type), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
      slot = Slot();
      return slot;
  }
}

Slot VM::ConvertConstType(const Constant &cons) {
  Slot slot;
  switch (cons.type) {
    case ConstType_void:
      slot = Slot::Void();
      break;
    case ConstType_bool:
      slot = Slot::Bool(cons.value.bool_);
      break;
    case ConstType_int:
      slot = Slot::Int(cons.value.int_);
      break;
    case ConstType_float:
      slot = Slot::Float(cons.value.float_);
      break;
    case ConstType_str:
    case ConstType_fstr:
      // Length-aware: embedded NULs (\x00 escapes) must survive interning
      // ConstantString falls back to strlen for strLen==0
      // constants (identifier names -- no NUL possible, exact either way).
      slot = Slot::InternedString(stringPool_.Intern(ConstantString(cons)));
      return slot;
    case ConstType_bytes: {
      const char *raw = cons.value.str != nullptr ? cons.value.str : "";
      auto *gb = GcNew<GcBytes>(raw, cons.strLen > 0 ? cons.strLen : std::strlen(raw));
      slot = Slot::Bytes(gb);
      return slot;
    }
    default:
      throw TypeError("unexpected constant type " + std::to_string(cons.type), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }
  return slot;
}

bool VM::HasArgDefault(const Constant &cons) {
  return cons.type == ConstType_int || cons.type == ConstType_float || cons.type == ConstType_bool ||
         ((cons.type == ConstType_str || cons.type == ConstType_fstr) && cons.value.str != nullptr);
}

bool VM::CallCode(size_t codeIndex, size_t argsSize, Object *moduleObject, Upvalue **upvalues) {
  const auto &callCode = codes()[codeIndex];
  if (StartGraph(callCode)) {
    return false;
  }

  // Generator function call: do not run the body - build the suspended
  // generator frame and push the generator object as the call result.
  if (callCode.isGenerator) {
    auto &stack = CurrentStack();
    std::vector<Slot> callArgs(argsSize);
    for (size_t i = 0; i < argsSize; ++i) {
      callArgs[i] = *(stack.rbegin() + static_cast<ptrdiff_t>(argsSize - 1 - i));
    }
    stack.Resize(stack.Size() - argsSize - 1);  // pop args + func slot
    Slot genSlot = MakeGeneratorFromCall(codeIndex, moduleObject, upvalues, nullptr, std::move(callArgs));
    stack.EmplaceBack(std::move(genSlot));
    return false;
  }

  auto &callerStack = CurrentStack();
  E().frame_ = PushFrame(codeIndex);
  E().frame_->moduleObject = moduleObject;
  E().frame_->upvalues = upvalues;
  // Trace hook: "call" event for function call via CallCode
  if (traceActive_) {
    E().lastTraceLineno_ = 0;  // Reset so first line in callee triggers "line" event
    CallTraceHook("call", Slot::String(InternString(callCode.name.c_str())));
  }
  auto paramsSize = callCode.argNames.size();
  if (argsSize > paramsSize) {
    std::stringstream ss;
    ss << (callCode.type == CodeGraph ? "graph" : "function");
    ss << " arguments size(" << argsSize << ") should not exceed parameters size(" << paramsSize << ").";
    throw TypeError(ss.str(), GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (argsSize > 0) {  // Has arguments.
    // Move all arguments from caller stack into callee names map.
    auto argStartIndex = callerStack.Size() - argsSize;
    for (size_t i = 0; i < argsSize; ++i) {
      const auto &arg = callerStack[argStartIndex + i];

      // If call a graph.
      AddGraphParameter(callCode, arg);

      LOG_D << "vars offset: " << i << ", name: " << code().symbols[i] << ", arg: " << ToString(arg)
            << ", the same as StoreLocal.";
      E().frame_->vars[i] = std::move(arg);  // The argument name must be at the front.
    }
    callerStack.Resize(argStartIndex);
  }

  // Append default parameters for omitted arguments.
  for (size_t i = argsSize; i < paramsSize; ++i) {
    const auto &defaultValue = callCode.argDefaults[i];
    // Check if default value exists - for pre-converted, check union value based on type
    if (!HasArgDefault(defaultValue)) {
      throw TypeError("missing required argument '" + callCode.argNames[i] + "' for " + callCode.name + ".",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    E().frame_->vars[i] = ConvertConstType(defaultValue);
    LOG_D << "default arg offset: " << i << ", name: " << callCode.symbols[i]
          << ", arg: " << ToString(E().frame_->vars[i]);
  }

  E().AnchorIP();
  return true;
}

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

namespace {
__attribute__((unused)) COMPARE_OP(==) __attribute__((unused)) COMPARE_OP(!=) __attribute__((unused))
COMPARE_OP(>)                            // NOLINT(whitespace/operators)
  __attribute__((unused)) COMPARE_OP(<)  // NOLINT(whitespace/operators)
  __attribute__((unused)) COMPARE_OP(>=) __attribute__((unused)) COMPARE_OP(<=)
}  // namespace

// Combined Compare + JumpFalse/JumpTrue superinstructions.
// Packed offset: (compareOp << 32) | jumpTarget
// Eliminates intermediate bool Slot push/pop and one dispatch cycle.
#define COMPARE_JUMP_INST(InstName, JumpCond)                                                                  \
  void VM::InstName(ssize_t offset) {                                                                          \
    ssize_t compareOp = offset >> 32;                                                                          \
    ssize_t jumpTarget = offset & 0xFFFFFFFFLL;                                                                \
    Slot rhs = std::move(CurrentStack().Back());                                                               \
    CurrentStack().PopBack();                                                                                  \
    Slot lhs = std::move(CurrentStack().Back());                                                               \
    CurrentStack().PopBack();                                                                                  \
    bool res;                                                                                                  \
    if (lhs.IsInt() && rhs.IsInt()) {                                                                          \
      const auto lhsVal = lhs.GetInt();                                                                        \
      const auto rhsVal = rhs.GetInt();                                                                        \
      switch (compareOp) {                                                                                     \
        case OpId_Equal: {                                                                                     \
          res = lhsVal == rhsVal;                                                                              \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_NotEqual: {                                                                                  \
          res = lhsVal != rhsVal;                                                                              \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_GreaterThan: {                                                                               \
          res = lhsVal > rhsVal;                                                                               \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_LessThan: {                                                                                  \
          res = lhsVal < rhsVal;                                                                               \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_GreaterEqual: {                                                                              \
          res = lhsVal >= rhsVal;                                                                              \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_LessEqual: {                                                                                 \
          res = lhsVal <= rhsVal;                                                                              \
          break;                                                                                               \
        }                                                                                                      \
        default: {                                                                                             \
          throw RuntimeError("unsupported compare op in " #InstName, GetCurrentFileName(), GetCurrentLineno(), \
                             GetCurrentColStart(), GetCurrentColLen());                                        \
        }                                                                                                      \
      }                                                                                                        \
    } else if (lhs.IsVoid() || rhs.IsVoid()) {                                                                 \
      switch (compareOp) {                                                                                     \
        case OpId_Equal: {                                                                                     \
          res = (lhs.IsVoid() && rhs.IsVoid());                                                                \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_NotEqual: {                                                                                  \
          res = !(lhs.IsVoid() && rhs.IsVoid());                                                               \
          break;                                                                                               \
        }                                                                                                      \
        default: {                                                                                             \
          res = false;                                                                                         \
          break;                                                                                               \
        }                                                                                                      \
      }                                                                                                        \
    } else {                                                                                                   \
      switch (compareOp) {                                                                                     \
        case OpId_Equal: {                                                                                     \
          res = lhs == rhs;                                                                                    \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_NotEqual: {                                                                                  \
          res = lhs != rhs;                                                                                    \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_GreaterThan: {                                                                               \
          res = lhs > rhs;                                                                                     \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_LessThan: {                                                                                  \
          res = lhs < rhs;                                                                                     \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_GreaterEqual: {                                                                              \
          res = lhs >= rhs;                                                                                    \
          break;                                                                                               \
        }                                                                                                      \
        case OpId_LessEqual: {                                                                                 \
          res = lhs <= rhs;                                                                                    \
          break;                                                                                               \
        }                                                                                                      \
        default: {                                                                                             \
          throw RuntimeError("unsupported compare op in " #InstName, GetCurrentFileName(), GetCurrentLineno(), \
                             GetCurrentColStart(), GetCurrentColLen());                                        \
        }                                                                                                      \
      }                                                                                                        \
    }                                                                                                          \
    if (JumpCond) {                                                                                            \
      E().frame_->pc = jumpTarget;                                                                             \
      E().AnchorIP();                                                                                          \
    }                                                                                                          \
    LOG_D << #InstName << ": op=" << compareOp << ", res=" << res << ", jumpTo=" << jumpTarget;                \
  }

__attribute__((unused)) static bool CompareSlots(const Slot &lhs, const Slot &rhs, ssize_t compareOp) {
  // Hot path: both operands are inline Int47 - exact single-tag test +
  // branch-free decode, no heap-box branch on the common int-int compare.
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    auto l = lhs.GetInlineInt(), r = rhs.GetInlineInt();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    auto l = lhs.GetInt(), r = rhs.GetInt();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsDouble() && rhs.IsDouble()) {
    auto l = lhs.GetFloat(), r = rhs.GetFloat();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsInt() && rhs.IsDouble()) {
    auto l = static_cast<double>(lhs.GetInt()), r = rhs.GetFloat();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsDouble() && rhs.IsInt()) {
    auto l = lhs.GetFloat(), r = static_cast<double>(rhs.GetInt());
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsBool() && rhs.IsBool()) {
    auto l = lhs.GetBool(), r = rhs.GetBool();
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      default:
        return false;
    }
  }
  if (lhs.IsString() && rhs.IsString()) {
    // NUL-safe: compare the full byte ranges. string_view over
    // c_str() truncated at the first NUL, making chr(0) == "" true.
    std::string_view l(lhs.GetString()->data.data(), lhs.GetString()->data.size());
    std::string_view r(rhs.GetString()->data.data(), rhs.GetString()->data.size());
    switch (compareOp) {
      case OpId_Equal:
        return l == r;
      case OpId_NotEqual:
        return l != r;
      case OpId_GreaterThan:
        return l > r;
      case OpId_LessThan:
        return l < r;
      case OpId_GreaterEqual:
        return l >= r;
      case OpId_LessEqual:
        return l <= r;
      default:
        return false;
    }
  }
  if (lhs.IsPtr() && rhs.IsPtr()) {
    switch (compareOp) {
      case OpId_Equal:
        return lhs.GetPtr() == rhs.GetPtr();
      case OpId_NotEqual:
        return lhs.GetPtr() != rhs.GetPtr();
      default:
        return false;
    }
  }
  // Fallback: use Slot comparison operators
  switch (compareOp) {
    case OpId_Equal:
      return lhs == rhs;
    case OpId_NotEqual:
      return lhs != rhs;
    default:
      return false;
  }
}

// Worker-context waitAny park state: the observer is registered in every
// unfinished target's resultWaiters and parked via MnParkForResult; the
// deadline timer force-wakes it (a null-context CoroUnblock would be
// rejected as a foreign wait - the same reasoning behind FinishCoro's
// direct result-waiter wake). The
// target list mirrors the registrations the park made: a teardown from
// FinishCoro or the cancel injection must remove them, because a surviving
// entry dangles once the observer's frame is freed (the completing target's
// wake would then touch reclaimed memory).
struct WaitAnyParkState {
  VM *vm;
  HeapFrame *hf;
  void *timer;
  bool timed{false};
  std::chrono::steady_clock::time_point deadline{};
  std::vector<HeapFrame *> targets;
  std::mutex mu;
  bool dead{false};
};

static void WaitAnyTimerCb(void *ctx, int, uint32_t) {
  auto *st = static_cast<WaitAnyParkState *>(ctx);
  VM *vm = nullptr;
  HeapFrame *hf = nullptr;
  {
    std::lock_guard<std::mutex> lock(st->mu);
    if (st->dead) {
      return;
    }
    vm = st->vm;
    hf = st->hf;
  }
  // CoroForceWake bypasses context matching (the park is a result wait with
  // no native context of its own): the re-dispatched waitAny/waitAll
  // recovers the deadline from the park state, re-scans its targets, and
  // throws TimeoutError when the deadline passed. Do NOT StopEventLoop (a
  // lingering stop flag halts timer dispatches for the whole VM - same
  // contract as the wg timer).
  if (vm != nullptr && hf != nullptr) {
    vm->CoroForceWake(hf);
  }
}


void VM::WaitAnyParkTeardown(HeapFrame *hf) {
  if (hf == nullptr || hf->waitAnyState == nullptr) {
    return;
  }
  auto *st = static_cast<WaitAnyParkState *>(hf->waitAnyState);
  hf->waitAnyState = nullptr;
  {
    std::lock_guard<std::mutex> lock(st->mu);
    st->dead = true;
  }
  if (st->timer != nullptr && eventLoop_ != nullptr) {
    LangEventLoopDelTimer(eventLoop_, st->timer);
  }
  // Remove every registration this park made: the frame is dying (DONE
  // bookkeeping or cancel injection), so a surviving waiter entry would
  // outlive the frame it points at. The single-worker runtime registers
  // without the scheduler lock (single-threaded heap) - deregister the
  // same way or the stale entry dangles there too.
  if (sched_ != nullptr) {
    std::lock_guard<std::mutex> lock(sched_->mu);
    for (auto *target : st->targets) {
      auto &w = target->resultWaiters;
      w.erase(std::remove(w.begin(), w.end(), hf), w.end());
    }
  } else {
    for (auto *target : st->targets) {
      auto &w = target->resultWaiters;
      w.erase(std::remove(w.begin(), w.end(), hf), w.end());
    }
  }
  delete st;
}


void VM::IntrinsicPanic(const Slot &value) {
  // The payload rides the exception's value slot; recover() returns it via
  // the routed ExceptionInfo payload.
  RuntimeError err("panic: " + ToString(value), GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                   GetCurrentColLen(), value);
  err.setPanic(true);
  throw err;
}

Slot VM::IntrinsicRecover() {
  // Consumes the in-flight panic (E().thrownValue_ carries it during unwinding)
  // and returns its payload; void when no panic is in flight. The finally
  // landing pad's bare re-throw observes the cleared E().thrownValue_ and
  // resumes normal flow (E().panicRecovered_ gate in InstThrow).
  if (E().thrownValue_.Type() == SlotException) {
    auto *info = E().thrownValue_.GetException();
    if (info != nullptr && info->panic) {
      E().panicRecovered_ = true;
      Slot payload = info->payload;
      E().thrownValue_ = Slot();
      return payload;
    }
  }
  return Slot::Void();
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
                               const std::vector<Slot> &callArgs) {
  // Generator function call: build the suspended generator frame (self, when
  // present, is callArgs[0] exactly like the inline path binds it) and return
  // the generator object without executing the body.
  if (codeIndex < codes_.size() && codes_[codeIndex].isGenerator) {
    std::vector<Slot> argsCopy = callArgs;
    return MakeGeneratorFromCall(codeIndex, moduleObject, upvalues, nullptr, std::move(argsCopy));
  }
  // Pool threads running ALang callbacks need their own exec before any
  // E() access below (see EnsureExecBound).
  EnsureExecBound();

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
      while (E().frameDepth_ > savedFrameDepth && !E().coroYieldRequested_) {
        E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
        E().AnchorIP();
        while (E().ip_ < E().ipEnd_ && !E().coroYieldRequested_) {
          ssize_t offset = E().ip_->offset;
          int instType = E().ip_->inst;
          ++E().ip_;
          E().frame_->pc = E().ip_ - E().frame_->instsBase;
          // SysMon dispatch tick (see RunCoroSlice's main loop): callbacks
          // dispatched through this nested loop are compute too - a frozen
          // tick must mean "parked in a native call", not "running a
          // comparator".
          E().dispatchTick.fetch_add(1, std::memory_order_relaxed);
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
            if (!E().coroDeadlineBlown_ && E().sliceDeadline_ != std::chrono::steady_clock::time_point{} &&
                std::chrono::steady_clock::now() >= E().sliceDeadline_) {
              E().coroDeadlineBlown_ = true;
            }
          }

          // Trace hook: "line" event in local execution loop
          if (traceActive_) {
            int curLineno = (E().ip_ - 1)->lineno;
            if (curLineno != E().lastTraceLineno_ && curLineno > 0) {
              E().lastTraceLineno_ = curLineno;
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
          if (E().frameDepth_ <= savedFrameDepth) {
            break;
          }

          // Re-anchor if frame changed (e.g., after PushFrame or PopFrame from nested calls)
          E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
          E().AnchorIP();
        }
      }
      break;  // function returned, or yielded to the scheduler
    } catch (Exception &ex) {
      // Fire "exception" trace event in local execution loop
      if (traceActive_) {
        CallTraceHook("exception", ex.value());
      }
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
        if (ex.isPanic() && !handler.isFinally) {
          continue;
        }
        while (E().frameDepth_ > handler.frameDepth) {
          PopFrame();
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
          info->filename = stringPool_.Intern(filename())->data.c_str();
          info->message = stringPool_.Intern(ex.what())->data.c_str();
          info->className = ex.className().empty() ? std::string("RuntimeError") : ex.className();
          info->lineno = ex.lineno();
          info->colStart = ex.colStart();
          info->colLen = ex.colLen();
          info->extAttrs = ex.extAttrs();
          info->panic = ex.isPanic();
          info->payload = ex.value();
          E().thrownValue_ = Slot::Exception(info);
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
          PopFrame();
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
  if (E().schedWorkerId >= 0 && !E().frameStack_.empty()) {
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

  // Refcount balance:
  //   - GcRef at line 3119  : held-during-run anchor (covers hf across the
  //                          nested RunCoroUntilDone loop, which GcUnref's DONE
  //                          coroutines it pops from readyQueue_ - including
  //                          potentially hf itself if a sibling frees it).
  //   - GcRef below         : readyQueue_ ownership slot.
  //   - RunCoroUntilDone cleanup : GcUnref's hf once it reaches CORO_DONE
  //                          (releases the readyQueue_ ref → refcount 1).
  //   - GcUnref after the call : releases the held-during-run anchor
  //                          (→ refcount 0, frees hf). The result Slot was
  //                          copied out of hf->result before the free.
  // Unlike InstCo, there is no Slot::Coro user handle to keep hf alive
  // after this function returns, so the held-during-run anchor MUST stay
  // pinned until RunCoroUntilDone returns - releasing it early (as a prior
  // commit did) makes the cleanup GcUnref free hf, then the trailing
  // GcUnref writes through freed slab memory and corrupts the freelist.
  GcRef(reinterpret_cast<GcHeader *>(hf));
  // Parallel runtime: the child goes to the scheduler queue (schedOwned) so
  // the calling worker's RunCoroUntilDone assist loop can pull and run it
  // locally; a readyQueue_ push would make it invisible to the assist loop
  // (readyQueue_ is main-thread territory) and the serving request would be
  // lost when the caller parks.
  if (mnParallel_) {
    hf->schedOwned = true;
    sched_->Enqueue(hf);
  } else if (E().schedWorkerId >= 0) {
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
void VM::RunExitHandlers() {
  // Release the parked-coroutine pins before the heap goes away so exit-time
  // teardown never double-frees a parked frame.
  PruneParkedNativeCoros();
  if (exitHandlers_.empty()) {
    return;
  }
  auto &codesRef = codes();
  // LIFO order: handlers exit in reverse registration order.
  for (auto it = exitHandlers_.rbegin(); it != exitHandlers_.rend(); ++it) {
    const Slot &handlerSlot = *it;
    if (handlerSlot.Type() != SlotFunction) {
      std::cerr << "exit handler is not a function, got: " << GetSlotTypeStr(handlerSlot) << std::endl;
      continue;
    }
    CallableExt *callable = handlerSlot.GetCallable();
    size_t codeIndex = callable->codeIndex;
    if (codeIndex >= codesRef.size() || codesRef[codeIndex].type != CodeFunction) {
      std::cerr << "exit handler has invalid code index" << std::endl;
      continue;
    }
    const auto &callCode = codesRef[codeIndex];
    Object *moduleObject = static_cast<Object *>(callable->module);
    try {
      HeapFrame *hf = GcNew<HeapFrame>();
      // Held-during-run anchor; balanced by the GcUnref after RunCoroUntilDone
      // (see RunFunctionToCompletion for the refcount analysis).
      GcRef(reinterpret_cast<GcHeader *>(hf));

      // Root frame: points to module code so GlobalVars()/GlobalSyms() resolve
      // correctly inside the handler, and holds the module's global variables.
      size_t moduleCodeIndex = 0;  // Default: top-level module code
      if (moduleObject != nullptr) {
        moduleCodeIndex = moduleObject->classCodeIndex;
      }
      if (moduleCodeIndex >= codesRef.size()) {
        GcUnref(reinterpret_cast<GcHeader *>(hf));
        std::cerr << "exit handler module code index out of range" << std::endl;
        continue;
      }
      const auto &moduleCode = codesRef[moduleCodeIndex];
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
      // Copy global variable values from the main-module mirror so the handler can
      // access module-level variables after main completed. The real module frame is
      // cleared by RunCoroSlice's DONE path; the mirror is kept fresh by
      // MirrorMainModuleVar / InstStoreGlobal.
      {
        auto globalLock = LockGlobalVars();
        for (size_t i = 0; i < root.vars.size() && i < moduleVarsMirror_.size(); ++i) {
          if (moduleVarsMirror_[i].Type() != SlotInvalid && moduleVarsMirror_[i].Type() != SlotEnd) {
            root.vars[i] = moduleVarsMirror_[i];
          }
        }
      }

      // Function frame: no arguments for exit handlers.
      Frame funcFrame;
      funcFrame.type = CodeFunction;
      funcFrame.code = codeIndex;
      funcFrame.pc = 0;
      funcFrame.instsBase = callCode.insts.data();
      funcFrame.instsCount = callCode.insts.size();
      funcFrame.numVars = callCode.symbols.size();
      funcFrame.numArgs = callCode.argNames.size();
      funcFrame.moduleObject = moduleObject;
      funcFrame.upvalues = callable->upvalues;
      funcFrame.vars.assign(callCode.symbols.size(), Slot());

      hf->ForceState(CORO_READY);
      hf->stack.push_back(std::move(root));
      hf->stack.push_back(std::move(funcFrame));
      hf->stack.resize(32);
      hf->stackDepth = 2;

      // readyQueue_ ownership ref (RunCoroUntilDone's cleanup releases it).
      GcRef(reinterpret_cast<GcHeader *>(hf));
      readyQueue_.push_back(hf);

      LOG_D << "RunExitHandlers: codeIndex=" << codeIndex << ", name=" << callCode.name;
      RunCoroUntilDone(hf);
      // Release the held-during-run anchor (RunCoroUntilDone's cleanup already
      // released the readyQueue_ reference).
      GcUnref(reinterpret_cast<GcHeader *>(hf));
    } catch (Exception &ex) {
      std::cerr << "exit handler '" << callCode.name << "' raised: " << ex.what() << std::endl;
    } catch (...) {
      std::cerr << "exit handler '" << callCode.name << "' raised an unknown exception" << std::endl;
    }
  }
  exitHandlers_.clear();
}

// Dynamically compile and execute a code string at runtime.
void VM::InternDeep(Object *obj) {
  if (obj == nullptr) {
    return;
  }
  // Dict entries: both keys and values may contain strings
  if (obj->dictData != nullptr) {
    // Re-build dict with interned keys and values. Detach the entry storage
    // itself (the Dict header is non-copyable now that GcHeader.refcount is
    // atomic), then re-insert interned keys/values in place.
    auto oldEntries = std::move(obj->dictData->entries);
    obj->dictData->entries.Clear();
    oldEntries.ForEach([&](const Slot &key, Slot &val) {
      Slot internedKey = key;
      if (internedKey.Type() == SlotString && internedKey.GetString()->c_str() != nullptr) {
        internedKey = Slot::InternedString(stringPool_.Intern(internedKey.GetString()->c_str()));
      }
      if (internedKey.Type() == SlotObject && internedKey.GetPtr() != nullptr) {
        InternDeep(static_cast<Object *>(internedKey.GetPtr()));
      }
      Slot internedVal = val;
      if (internedVal.Type() == SlotString && internedVal.GetString()->c_str() != nullptr) {
        internedVal = Slot::InternedString(stringPool_.Intern(internedVal.GetString()->c_str()));
      }
      if (internedVal.Type() == SlotObject && internedVal.GetPtr() != nullptr) {
        InternDeep(static_cast<Object *>(internedVal.GetPtr()));
      }
      obj->dictData->entries[internedKey] = internedVal;
    });
  }
  // List elements
  if (obj->listData != nullptr) {
    for (auto &elem : obj->listData->elements) {
      if (elem.Type() == SlotString && elem.GetString()->c_str() != nullptr) {
        elem = Slot::InternedString(stringPool_.Intern(elem.GetString()->c_str()));
      }
      if (elem.Type() == SlotObject && elem.GetPtr() != nullptr) {
        InternDeep(static_cast<Object *>(elem.GetPtr()));
      }
    }
  }
  // Set members
  if (obj->setData != nullptr) {
    FlatHashSet<Slot, SlotHash, SlotEqual, SlabAlloc> oldSet;
    oldSet = obj->setData->members;
    obj->setData->members.Clear();
    for (const Slot &member : oldSet) {
      Slot internedMember = member;
      if (internedMember.Type() == SlotString && internedMember.GetString()->c_str() != nullptr) {
        internedMember = Slot::InternedString(stringPool_.Intern(internedMember.GetString()->c_str()));
      }
      if (internedMember.Type() == SlotObject && internedMember.GetPtr() != nullptr) {
        InternDeep(static_cast<Object *>(internedMember.GetPtr()));
      }
      obj->setData->members.Insert(internedMember);
    }
  }
  // Object attributes
  obj->attrs.ForEach([&](uint32_t key, Slot &val) {
    if (val.Type() == SlotString && val.GetString()->c_str() != nullptr) {
      val = Slot::InternedString(stringPool_.Intern(val.GetString()->c_str()));
    }
    if (val.Type() == SlotObject && val.GetPtr() != nullptr) {
      InternDeep(static_cast<Object *>(val.GetPtr()));
    }
  });
}

void VM::SyncNamesToGlobalVars(size_t savedDepth) {
  auto *names = E().frame_ ? E().frame_->names.get() : nullptr;
  if (names == nullptr || names->empty()) {
    return;
  }
  for (auto &kv : *names) {
    const std::string &name = kv.first;
    Slot &slot = kv.second;
    if (slot.Type() == SlotString && slot.GetString()->c_str() != nullptr) {
      slot = Slot::InternedString(stringPool_.Intern(slot.GetString()->c_str()));
    }
    if (slot.Type() == SlotObject && slot.GetPtr() != nullptr) {
      InternDeep(static_cast<Object *>(slot.GetPtr()));
    }
    auto idxIter = codes_[0].symbolIndex.find(name);
    ssize_t idx;
    if (idxIter == codes_[0].symbolIndex.end()) {
      idx = static_cast<ssize_t>(codes_[0].symbols.size());
      codes_[0].symbols.emplace_back(name);
      codes_[0].symbolIndex[name] = idx;
      E().frameStack_[0].SymbolIndex()[name] = idx;
    } else {
      idx = idxIter->second;
    }
    if (static_cast<size_t>(idx) >= GlobalVars().size()) {
      GlobalVars().resize(idx + 1);
    }
    GlobalVars()[static_cast<size_t>(idx)] = slot;
  }
  E().frame_->names.reset();
}

void VM::SyncNamesToDict(Object *dict) {
  if (E().frame_ == nullptr || E().frame_->names == nullptr || E().frame_->names->empty() || dict == nullptr ||
      dict->dictData == nullptr) {
    return;
  }
  for (auto &kv : *E().frame_->names) {
    Slot &slot = kv.second;
    if (slot.Type() == SlotString && slot.GetString()->c_str() != nullptr) {
      slot = Slot::InternedString(stringPool_.Intern(slot.GetString()->c_str()));
    }
    if (slot.Type() == SlotObject && slot.GetPtr() != nullptr) {
      InternDeep(static_cast<Object *>(slot.GetPtr()));
    }
    Slot key = Slot::InternedString(stringPool_.Intern(kv.first));
    dict->dictData->entries[key] = slot;
  }
  E().frame_->names.reset();
}

Slot VM::EvalOrExec(const char *codeStr, Object *globalDict, Object *localDict, bool isEval) {
  // Step 0: Try compilation cache (keyed by string content)
  std::string cacheKey(codeStr);
  std::vector<Code> evalCodes;
  bool fromCache = false;
  {
    auto iter = evalCache_.find(cacheKey);
    if (iter != evalCache_.end() && iter->second.moduleSymCount == codes_[0].symbols.size()) {
      evalCodes = iter->second.codes;  // Deep copy
      fromCache = true;
    }
  }

  if (!fromCache) {
    // Step 1: Lex + Parse + Compile. A malformed string must throw a
    // RuntimeError (survivable, catchable by the evaluator's caller), never
    // exit() the whole VM.
    auto *evalLexer = new lexer::Lexer(codeStr, "<eval>");
    auto *evalParser = new parser::Parser(evalLexer);
    evalParser->SetExitOnParseError(false);
    try {
      evalParser->ParseCode();
    } catch (std::exception &ex) {
      delete evalParser;
      delete evalLexer;
      throw RuntimeError(std::string(isEval ? "eval" : "exec") + std::string(": syntax error: ") + ex.what(),
                         filename(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    auto *evalCompiler = new compiler::Compiler(evalParser);
    evalCompiler->ImportSymbols(codes_[0].symbols);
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
      for (auto &code : const_cast<std::vector<Code> &>(evalCompiler->codes())) {
        while (!code.insts.empty() && code.insts.back().inst == Inst_PopTop) {
          code.insts.pop_back();
        }
      }
    }

    // Intern all string constants so the cached codes survive compiler deletion
    evalCodes = evalCompiler->codes();
    for (auto &code : evalCodes) {
      StabilizeConstants(code.constants);
    }

    // Cache before deleting the compiler
    evalCache_[cacheKey] = {evalCodes, codes_[0].symbols.size()};

    delete evalCompiler;
    delete evalParser;
    delete evalLexer;
  }

  // Step 2: Append compiled codes to VM codes_
  size_t baseIdx = codes_.size();
  for (auto &c : evalCodes) {
    codes_.push_back(std::move(c));
  }
  InternCodeSymbols(baseIdx);

  // Step 3: Merge all eval symbols into main module's symbol table.
  // Use name-based merging (not index-based) so cached codes work correctly
  // even when the module's symbol pool has grown since the cache was created.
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
    InternCodeSymbols(0);
  }

  // Step 4: Adjust code index offsets for DefineFunc/DefineGraph/DefineClass/CallDirect
  size_t numEval = codes_.size() - baseIdx;
  for (size_t i = 0; i < numEval; ++i) {
    for (auto &inst : codes_[baseIdx + i].insts) {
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
        inst.offset = static_cast<ssize_t>((static_cast<uint64_t>(codeIdx + baseIdx) << 32) |
                                           (static_cast<uint64_t>(localIdx) << 16) | static_cast<uint64_t>(constIdx));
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
        if (key.Type() == SlotString && key.GetString()->c_str() != nullptr) {
          f->Names()[key.GetString()->c_str()] = val;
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
    while (!E().exceptionHandlers_.empty()) {
      auto handler = E().exceptionHandlers_.back();
      E().exceptionHandlers_.pop_back();
      // Skip stale handlers (see IsStaleExceptionHandler / RunCoroSlice search).
      if (IsStaleExceptionHandler(handler)) {
        continue;
      }
      // Panic unwinding skips catch handlers; finally pads run.
      if (ex.isPanic() && !handler.isFinally) {
        continue;
      }
      if (E().frameDepth_ > handler.frameDepth) {
        while (E().frameDepth_ > handler.frameDepth) {
          PopFrame();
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
        info->filename = stringPool_.Intern(filename())->data.c_str();
        info->message = stringPool_.Intern(ex.what())->data.c_str();
        info->className = ex.className().empty() ? std::string("RuntimeError") : ex.className();
        info->lineno = ex.lineno();
        info->colStart = ex.colStart();
        info->colLen = ex.colLen();
        info->extAttrs = ex.extAttrs();
        info->panic = ex.isPanic();
        info->payload = ex.value();
        info->panic = ex.isPanic();
        info->payload = ex.value();
        E().thrownValue_ = Slot::Exception(info);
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
      Object *target = localDict ? localDict : globalDict;
      SyncNamesToDict(target);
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
      Slot frameResult;
      frameResult = Slot::Void();
      if (!E().frame_->slots.Empty()) {
        frameResult = std::move(E().frame_->slots.Back());
        E().frame_->slots.PopBack();
      }
      result = std::move(frameResult);
      if (globalDict != nullptr || localDict != nullptr) {
        Object *target = localDict ? localDict : globalDict;
        SyncNamesToDict(target);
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

#include "instruction_switch.inc"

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
      Slot frameResult;
      frameResult = Slot::Void();
      if (!E().frame_->slots.Empty()) {
        frameResult = std::move(E().frame_->slots.Back());
        E().frame_->slots.PopBack();
      }
      result = std::move(frameResult);
      if (globalDict != nullptr || localDict != nullptr) {
        Object *target = localDict ? localDict : globalDict;
        SyncNamesToDict(target);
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

std::unique_lock<std::mutex> VM::LockGlobalVars() {
  std::unique_lock<std::mutex> lock(globalVarsMutex_, std::defer_lock);
  // Parallel executors always contend for the module attrs; in single-worker
  // mode the "one thread" assumption no longer holds once a pool exec has
  // joined (module-API host threads run ALang concurrently with the main
  // drive loop), so the lock engages for the whole lifetime of any pool
  // membership. Pure single-worker runs keep the lock-free fast path.
  if (mnParallel_ || (sched_ != nullptr && sched_->poolMembers.load(std::memory_order_relaxed) > 0)) {
    lock.lock();
  }
  return lock;
}

// Per-thread shallow clone of a shared LangModuleApi struct. The struct is a
// flat set of function pointers plus per-call mutable context fields
// (namespaceObj/heapFrame/resumeContext); the clone shares the pointers with
// the original so module behavior is unchanged, while each worker mutates its
// own per-call fields. Clones are intentionally never freed: module cleanup
// callbacks may outlive the creating thread, and a freed clone would dangle;
// the bounded (thread x module) count is reclaimed by the OS at exit.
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
  auto *copy = new LangModuleApi(*orig);
  std::lock_guard<std::mutex> lock(clones.mu);
  auto res = clones.map.emplace(orig, copy);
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
void VM::SyncModuleRootFromAttrs(HeapFrame *hf, const char *site, bool liveInExecutor) {
  if (hf != mainCoro_ || mainCoro_ == nullptr) {
    return;
  }
  Frame *root = nullptr;
  if (liveInExecutor && hf->state == CORO_RUNNING) {
    // Live frames sit in this executor's frameStack_; hf->stack holds only a
    // shell (swapped out at slice start, depth 0).
    if (!E().frameStack_.empty() && E().frameStack_[0].type == CodeModule) {
      root = &E().frameStack_[0];
    }
  } else if (hf->stackDepth > 0 && !hf->stack.empty() && hf->stack[0].type == CodeModule) {
    root = &hf->stack[0];
  }
  if (root == nullptr) {
    return;
  }
  auto globalLock = LockGlobalVars();
  const auto &moduleCode = codes_[static_cast<size_t>(root->code)];
  const size_t symCount = std::min(root->vars.size(), moduleCode.symInternIds.size());
  for (size_t i = 0; i < symCount; ++i) {
    auto *found = root->moduleObject->attrs.Find(moduleCode.symInternIds[i]);
    if (found != nullptr && found->Type() != SlotInvalid && found->Type() != SlotEnd) {
      root->vars[i] = *found;
    }
  }
  if (CoroTraceEnabled()) {
    int64_t tickerVal = -99;
    for (size_t i = 0; i < symCount; ++i) {
      if (moduleCode.symbols[i] == "ticker" && root->vars[i].IsInt()) {
        tickerVal = root->vars[i].GetInt();
      }
    }
    std::fprintf(stderr, "[COROTRACE] sync-root hf=%p site=%s ticker=%lld\n", (void *)hf, site, (long long)tickerVal);
  }
}

void VM::SyncModuleAttr(const std::string &name, const Slot &slot) {
  if (E().frame_->moduleObject == nullptr) {
    return;
  }
  auto globalLock = LockGlobalVars();
  uint32_t nameId = InternName(name);
  E().frame_->moduleObject->attrs.Insert(nameId, slot);
}

// True when the current frame owns the target object: same module namespace
// or the method receiver itself (this). Mirrors the allow-list of the
// attribute instructions so reflection builtins agree on privacy.
bool VM::IsInternalObjectAccess(Object *obj) {
  if (obj == nullptr) {
    return false;
  }
  if (E().frame_->moduleObject == obj) {
    return true;  // Same module, internal access allowed
  }
  if (!LocalVars().empty() && LocalVars()[0].Type() == SlotObject) {
    Object *thisObj = static_cast<Object *>(LocalVars()[0].GetPtr());
    if (thisObj == obj) {
      return true;  // Same object (this._attr), internal access allowed
    }
  }
  return false;
}

// Check private access restriction: _-prefix members blocked from outside scope
void VM::CheckPrivateAccess(Object *obj, const std::string &memberName) {
  if (memberName.empty() || memberName[0] != '_') {
    return;  // Not a private member, no restriction
  }

  if (IsInternalObjectAccess(obj)) {
    return;
  }

  // Determine if this is a module namespace or a class object
  const auto &targetCode = codes_[obj->classCodeIndex];

  if (targetCode.type == CodeModule) {
    throw AttributeError("cannot access private member '" + memberName + "' of module '" + obj->className + "'",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  throw AttributeError("cannot access private member '" + memberName + "'", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
}

// Convert closure references to values when a function escapes current scope
// This prevents stale pointers when parent frame is destroyed
// Return nullptr if not found.
Upvalue *VM::FindOrCreateOpenUpvalue(Slot *stackPtr) {
  for (Upvalue *uv = E().openUpvalues_; uv != nullptr; uv = uv->next) {
    if (uv->stackPtr == stackPtr && !uv->isClosed) {
      return uv;
    }
  }
  Upvalue *uv = upvaluePool_.NewUpvalue();
  uv->stackPtr = stackPtr;
  uv->isClosed = false;
  uv->next = nullptr;
  InsertOpenUpvalue(uv);
  // Chain retains one reference; the caller (InstDefineFunction) retains
  // another when storing the upvalue into a closure's upvalues array.
  uv->retain();
  return uv;
}

// Capture a free variable resolved to NON-frame storage. The source Slot*
// lives inside a FlatHashMap bucket array (module/object attrs) or a names
// map - any Rehash/Erase/erase-and-reinsert invalidates it, and an open
// upvalue pointing there is a use-after-free (reads go stale, writes corrupt
// freed memory - the delayed slab-corruption writer family). Instead the
// capture snapshots the value into a cell upvalue (closed at creation, never
// registered in the open chain, heapValue traced via the all-upvalues list).
// Sibling closures created during the same frame's execution share the cell
// through the frame's captureCells index, so getter/setter bindings observe
// one another. The cell freezes at capture time: later writes to the source
// attribute are not seen (documented value semantics for non-frame captures).
Upvalue *VM::FindOrCreateCellUpvalue(uint32_t internId, const Slot &source) {
  Frame &frame = *E().frame_;
  if (frame.captureCells == nullptr) {
    frame.captureCells = std::make_unique<FrameCaptureCells>();
  }
  auto iter = frame.captureCells->cells.find(internId);
  if (iter != frame.captureCells->cells.end()) {
    Upvalue *existing = iter->second;
    existing->retain();
    return existing;
  }
  Upvalue *uv = upvaluePool_.NewUpvalue();
  uv->stackPtr = nullptr;
  uv->isClosed = true;
  uv->heapValue = source;
  uv->next = nullptr;
  uv->retain();  // one ref held by the frame's captureCells index
  frame.captureCells->cells.emplace(internId, uv);
  return uv;
}

FrameCaptureCells::~FrameCaptureCells() {
  for (auto &kv : cells) {
    kv.second->release();
  }
}

void VM::InsertOpenUpvalue(Upvalue *uv) {
  if (E().openUpvalues_ == nullptr || uv->stackPtr <= E().openUpvalues_->stackPtr) {
    uv->next = E().openUpvalues_;
    E().openUpvalues_ = uv;
    return;
  }
  Upvalue *prev = E().openUpvalues_;
  while (prev->next != nullptr && prev->next->stackPtr < uv->stackPtr) {
    prev = prev->next;
  }
  uv->next = prev->next;
  prev->next = uv;
}

void VM::CloseUpvaluesForFrame(Frame *frame) {
  Slot *varsStart = frame->vars.data();
  Slot *varsEnd = varsStart + frame->vars.size();
  Upvalue *uv = E().openUpvalues_;
  Upvalue *prev = nullptr;
  while (uv != nullptr) {
    Upvalue *next = uv->next;
    if (uv->stackPtr >= varsStart && uv->stackPtr < varsEnd) {
      uv->heapValue = *uv->stackPtr;
      uv->isClosed = true;
      uv->stackPtr = nullptr;
      uv->next = nullptr;
      if (prev == nullptr) {
        E().openUpvalues_ = next;
      } else {
        prev->next = next;
      }
      // Release the E().openUpvalues_ chain's reference. If no closures reference
      // this upvalue, refcount reaches 0 and the reaper frees it on the next
      // Collect. (Do not delete here - the GC sweep may be iterating.)
      uv->release();
    } else {
      prev = uv;
    }
    uv = next;
  }
}
Slot *VM::FindLoadedName(const std::string &str, bool *fromFrameVars) {
  if (fromFrameVars != nullptr) {
    *fromFrameVars = false;
  }
  uint32_t internId = FindNameId(str);
  for (ssize_t depth = static_cast<ssize_t>(E().frameDepth_) - 1; depth >= 0; --depth) {
    Frame &frame = E().frameStack_[depth];
    auto *names = frame.names.get();
    if (names) {
      auto nameIter = names->find(str);
      if (nameIter != names->end()) {
        Slot *slot = &nameIter->second;
        return slot;
      }
    }
    auto *symIdxVal = codes_[frame.code].symbolIndexFlat.Find(internId);
    if (symIdxVal == nullptr) {
      if (frame.moduleObject != nullptr) {
        if (internId != kUnknownNameId) {
          auto *found = frame.moduleObject->attrs.Find(internId);
          if (found != nullptr) {
            return found;
          }
        }
      }
      continue;
    }
    auto index = static_cast<size_t>(*symIdxVal);
    if (index < frame.vars.size() && frame.vars[index].Type() != SlotInvalid && frame.vars[index].Type() != SlotEnd) {
      if (fromFrameVars != nullptr) {
        *fromFrameVars = true;
      }
      return &frame.vars[index];
    }
    if (!frame.vars.empty() && frame.vars[0].Type() == SlotObject) {
      Object *obj = static_cast<Object *>(frame.vars[0].GetPtr());
      if (obj != nullptr && internId != kUnknownNameId) {
        // Search flatAttrs first (always current - IC stores write here directly)
        if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
          auto &classCode = codes_[obj->classCodeIndex];
          for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
            if (classCode.symInternIds[fi] == internId) {
              return &obj->flatAttrs[fi];
            }
          }
        }
        auto *found = obj->attrs.Find(internId);
        if (found != nullptr) {
          return found;
        }
      }
    }
    if (frame.moduleObject != nullptr) {
      if (internId != kUnknownNameId) {
        auto *found = frame.moduleObject->attrs.Find(internId);
        if (found != nullptr) {
          return found;
        }
      }
    }
  }
  return nullptr;
}

SlotStack &VM::CurrentStack() { return E().frame_->slots; }

// Push a new frame onto the stack. Grows E().frameStack_ if capacity is exceeded.
// Sets all frame fields from the Code at codeIndex. After warmup, grow is rare.
inline __attribute__((always_inline)) Frame *VM::PushFrame(size_t codeIndex) {
  if (E().frameDepth_ >= maxFrameDepth_) {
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

std::unordered_map<std::string, Slot> &VM::names() { return E().frame_->Names(); }

std::vector<Slot> &VM::LocalVars() { return E().frame_->vars; }
std::vector<Slot> &VM::GlobalVars() { return E().frameStack_.front().vars; }

GcStringPool &VM::stringPool() { return stringPool_; }

const StableVector<Code> &VM::codes() const { return codes_; }

const Code &VM::code() const { return codes()[E().frame_->code]; }

const std::vector<std::string> &VM::LocalSyms() const { return codes()[E().frame_->code].symbols; }

const std::vector<std::string> &VM::GlobalSyms() const { return codes()[E().frameStack_.front().code].symbols; }

const std::vector<Constant> &VM::consts() const { return codes()[E().frame_->code].constants; }

const std::vector<InstCall> &VM::insts() const { return codes()[E().frame_->code].insts; }

const std::string &VM::filename() const {
  if (E().frame_ != nullptr && E().frame_->code < codes_.size()) {
    const auto &code = codes_[E().frame_->code];
    if (!code.sourceFile.empty()) {
      return code.sourceFile;
    }
  }
  return filename_;
}

void VM::SetTraceHook(const Slot &func) {
  traceHook_ = func;
  traceActive_ = (func.Type() == SlotFunction);
  E().lastTraceLineno_ = 0;
}

Slot VM::GetTraceHook() const { return traceHook_; }

void VM::CallTraceHook(const char *event, const Slot &arg) {
  if (!traceActive_ || traceHook_.Type() != SlotFunction) {
    return;
  }
  // Suppress re-entrancy: temporarily disable tracing while calling the hook
  bool wasActive = traceActive_;
  traceActive_ = false;

  // Build frame info dict
  GcGuard _g;
  auto *frameDict = GcNew<Dict>();
  GcCollector::TempRootGuard frameDictGuard(reinterpret_cast<GcHeader *>(frameDict));
  auto *frameObj = GcNew<Object>();
  frameObj->className = "dict";
  frameObj->classCodeIndex = 0;
  frameObj->dictData = frameDict;

  // Populate frame dict entries
  Slot filenameSlot = Slot::String(InternString(GetCurrentFileName().c_str()));
  Slot linenoSlot;
  linenoSlot = Slot::Int(GetCurrentLineno());
  Slot colStartSlot;
  colStartSlot = Slot::Int(GetCurrentColStart());
  Slot codeNameSlot = Slot::String(InternString(code().name.c_str()));
  Slot codeTypeSlot;
  const char *codeTypeStr = "block";
  switch (code().type) {
    case CodeFunction:
      codeTypeStr = "function";
      break;
    case CodeModule:
      codeTypeStr = "module";
      break;
    case CodeClass:
      codeTypeStr = "class";
      break;
    case CodeBlock:
      codeTypeStr = "block";
      break;
    case CodeGraph:
      codeTypeStr = "graph";
      break;
    default:
      break;
  }
  codeTypeSlot = Slot::String(InternString(codeTypeStr));

  // Dict key strings
  GcString *keyFilename = InternString("filename");
  GcString *keyLineno = InternString("lineno");
  GcString *keyColStart = InternString("colStart");
  GcString *keyCodeName = InternString("codeName");
  GcString *keyCodeType = InternString("codeType");

  Slot keyF = Slot::String(keyFilename);
  Slot keyL = Slot::String(keyLineno);
  Slot keyC = Slot::String(keyColStart);
  Slot keyN = Slot::String(keyCodeName);
  Slot keyT = Slot::String(keyCodeType);

  frameDict->entries[keyF] = std::move(filenameSlot);
  frameDict->entries[keyL] = std::move(linenoSlot);
  frameDict->entries[keyC] = std::move(colStartSlot);
  frameDict->entries[keyN] = std::move(codeNameSlot);
  frameDict->entries[keyT] = std::move(codeTypeSlot);

  // Build event string
  Slot eventSlot = Slot::String(InternString(event));

  // Call trace hook: traceHook(frameDict, event, arg)
  Slot frameSlot = Slot::MakeObject(frameObj);
  std::vector<Slot> callArgs;
  callArgs.emplace_back(std::move(frameSlot));
  callArgs.emplace_back(std::move(eventSlot));
  callArgs.emplace_back(arg);

  auto *moduleObj = static_cast<Object *>(traceHook_.GetCallable()->module);
  auto *upvalues = traceHook_.GetCallable()->upvalues;
  Slot result =
    CallFunctionAndReturn(static_cast<size_t>(traceHook_.GetCallable()->codeIndex), moduleObj, upvalues, callArgs);

  // If the hook returned a function, update the local trace hook (Python-style local trace)
  if (result.Type() == SlotFunction) {
    traceHook_ = std::move(result);
  }

  // Restore tracing state
  traceActive_ = wasActive;
}

// ========== Debug Module API ==========

void VM::SetBreakPoint(const std::string &filename, int lineno) {
  std::string normFile = std::filesystem::weakly_canonical(filename).string();
  for (const auto &bp : breakPoints_) {
    if (bp.filename == normFile && bp.lineno == lineno) {
      return;
    }
  }
  breakPoints_.push_back({normFile, lineno});
  UpdateDebugActive();
}

void VM::ClearBreakPoint(const std::string &filename, int lineno) {
  std::string normFile = std::filesystem::weakly_canonical(filename).string();
  breakPoints_.erase(
    std::remove_if(breakPoints_.begin(), breakPoints_.end(),
                   [&](const BreakPoint &bp) { return bp.filename == normFile && bp.lineno == lineno; }),
    breakPoints_.end());
  UpdateDebugActive();
}

void VM::ClearAllBreakPoints() {
  breakPoints_.clear();
  UpdateDebugActive();
}

int VM::GetBreakPointCount() { return static_cast<int>(breakPoints_.size()); }

Slot VM::GetBreakPointAt(int index) {
  if (index < 0 || static_cast<size_t>(index) >= breakPoints_.size()) {
    Slot s;
    s = Slot::Void();
    return s;
  }
  const auto &bp = breakPoints_[index];
  GcGuard _g;
  auto *dict = GcNew<Dict>();
  GcCollector::TempRootGuard dictGuard2(reinterpret_cast<GcHeader *>(dict));
  auto *obj = GcNew<Object>();
  obj->className = "dict";
  obj->classCodeIndex = 0;
  obj->dictData = dict;

  GcString *keyFile = InternString("file");
  GcString *keyLine = InternString("lineno");
  Slot keyF = Slot::String(keyFile);
  Slot keyL = Slot::String(keyLine);

  Slot fileSlot = Slot::String(InternString(bp.filename.c_str()));
  Slot lineSlot;
  lineSlot = Slot::Int(bp.lineno);

  dict->entries[keyF] = std::move(fileSlot);
  dict->entries[keyL] = std::move(lineSlot);

  return Slot::MakeObject(obj);
}

int VM::GetFrameDepth() { return static_cast<int>(E().frameDepth_); }

Slot VM::GetFrameInfo(int depth) {
  GcGuard _g;
  if (depth < 0 || static_cast<size_t>(depth) >= E().frameDepth_) {
    Slot s;
    s = Slot::Void();
    return s;
  }
  const Frame &f = E().frameStack_[static_cast<size_t>(depth)];
  const Code &c = codes_[f.code];

  auto *dict = GcNew<Dict>();
  GcCollector::TempRootGuard dictGuard(reinterpret_cast<GcHeader *>(dict));
  auto *obj = GcNew<Object>();
  obj->className = "dict";
  obj->classCodeIndex = 0;
  obj->dictData = dict;

  // Build frame info dict
  GcString *keyFilename = InternString("filename");
  GcString *keyLineno = InternString("lineno");
  GcString *keyCodeName = InternString("codeName");
  GcString *keyCodeType = InternString("codeType");
  GcString *keyLocals = InternString("locals");

  dict->entries[Slot::String(keyFilename)] = Slot::String(InternString(c.sourceFile.c_str()));

  Slot linenoSlot;
  if (f.pc > 0 && f.pc <= c.insts.size()) {
    linenoSlot = Slot::Int(c.insts[f.pc - 1].lineno);
  } else {
    linenoSlot = Slot::Int(0);
  }
  dict->entries[Slot::String(keyLineno)] = linenoSlot;
  dict->entries[Slot::String(keyCodeName)] = Slot::String(InternString(c.name.c_str()));

  const char *codeTypeStr = "block";
  switch (c.type) {
    case CodeFunction:
      codeTypeStr = "function";
      break;
    case CodeModule:
      codeTypeStr = "module";
      break;
    case CodeClass:
      codeTypeStr = "class";
      break;
    case CodeBlock:
      codeTypeStr = "block";
      break;
    case CodeGraph:
      codeTypeStr = "graph";
      break;
    default:
      break;
  }
  dict->entries[Slot::String(keyCodeType)] = Slot::String(InternString(codeTypeStr));

  // Build locals dict
  auto *localsDict = GcNew<Dict>();
  GcCollector::TempRootGuard localsDictGuard2(reinterpret_cast<GcHeader *>(localsDict));
  auto *localsObj = GcNew<Object>();
  localsObj->className = "dict";
  localsObj->classCodeIndex = 0;
  localsObj->dictData = localsDict;

  for (size_t i = 0; i < c.symbols.size() && i < f.vars.size(); ++i) {
    if (f.vars[i].Type() != SlotInvalid && f.vars[i].Type() != SlotEnd) {
      GcString *varKey = InternString(c.symbols[i].c_str());
      localsDict->entries[Slot::String(varKey)] = f.vars[i];
    }
  }
  dict->entries[Slot::String(keyLocals)] = Slot::MakeObject(localsObj);

  return Slot::MakeObject(obj);
}

Slot VM::EvalInFrame(int depth, const std::string &expr) {
  if (depth < 0 || static_cast<size_t>(depth) >= E().frameDepth_) {
    Slot s;
    s = Slot::Void();
    return s;
  }

  const Frame &f = E().frameStack_[static_cast<size_t>(depth)];
  const Code &c = codes_[f.code];

  // Simple variable lookup: if expr is a plain identifier, look up directly
  bool isSimpleVar = true;
  for (char ch : expr) {
    if (ch == ' ' || ch == '+' || ch == '-' || ch == '*' || ch == '/' || ch == '(' || ch == ')' || ch == '.' ||
        ch == '[' || ch == '=' || ch == '<' || ch == '>' || ch == '!' || ch == '&' || ch == '|') {
      isSimpleVar = false;
      break;
    }
  }

  if (isSimpleVar) {
    auto iter = c.symbolIndex.find(expr);
    if (iter != c.symbolIndex.end()) {
      size_t idx = static_cast<size_t>(iter->second);
      if (idx < f.vars.size() && f.vars[idx].Type() != SlotInvalid) {
        return f.vars[idx];
      }
    }
  }

  // Complex expression: evaluate using EvalOrExec with local variable dict
  GcGuard _g;
  auto *localsDict = GcNew<Dict>();
  GcCollector::TempRootGuard localsDictGuard(reinterpret_cast<GcHeader *>(localsDict));
  auto *localsObj = GcNew<Object>();
  localsObj->className = "dict";
  localsObj->classCodeIndex = 0;
  localsObj->dictData = localsDict;

  for (size_t i = 0; i < c.symbols.size() && i < f.vars.size(); ++i) {
    if (f.vars[i].Type() != SlotInvalid && f.vars[i].Type() != SlotEnd) {
      GcString *varKey = InternString(c.symbols[i].c_str());
      localsDict->entries[Slot::String(varKey)] = f.vars[i];
    }
  }

  Object *globalObj = f.moduleObject;
  // Isolate the evaluation from the caller's exception handlers: without
  // this, an exception inside the evaluated expression is routed directly to
  // the invoking frame's try/catch by EvalOrExec's own handler search,
  // bypassing printExpr's error mapping entirely.
  std::vector<ExceptionHandler> savedHandlers = std::move(E().exceptionHandlers_);
  E().exceptionHandlers_.clear();
  Slot result;
  try {
    result = EvalOrExec(expr.c_str(), globalObj, localsObj, true);
  } catch (Exception &ex) {
    E().exceptionHandlers_ = std::move(savedHandlers);
    // SPEC sec.12.3.14 error mapping:
    //  - syntax errors (parse failures) surface as ValueError
    //  - undefined variables evaluate to void (surfaces as NameError at
    //    runtime for eval'd code)
    //  - real runtime errors (1/0, arr[99], ...) propagate unchanged
    const std::string what = ex.what();
    if (what.find("eval: syntax error") != std::string::npos) {
      ValueError err("printExpr: invalid expression: " + expr, filename(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
      throw err;
    }
    if (what.find("not defined symbol") != std::string::npos) {
      Slot s;
      s = Slot::Void();
      return s;
    }
    throw;
  } catch (...) {
    E().exceptionHandlers_ = std::move(savedHandlers);
    throw;
  }
  E().exceptionHandlers_ = std::move(savedHandlers);
  return result;
}

void VM::SetDebugStepMode(int mode) {
  debugStepMode_ = mode;
  if (mode == 2) {
    // Use paused frame depth (excluding callback frames) for step-over
    stepOverFrameDepth_ = debugPaused_ ? debugPausedFrameDepth_ : static_cast<int>(E().frameDepth_);
  }
  UpdateDebugActive();
}

void VM::SetDebugCallback(const Slot &func) {
  debugCallback_ = func;
  UpdateDebugActive();
}

void VM::UpdateDebugActive() {
  debugActive_ =
    !debugPaused_ && debugCallback_.Type() == SlotFunction && (!breakPoints_.empty() || debugStepMode_ != 0);
}

size_t VM::LoadAlcBytecode(const std::string &alcPath, const std::string &moduleName, const std::string &sourcePath) {
  auto alcCache = std::make_unique<compiler::BytecodeCache>();
  std::vector<compiler::Code> alcModuleCodes;
  compiler::CachedHeader alcCachedHeader;
  bool valid = alcCache->IsValid(alcPath, sourcePath, sourcePath.empty());
  if (!valid) {
    return 0;
  }
  bool loaded = alcCache->Load(alcPath, alcModuleCodes, alcCachedHeader);
  if (!loaded) {
    return 0;
  }
  size_t codeIndex = LoadModuleCodes(alcModuleCodes, moduleName);
  alcCachePool_.push_back(std::move(alcCache));
  return codeIndex;
}

Slot VM::GetDebugCallback() const { return debugCallback_; }

void VM::CheckDebugBreak() {
  if (debugCallback_.Type() != SlotFunction) {
    return;
  }

  const std::string &curFile = filename();
  int curLineno = GetCurrentLineno();

  // Check breakpoints
  bool hitBreakPoint = false;
  for (const auto &bp : breakPoints_) {
    if (bp.filename == curFile && bp.lineno == curLineno) {
      hitBreakPoint = true;
      break;
    }
  }

  // Check stepping
  bool hitStep = false;
  if (debugStepMode_ == 1) {
    // Step into: stop at every line
    hitStep = true;
  } else if (debugStepMode_ == 2) {
    // Step over: stop only when frame depth matches
    if (static_cast<int>(E().frameDepth_) <= stepOverFrameDepth_) {
      hitStep = true;
    }
  }

  if (!hitBreakPoint && !hitStep) {
    return;
  }

  // Suppress debug re-entrancy
  debugPaused_ = true;
  debugPausedFrameDepth_ = static_cast<int>(E().frameDepth_);
  Slot savedCallback = debugCallback_;

  // Reset step mode after triggering (one-shot)
  if (hitStep) {
    debugStepMode_ = 0;
  }

  // Build event string
  const char *eventType = hitBreakPoint ? "breakPoint" : "step";

  // Call debug callback: debugCallback(eventType, filename, lineno)
  std::vector<Slot> callArgs;
  callArgs.emplace_back(Slot::String(InternString(eventType)));
  callArgs.emplace_back(Slot::String(InternString(curFile.c_str())));
  Slot linenoSlot;
  linenoSlot = Slot::Int(curLineno);
  callArgs.emplace_back(std::move(linenoSlot));

  auto *moduleObj = static_cast<Object *>(savedCallback.GetCallable()->module);
  auto *upvalues = savedCallback.GetCallable()->upvalues;
  try {
    CallFunctionAndReturn(static_cast<size_t>(savedCallback.GetCallable()->codeIndex), moduleObj, upvalues, callArgs);
  } catch (...) {
    // Exception-safety: always clear debugPaused_ even if callback throws
  }

  debugPaused_ = false;
  UpdateDebugActive();
}

bool VM::StartGraph(const Code &code) {  // If call a graph.
  if (code.type == CodeGraph) {
    LOG_D << "Call ALGraph: " << code.name;
    if (graphExecutor().HasGraph()) {
      if (!EnableDummyRun()) {
        graphExecutor().RunGraph();
      }
      return true;
    } else {
      graphExecutor().BeginGraph(code.name);
    }
  }
  return false;
}

void VM::FinishGraph(const Frame &frame) {
  if (frame.type != CodeGraph) {
    return;
  }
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
}

void VM::AddGraphParameter(const Code &code, const Slot &arg) {
  // If call a graph.
  if (code.type == CodeGraph) {
    LOG_D << "Add parameter " << ToString(arg);
    graphExecutor().AddParameter((tensor::ALTensor *)arg.GetPtr());
  }
}

void VM::PrepareArguments(Frame &topFrame, const std::vector<Argument> &args) {
  constexpr size_t codeIndex = 0;
  if (singleFunctionMode_) {
    const auto &code = codes()[codeIndex];
    topFrame.type = code.type;
    // Initialize arguments.
    const auto &argIndexes = code.argIndexes;
    CHECK_IF_FAIL(args.size() == argIndexes.size());
    for (size_t i = 0; i < args.size(); ++i) {
      auto argIndex = argIndexes[i];
      topFrame.vars[argIndex] = args[i];
      AddGraphParameter(code, args[i]);
      LOG_D << "Bind argument, arg[" << i << "]: " << ToString(args[i]);
    }
  }
}

Result VM::Run(const std::vector<Argument> &args) {
  if (codes().empty()) {
    throw RuntimeError("no executable code", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }

  // Set entry script directory as primary module search path (replaces cwd)
  std::string entryDir = std::filesystem::path(filename_).parent_path().string();
  nativeModuleLoader_.SetEntryDirectory(entryDir);

  constexpr size_t codeIndex = 0;
  const auto &topCode = codes()[codeIndex];

  // Initialize frame stack with one pre-allocated slot for the initial module frame.
  E().frameStack_.clear();
  E().frameStack_.resize(64);
  E().frameDepth_ = 0;
  E().frame_ = PushFrame(codeIndex);
  E().frame_->type = CodeModule;
  // Give the entry module a namespace object (same lifetime model as imported
  // modules) so top-level DefineFunc captures a non-null defining module.
  // Without it, entry-module functions resolve LOAD_GLOBAL/STORE_GLOBAL through
  // the coroutine-root fallback (GlobalSyms()/GlobalVars()), which uses the
  // WRONG module's symbol table inside coroutines rooted at an imported module
  // (e.g. `co core.AgentTurn(...)` running a repl.al event listener) and throws
  // "global symbol offset out of bounds".
  auto *entryNamespace = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(entryNamespace));  // covers E().frame_->moduleObject below
  entryNamespace->className = topCode.name;
  entryNamespace->classCodeIndex = codeIndex;
  E().frame_->moduleObject = entryNamespace;
  // GC root for the namespace: moduleCache_ is traced by the collector and
  // keeps the object (and thus every entry-module global) alive even after the
  // main coroutine's frame is torn down, so exit handlers can still read
  // entry-module globals through the module-attr path.
  moduleCache_[codeIndex] = Slot::MakeObject(entryNamespace);
  for (size_t i = 0; i < topCode.symbols.size(); ++i) {
    E().frame_->SymbolIndex()[topCode.symbols[i]] = static_cast<ssize_t>(i);
  }
  if (singleFunctionMode_) {
    StartGraph(topCode);
    PrepareArguments(E().frameStack_[0], args);
  }

  // Go-like scheduler: main code runs as a HeapFrame (coroutine) via RunCoroUntilDone.
  // This replaces the old inline dispatch loop - the scheduler handles instruction dispatch,
  // I/O pumping, and cooperative multitasking among all ready coroutines.

  // The sysmon thread (sysmon.{h,cc}) is the coroutine runtime's service
  // thread, a design cousin of Go's sysmon: it polls the registered executors
  // every 500us and preempts slices that outlive AL_CO_PREEMPT_MS (targeted
  // SIGURG), retakes local queues stranded by long native calls, and nudges
  // stuck GC safepoints. This observation loop is the slice fair-share
  // authority, so the thread starts unconditionally. The classic watchdog
  // hang-abort checks (stale timer in basic mode, heartbeat stall in full
  // mode; AL_VM_WATCHDOG) ride on the same thread at a 500ms cadence -
  // AL_VM_WATCHDOG=off silences only those abort checks.
#ifndef _WIN32
  // Must precede Start(): the sysmon's first poll can already observe the
  // main executor's slice and targets vmPthread_. (mainThreadId_ was already
  // recorded by the constructor; Run must not rewrite it - a host thread may
  // be comparing against it inside EnsureExecBound concurrently.)
  vmPthread_ = pthread_self();
#endif
  sysmonActive_ = true;
  // Parallel runtime (AL_CO_MN default on; AL_CO_MAXPROCS > 1 spawns workers).
  // MnConfigure MUST precede sysmon_.Start: the poll loop reads vm_->sched_
  // (retake scan, GC nudge) and would race the scheduler allocation below.
  MnConfigure();
  sysmon_.Start(WatchdogTimeoutSec() * 1000, this);
  // Async preemption plumbing (SIGURG): installed unconditionally like the
  // dump trigger (Start installs the dump handler on POSIX; this explicit
  // call covers Windows and re-runs are idempotent). Signaling a thread that
  // never consumes the flag (no VM work) is harmless - the flag stays set
  // until the thread runs VM code.
  SysMon::InstallDumpRequestSignalHandler();
  SysMon::InstallAsyncPreemptSignalHandler();
  MnStartWorkers();

  HeapFrame *mainCoro = GcNew<HeapFrame>();
  mainCoro->ForceState(CORO_READY);
  mainCoro->stack.reserve(32);
  mainCoro->stack.push_back(std::move(E().frameStack_[0]));
  mainCoro->stack.resize(32);
  mainCoro->stackDepth = 1;
  // GcRef for the readyQueue_ ownership. RunCoroUntilDone's cleanup GcUnref's
  // DONE coroutines, balancing this ref so mainCoro is freed when it finishes.
  // Without this, mainCoro's refcount stays 0 and GcUnref is a no-op, leaking
  // the entire main execution stack (frames, vars, module objects).
  GcRef(reinterpret_cast<GcHeader *>(mainCoro));
  readyQueue_.push_back(mainCoro);
  mainCoro_ = mainCoro;
  E().frameStack_.clear();
  E().frameDepth_ = 0;
  // Module-API host handshake: a host thread waiting to drive ALang on its
  // own exec polls this flag (load-acquire) - the release store pairs with
  // it and publishes everything written above (module namespace, scheduler,
  // mainCoro_) without any other synchronization edge.
  runReady_.store(true, std::memory_order_release);

  Slot runResult = Slot::Void();
  try {
    runResult = RunCoroUntilDone(mainCoro);
  } catch (const std::bad_alloc &) {
    sysmon_.Stop();
    sysmonActive_ = false;
    MnShutdownWorkers(false);
    // GC heap exhausted: release everything first so report/exit paths can
    // allocate, then report as a typed fatal error (spec sec.27 MemoryError).
    int line = GetCurrentLineno();
    std::string fn = filename();
    EmergencyReleaseAll();
    ::ReportException(fn, line, 0, 1, "MemoryError", "out of memory");
    RunExitHandlers();
    exit(EXIT_FAILURE);
  } catch (Exception &ex) {
    if (CoroTraceEnabled()) {
      std::fprintf(stderr,
                   "[COROTRACE] run-catch class=%s msg=%.80s valType=%d "
                   "redeliv=%d tid=%s\n",
                   ex.className().c_str(), ex.what(), (int)ex.value().Type(), (int)ex.isCoroFaultRedelivery(),
                   GetTidStr().c_str());
    }
    sysmon_.Stop();
    sysmonActive_ = false;
    // SystemExit: throw from sys.exit()/exit() - exit with the requested code
    // instead of reporting an error. The .code attribute defaults to 0.
    if (ex.className() == "SystemExit") {
      int code = 0;
      auto it = ex.extAttrs().find("code");
      if (it != ex.extAttrs().end() && it->second.kind == ExceptionAttrValue::INT) {
        code = static_cast<int>(it->second.intVal);
      }
      // Abandon mode: exit() must terminate even when live coroutines keep
      // requeueing themselves on the workers (drain would never finish).
      MnShutdownWorkers(false);
      RunExitHandlers();
      EmergencyReleaseAll();
      exit(code);
    }
    // Strip "unhandled exception in coroutine: " prefix added by RunCoroSlice
    // for the main coroutine - main errors should use the original format.
    std::string msg = ex.what();
    const std::string kCoroPrefix = "unhandled exception in coroutine: ";
    if (msg.size() >= kCoroPrefix.size() && msg.compare(0, kCoroPrefix.size(), kCoroPrefix) == 0) {
      msg = msg.substr(kCoroPrefix.size());
    }
    int line = ex.lineno() != -1 ? ex.lineno() : GetCurrentLineno();
    int colStart = ex.colStart();
    int colLen = ex.colLen();
    std::string fn = !ex.filename().empty() ? ex.filename() : filename();
    std::string className = ex.className();
    // SPEC sec.18.1.6: the uncaught report preserves the original throw
    // shape. The slice-level rethrow composes its message via ToString(value),
    // which embeds position for exception values, so prefer the ExceptionInfo
    // carried by the thrown slot (raw message, original position, true class
    // name - "Exception" root renders without the class segment).
    if (ex.value().Type() == SlotException && ex.value().GetException() != nullptr) {
      auto *info = ex.value().GetException();
      msg = info->message;
      className = info->className;
      if (!info->filename.empty()) {
        fn = info->filename;
      }
      if (info->lineno > 0) {
        line = info->lineno;
      }
      if (info->colStart > 0) {
        colStart = info->colStart;
      }
      if (info->colLen > 0) {
        colLen = info->colLen;
      }
    }
    ::ReportException(fn, line, colStart, colLen, className, msg);
    // Release GC heap before exit - exit() skips ~VM(), so without this all
    // GC objects and manually-refcounted extensions would leak (ASAN reports).
    MnShutdownWorkers(false);
    RunExitHandlers();
    EmergencyReleaseAll();
    exit(EXIT_FAILURE);
  }

  // NOTE: RunCoroUntilDone's cleanup GcUnref's (and frees) mainCoro when it
  // finishes, so its result must come from the return value, never from
  // reading mainCoro->result after the call (use-after-free).
  mainCoro_ = nullptr;  // mainCoro was freed above; the sync-partner path must not see a dangling frame
  sysmon_.Stop();
  sysmonActive_ = false;
  MnShutdownWorkers();
  // Deferred unobserved-fault contract (parallel runtime): a coroutine fault
  // nobody observed surfaces here - report it and exit non-zero, matching
  // the legacy fire-and-forget fatal without racing observers that register
  // a moment after the fault completes.
  if (unobservedFault_.load(std::memory_order_acquire)) {
    RunExitHandlers();
    ::ReportException(unobservedFaultFile_, unobservedFaultLine_, unobservedFaultCol_, 1, unobservedFaultClass_,
                      unobservedFaultMsg_);
    EmergencyReleaseAll();
    exit(EXIT_FAILURE);
  }
  RunExitHandlers();
  if (runResult.Type() != SlotVoid) {
    return runResult;
  }
  Slot resultVoid;
  resultVoid = Slot::Void();
  return resultVoid;
}

void VM::DumpStack() {
  std::cout << "----------" << std::endl;
  std::cout << "frame:" << std::endl;
  for (size_t i = 0; i < E().frameStack_.size(); ++i) {
    std::cout << "\t#" << i << ": " << codes()[E().frameStack_[i].code].name << std::endl;
  }
  std::cout << "stack:" << std::endl;
  for (size_t i = 0; i < CurrentStack().Size(); ++i) {
    const auto &slot = CurrentStack()[i];
    std::cout << "\t#" << i << ": " << ToString(slot) << std::endl;
  }
}

int VM::CoroUnblock(HeapFrame *hf, void *io_context) {
  // Reject null frames: a stale waiter entry must never reach the state
  // reads below (the null-unguarded deref turned a queued nullptr into a
  // crash instead of a no-op).
  if (hf == nullptr) {
    return 1;
  }
  if (CoroTraceEnabled()) {
    const char *codeName = "?";
    if (!hf->stack.empty()) {
      const auto &top = hf->stack[static_cast<size_t>(hf->stackDepth) - 1];
      if (top.code >= 0 && static_cast<size_t>(top.code) < codes().size()) {
        codeName = codes()[static_cast<size_t>(top.code)].name.c_str();
      }
    }
    // _dyld_get_image_vmaddr_slide is macOS-only (mach-o/dyld.h); other
    // platforms report the unsnapped caller address (slide 0).
#if defined(__APPLE__)
    unsigned long imgSlide = (unsigned long)_dyld_get_image_vmaddr_slide(0);
#else
    unsigned long imgSlide = 0UL;
#endif
    std::fprintf(stderr, "[COROTRACE %lld] unblock hf=%p id=%llu state=%d gen=%d ctx=%p code=%s caller=%p slide=%lx\n",
                 (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count() %
                             1000000),
                 (void *)hf, (unsigned long long)hf->logCoroId, (int)hf->state, (int)hf->isGenerator, io_context,
                 codeName, AL_RETURN_ADDRESS(), imgSlide);
  }
  // Deliver ONLY to a matching pending wait. The coroutine owns a single
  // (retryPc, coroNativeContext) wait slot; a wakeup whose io_context does
  // not match the pending wait belongs to a DIFFERENT logical wait (e.g. the
  // coroutine is parked on the cooperative-stdout lock inside a chunk
  // callback invoked by an earlier resume of this very stream). Hijacking it
  // rewound the wrong pc and re-dispatched with a foreign context - observed
  // as "not enough slots for CallMethodImm", a faulted coroutine, and a
  // later UAF when stale wakeups wrote into the freed frame. Reject instead;
  // the module re-posts the wakeup until the coroutine is back on its wait.
  bool becameWaiting = false;
  if (hf->state != CORO_WAITING) {
    // Early completion: the wake fired before the target published
    // CORO_WAITING. Two shapes arrive here: a module context (arm-then-park
    // native call) and an internal one-shot wake (timer / stdin / stdout
    // lock, io_context == nullptr). The internal shape has no re-posting
    // waker - dropping it loses the one-shot timer forever and the coroutine
    // parks for good. Stage either shape under earlyWakeMutex_ (the parking
    // thread holds it across wait-slot install and the WAITING publication,
    // so this decision sees one consistent side: either the wait became
    // observable - deliver normally - or it never will for this completion -
    // stage it; the park teardown flush replays it through the normal resume
    // path).
    std::lock_guard<std::mutex> lk(earlyWakeMutex_);
    if (hf->state == CORO_WAITING) {
      becameWaiting = true;
    } else if (hf->state == CORO_RUNNING) {
      RecordEarlyWake(hf, io_context);
    } else if (hf->nativeParkAbandoned) {
      // Late completion for an abandoned native park: the frame stayed
      // pinned in the registry precisely for this arrival. Consume the
      // abandonment (drop the pin) and reject the wake - the finished frame
      // never re-arms its wait. parkedCorosMutex_ nests inside
      // earlyWakeMutex_ here; the inverse order never occurs.
      ReleaseAbandonedPark(hf);
    }
    if (!becameWaiting) {
      LOG_D << "CoroUnblock: early-wake staged hf=" << (void *)hf << " state=" << CoroStateStr(hf->state);
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] unblock-staged hf=%p id=%llu state=%d ctx=%p\n", (void *)hf,
                     (unsigned long long)hf->logCoroId, (int)hf->state, io_context);
      }
      return 1;
    }
  }
  void *pending = hf->coroNativeContext;
  if (pending != nullptr && hf->coroNativeContextWrapped) {
    pending = static_cast<CoroNativeContextEntry *>(pending)->ctx;
  }
  if (pending != io_context) {
    // Pending null = parked via plain CoroBlock (timer / stdin / stdout-lock
    // / wg.wait): those are woken internally with io_context == nullptr, so a
    // module context never matches them. Pending non-null with a different
    // context = a different native module's wait.
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] unblock-reject(foreign) hf=%p id=%llu pending=%p ctx=%p\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, pending, io_context);
    }
    LOG_D << "CoroUnblock: rejected foreign wait hf=" << (void *)hf << " pending=" << pending << " ctx=" << io_context;
    return 1;
  }
  // Single-winner wake: claim the WAITING->READY transition. A concurrent
  // second wake (or a wake racing the slice-end state store) loses the CAS
  // here instead of double-enqueueing the frame.
  if (!hf->TryTransition(CORO_WAITING, CORO_READY)) {
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] unblock-reject(state) hf=%p id=%llu state=%d ctx=%p\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)hf->state.load(std::memory_order_relaxed), io_context);
    }
    LOG_D << "CoroUnblock: rejected non-WAITING hf=" << (void *)hf
          << " state=" << hf->state.load(std::memory_order_relaxed);
    return 1;
  }
  {
    // Unwrap + publish under the parked-coros registry lock: WakeCorosParkedOn
    // reads (wrapped, coroNativeContext / entry->ctx) pairs under the same
    // lock to find frames parked on a module context - without the lock a
    // close-path scan could see wrapped=true against an entry this unwrap
    // just deleted and dereference freed memory. Uncontended on the wake
    // path; no lock below is ever taken while holding it.
    std::lock_guard<std::mutex> parkLock(parkedCorosMutex_);
    if (hf->coroNativeContextWrapped && hf->coroNativeContext != nullptr) {
      auto *entry = static_cast<CoroNativeContextEntry *>(hf->coroNativeContext);
      delete entry;
      hf->coroNativeContextWrapped = false;
    }
    hf->coroNativeContext = io_context;
  }
  // Dekker-style wakeup handoff with the parking thread's teardown flush
  // (slice end clears parkTeardown, then takes deferredWake): publish the
  // deferred flag BEFORE reading parkTeardown, then consume the flag to own
  // the enqueue. The old check-then-store let a preempted waker fall into
  // the flush window: the parking thread finished its flush with an empty
  // flag and the wakeup was lost, leaving wg.wait() parked forever.
  hf->deferredWake.store(true, std::memory_order_seq_cst);
  if (hf->parkTeardown.load(std::memory_order_seq_cst)) {
    // The parking thread is still saving this coroutine's stack (its slice
    // end has not completed). Its teardown flush owns the enqueue; the flag
    // stays published for it to consume.
    return 0;
  }
  if (hf->isGenerator) {
    // Generators are driven step-by-step by next()/for-in on their driving
    // thread (DriveGeneratorStep pumps the event loop while the body is
    // parked on I/O). Scheduling a generator would let a worker run its
    // slices concurrently with the driver - state must flip to READY only;
    // the driver's loop picks it up on its next slice. Consume the published
    // flag so no teardown flush enqueues the generator behind the driver's
    // back.
    hf->deferredWake.store(false, std::memory_order_seq_cst);
    return 0;
  }
  if (!hf->deferredWake.exchange(false, std::memory_order_seq_cst)) {
    // The parking thread's flush consumed the flag and owns the enqueue.
    return 0;
  }
  EnqueueRunnable(hf);
  return 0;
}

// Cancellation wakeup: force a WAITING coroutine back to READY regardless of
// its pending wait context. Unlike CoroUnblock (which delivers only to a
// matching pending wait - the single wait slot must not be hijacked by a
// foreign completion), cancellation is not an I/O completion: the parked
// operation is being abandoned. The native context stays intact (exit-time
// cleanup still runs), and the abandoned operation's late completion is
// rejected by CoroUnblock's matching rule because the coroutine is no longer
// WAITING. The CancelledError is injected at the coroutine's next dispatch.
void VM::CoroForceWake(HeapFrame *hf) {
  if (hf == nullptr) {
    return;
  }
  // Claim WAITING->READY atomically: a frame that is mid-slice on another
  // thread (RUNNING), already runnable, or finished must not be resurrected
  // to READY - forcing it would let a second runner enter the live frame.
  // The cancelRequested flag set by the caller is delivered at the coroutine's
  // next dispatch regardless (slice start / blocking-call entry), so a lost
  // force here never loses the cancellation.
  if (!hf->TryTransition(CORO_WAITING, CORO_READY)) {
    return;
  }
  // Same Dekker handoff as CoroUnblock: publish before reading parkTeardown,
  // then consume the flag to own the single enqueue.
  hf->deferredWake.store(true, std::memory_order_seq_cst);
  if (hf->parkTeardown.load(std::memory_order_seq_cst)) {
    // Parking thread still saving its stack; its flush owns the enqueue.
    return;
  }
  if (hf->deferredWake.exchange(false, std::memory_order_seq_cst)) {
    EnqueueRunnable(hf);
  }
}

// ===================== M:N parallel runtime (AL_CO_MN / AL_CO_MAXPROCS) =====================
//
// One shared heap, N worker threads executing coroutine slices, the main
// thread as coordinator (event-loop pumps, I/O completion callbacks) and
// worker 0. All completions keep happening on the main thread exactly as in
// the single-worker runtime, so worker threads only ever touch the heap from
// inside RunCoroSlice (atomic refcounts + thread-safe slab from the GC
// foundation work) and the mutex-guarded sync primitives.

void VM::MnConfigure() {
  const char *mnEnv = std::getenv("AL_CO_MN");
  mnEnabled_ = (mnEnv == nullptr) || (std::atoi(mnEnv) != 0);
  const char *procsEnv = std::getenv("AL_CO_MAXPROCS");
  int procs;
  if (procsEnv == nullptr || std::atoi(procsEnv) == 0) {
    // Default (unset or 0): hardware count - the parallel runtime is fully
    // on. Problems it exposes are fixed, never masked by a smaller default.
    unsigned hw = std::thread::hardware_concurrency();
    procs = hw == 0 ? 1 : static_cast<int>(hw);
  } else {
    procs = std::atoi(procsEnv);
  }
  if (procs < 1) {
    procs = 1;
  }
  if (procs > 64) {
    procs = 64;
  }
  mnWorkers_ = procs;
  mnParallel_ = mnEnabled_ && mnWorkers_ > 1;
  const char *stressEnv = std::getenv("AL_CO_SCHED_STRESS");
  mnStress_ = mnEnabled_ && stressEnv != nullptr && std::string_view(stressEnv) == "on";
  // The safepoint scheduler exists in EVERY mode (single worker included):
  // the GC barrier quorum needs it as soon as any non-executor thread
  // executes ALang (module-API hosts on their own threads), and a unified
  // barrier path gives the single-worker runtime the same GC semantics the
  // whole suite already runs under in the parallel round. Scheduling
  // ROUTING stays gated on mnParallel_ (EnqueueRunnable, queue retake,
  // DrainPendingWakes): a single-worker run never populates the scheduler
  // queues, so totalWorkers == 1 (main alone) is the whole quorum.
  sched_ = new CoroScheduler();
  if (mnParallel_) {
    sched_->totalWorkers = mnWorkers_;  // main thread (id 0) + spawned workers
    sched_->localQueues.resize(static_cast<size_t>(mnWorkers_));
  } else {
    sched_->totalWorkers = 1;  // main alone: no workers are spawned
  }
  // The main thread owns localQueues[0] (its executor is never registered in
  // sched_->execs - workers only): tag it for the SysMon's retake scan.
  execCtx_->schedWorkerId = 0;
}

void VM::MnStartWorkers() {
  if (!mnParallel_) {
    return;
  }
  // The stdout writability watcher is NOT pre-registered here: fd 1 is always
  // writable on a terminal, and a persistent watch re-fires the callback on
  // every poll pass. It is registered lazily by the first EAGAIN park (posted
  // to this loop thread - worker threads must not mutate the loop's fd set)
  // and unregistered again once the last parked writer drains.
  // The main thread's executor is registered by RunCoroUntilDone's first
  // loop iteration (RegisteredExecs must see it for GC roots).
  for (int i = 1; i < mnWorkers_; ++i) {
    mnThreads_.emplace_back([this]() { this->MnWorkerLoop(); });
  }
}

void VM::MnShutdownWorkers(bool drain) {
  if (sched_ == nullptr) {
    return;
  }
  // Stop sysmon BEFORE tearing the scheduler down: its poll loop reads
  // vm_->sched_ (retake scan, GC nudge) and the delete below would leave it
  // walking freed memory. Stopping here is idempotent with ~VM's stop.
  sysmon_.Stop();
  {
    std::lock_guard<std::mutex> lock(sched_->mu);
    sched_->shutdown = true;
    // drain=false (fatal exit paths): workers stop at the next slice boundary
    // without waiting for the queues to empty - a coroutine that requeues
    // itself forever would otherwise keep them non-empty and hang the join.
    sched_->drainOnShutdown = drain;
    // Abandon any pending safepoint request: at exit the heap is about to be
    // released wholesale, and a barrier that can no longer reach its
    // quorum (the coordinator is shutting down) would park the workers
    // forever waiting for a collection that never runs. A fired-but-
    // unclaimed quorum handoff dies with it - no parked executor may wake
    // into a collection the coordinator is tearing down. Runs in every
    // mode (single worker included): pool-exec members parked at the
    // barrier are released by the same notify.
    sched_->gcRequested = false;
    sched_->gcPendingFlag_.store(false, std::memory_order_release);
    sched_->quorumReached = false;
  }
  sched_->cv.notify_all();
  sched_->gcCv.notify_all();
  if (!mnThreads_.empty()) {
    for (auto &t : mnThreads_) {
      t.join();
    }
    mnThreads_.clear();
    mnParallel_ = false;
  }
  // Freeing the scheduler here is safe: sysmon is stopped above, and the
  // module-API host contract (the same one poolExecs_ teardown relies on)
  // guarantees no host thread executes ALang past Run()'s return, so no
  // pool quorum member can be mid-join/leave racing this delete.
  delete sched_;
  sched_ = nullptr;
}

bool VM::MnContainsRunnable(HeapFrame *hf) const {
  if (sched_ == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(sched_->mu);
  if (std::find(sched_->globalQueue.begin(), sched_->globalQueue.end(), hf) != sched_->globalQueue.end()) {
    return true;
  }
  for (const auto &dq : sched_->localQueues) {
    if (std::find(dq.begin(), dq.end(), hf) != dq.end()) {
      return true;
    }
  }
  return false;
}

// Atomically remove hf from every scheduler queue. Under the scheduler lock,
// so the pop is single-winner: either this thread pulled it or a worker
// already owns it. The popped frame's slice ownership is claimed inside
// RunCoroSlice (READY/SUSPENDED -> RUNNING) - the caller just runs it and
// the claim arbitrates against any concurrent runner.
bool VM::MnPullIfQueued(HeapFrame *hf) {
  if (sched_ == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(sched_->mu);
  {
    auto &g = sched_->globalQueue;
    auto it = std::find(g.begin(), g.end(), hf);
    if (it != g.end()) {
      g.erase(it);
      return true;
    }
  }
  for (auto &dq : sched_->localQueues) {
    auto it = std::find(dq.begin(), dq.end(), hf);
    if (it != dq.end()) {
      dq.erase(it);
      return true;
    }
  }
  return false;
}

// Attemptable check for an unqueued coroutine (assist loop path): two waiters
// of the same target can both observe it SUSPENDED and unqueued; both then
// call RunCoroSlice, whose in-slice claim (READY/SUSPENDED -> RUNNING)
// arbitrates - exactly one runner wins the slice and the other skips. No
// state transition happens here.
bool VM::MnCoroUnqueued(HeapFrame *hf) {
  if (sched_ == nullptr) {
    return true;
  }
  std::lock_guard<std::mutex> lock(sched_->mu);
  return !sched_->IsQueued(hf);
}

void VM::SignalAllWorkersPreempt() {
#ifndef _WIN32
  for (auto &t : mnThreads_) {
    pthread_kill(t.native_handle(), SIGURG);
  }
  // The VM thread runs the coordinator pump and main-code dispatch: a wedge
  // there is preemptible through the same flag.
  pthread_kill(vmPthread_, SIGURG);
#endif
}

// Result-wait park: state WAITING + pc rewind WITHOUT touching the wait slot
// (coroNativeContext belongs to an enclosing native call when the waiter is
// parked mid-native, e.g. http.serve waiting for its handler child).
void VM::MnParkForResult(HeapFrame *self) {
  self->retryPc = E().frame_->pc - 1;
  self->parkTeardown.store(true, std::memory_order_seq_cst);
  self->ForceState(CORO_WAITING);
  // Cancel-window re-check (same contract as CoroBlock): a cancel that set
  // the flag while this coroutine was RUNNING must interrupt this park, not
  // wait for the observed coroutine to complete on its own.
  if (self->cancelRequested.load(std::memory_order_acquire)) {
    CoroForceWake(self);
  }
  E().coroYieldRequested_ = true;
  E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
  E().frame_->pc = E().ip_ - E().frame_->instsBase;
  throw CoroParkedSignal();
}

// Acquire-side completion check for cross-thread coroutine completion: the
// worker publishes the result slot then reaches FinishCoro's mutex release;
// taking the same mutex here orders the observer's result read after the
// worker's writes (plain enum/Slot reads otherwise race on ARM64).
// Move worker-published wakeups into readyQueue_. Coordinator thread only:
// workers push pendingWakes_ under its mutex; every readyQueue_ scan on the
// coordinator drains first, so a staged wakeup is never left behind.
void VM::DrainPendingWakes() {
  if (!mnParallel_) {
    return;
  }
  std::lock_guard<std::mutex> lock(pendingWakesMutex_);
  if (pendingWakes_.empty()) {
    return;
  }
  for (HeapFrame *hf : pendingWakes_) {
    if (std::find(readyQueue_.begin(), readyQueue_.end(), hf) == readyQueue_.end()) {
      readyQueue_.push_back(hf);
    }
  }
  pendingWakes_.clear();
}

// Stage a completion whose target has not published its wait yet. Called from
// CoroUnblock's reject path with earlyWakeMutex_ held by the caller. The
// frame is pinned (GcRef): the entry can outlive the slice that staged it
// (the target may complete or fault without re-parking), and the slice-end
// replay matches by frame identity - an unpinned entry would dangle once
// the frame is freed and could alias a slab-reused frame.
void VM::RecordEarlyWake(HeapFrame *hf, void *ioContext) {
  GcRef(reinterpret_cast<GcHeader *>(hf));
  earlyWakes_.emplace_back(hf, ioContext);
}

// Drop every staged early wake for hf and release its pin. Called from the
// DONE paths of RunCoroSlice: the finished frame never re-arms its wait
// slot, so a staged completion can never pair with a future park of this
// frame (and its pin must not pin the frame forever).
void VM::SweepEarlyWakes(HeapFrame *hf) {
  bool droppedAny = false;
  {
    std::lock_guard<std::mutex> lock(earlyWakeMutex_);
    for (size_t i = 0; i < earlyWakes_.size();) {
      if (earlyWakes_[i].first == hf) {
        earlyWakes_[i] = earlyWakes_.back();
        earlyWakes_.pop_back();
        GcUnref(reinterpret_cast<GcHeader *>(hf));
        droppedAny = true;
      } else {
        ++i;
      }
    }
  }
  // A dropped staged entry WAS the module's (single) late completion for an
  // abandoned park: nobody else will arrive to consume the abandonment, so
  // release its registry pin here.
  if (droppedAny && hf->nativeParkAbandoned) {
    ReleaseAbandonedPark(hf);
  }
}

bool VM::MnIsDone(HeapFrame *hf) {
  if (!mnParallel_) {
    return hf->state == CORO_DONE;
  }
  std::lock_guard<std::mutex> lock(sched_->mu);
  return hf->state == CORO_DONE;
}

void VM::EnqueueRunnable(HeapFrame *hf) {
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE %lld] enqueue hf=%p id=%llu state=%d parallel=%d owned=%d from=%p\n",
                 (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now().time_since_epoch())
                               .count() %
                             1000000),
                 (void *)hf, (unsigned long long)hf->logCoroId, (int)hf->state, (int)mnParallel_, (int)hf->schedOwned,
                 AL_RETURN_ADDRESS());
  }
  // Park-teardown deferral: a frame whose stack is still being saved by a
  // park teardown (parkTeardown set, the park already published WAITING and
  // a waker may have flipped it READY) must not be queued yet - a popper
  // would win the READY->RUNNING claim and enter with an empty hf->stack
  // (double-run). Publish the deferred flag and let the teardown flush -
  // which runs after the stack swap-back - own the push. The seq_cst
  // store-then-load pairs with the flush's clear-then-exchange: whichever
  // side runs second observes the other, so the enqueue is neither lost
  // nor duplicated. This is the same handshake CoroUnblock performs
  // inline; centralizing it here closes the remaining enqueue paths
  // (result-wait wakeups, the worker post-slice re-enqueue) that raced
  // the teardown window.
  hf->deferredWake.store(true, std::memory_order_seq_cst);
  if (hf->parkTeardown.load(std::memory_order_seq_cst)) {
    return;
  }
  if (!hf->deferredWake.exchange(false, std::memory_order_seq_cst)) {
    // The parking thread's flush consumed the flag and owns the enqueue.
    return;
  }
  if (mnParallel_ && hf->schedOwned) {
    sched_->Enqueue(hf);
  } else if (mnParallel_) {
    // Main-owned coroutine woken from a worker thread: stage the wakeup under
    // pendingWakesMutex_ instead of pushing readyQueue_ directly (coordinator
    // territory, read/iterated on the main thread). The coordinator merges
    // staged wakeups before every readyQueue_ scan (DrainPendingWakes), and
    // the event-loop kick below makes a blocked coordinator re-check promptly.
    bool needKick = true;
    {
      std::lock_guard<std::mutex> lock(pendingWakesMutex_);
      if (std::find(pendingWakes_.begin(), pendingWakes_.end(), hf) == pendingWakes_.end()) {
        pendingWakes_.push_back(hf);
      } else {
        needKick = false;
      }
    }
    if (needKick && eventLoop_ != nullptr) {
      // Stop the loop (not just process posts): the coordinator's blocking
      // RunEventLoop only returns on StopEventLoop, and the loop-top re-check
      // is what picks the freshly enqueued coroutine up.
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE %lld] kick-eventloop hf=%p id=%llu\n",
                     (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count() %
                                 1000000),
                     (void *)hf, (unsigned long long)hf->logCoroId);
      }
      LangEventLoopPostCallback(
        eventLoop_, [](void *ctx) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
    } else if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] kick-SKIPPED hf=%p id=%llu needKick=%d loop=%p\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)needKick, (void *)eventLoop_);
    }
  } else {
    // Main-owned coroutines (mainCoro, exit-handler ephemerals, and anything
    // spawned before the scheduler started) stay on the main thread's queue.
    // A worker doing the enqueueing must nudge the coordinator: main may be
    // blocked in the event loop with no watcher armed (e.g. parked on
    // waitGroup.wait()), and a bare readyQueue_ push would never wake it.
    // Single-threaded runtime: no concurrent access, push directly.
    if (std::find(readyQueue_.begin(), readyQueue_.end(), hf) == readyQueue_.end()) {
      readyQueue_.push_back(hf);
    }
    // Pump-window kick: the push may come from an event-loop callback (timer
    // or native completion resuming a coroutine) running on the coordinator
    // thread while it waits INSIDE RunEventLoop. The loop only returns on a
    // stop, so without a kick the READY coroutine stays undriven until the
    // next unrelated event (undriven waitAll worker at AL_CO_MAXPROCS=1).
    if (coordinatorPumping_.load(std::memory_order_acquire) && eventLoop_ != nullptr) {
      lang::StopEventLoop(eventLoop_);
    }
  }
}

void VM::MarkUnobservedFault(HeapFrame *hf) {
  // Idempotent: the same fault is now classified on several completion
  // paths (the slice-end pump-contain classify and the unified DONE
  // bookkeeping) - without this guard the counter double-increments and
  // the deferred fatal misattributes or loses the fault.
  if (hf->faultCountedUnobserved) {
    return;
  }
  // Unobserved fault accounting: nobody holds an observation on this
  // coroutine. The legacy contract kills the process at the next scheduling
  // point; under parallel timing the observer may register a moment later
  // (its try block still catching the delivery), so the fatal is DEFERRED:
  // record it and let Run() report + exit(1) at the end of a
  // normally-completing program. Observed faults are delivered catchable at
  // the observer instead.
  unobservedFault_.store(true, std::memory_order_release);
  unobservedFaultCount_.fetch_add(1, std::memory_order_acq_rel);
  hf->faultCountedUnobserved = true;
  if (unobservedFaultCount_.load(std::memory_order_acquire) == 1) {
    std::lock_guard<std::mutex> lock(unobservedFaultMu_);
    unobservedFaultFile_ = !hf->faultFilename.empty() ? hf->faultFilename : filename();
    unobservedFaultLine_ = hf->faultLineno;
    unobservedFaultCol_ = hf->faultColStart;
    unobservedFaultClass_ = !hf->faultClassName.empty() ? hf->faultClassName : "RuntimeError";
    std::string msg = hf->faultMessage;
    const std::string kCoroPrefix = "unhandled exception in coroutine: ";
    if (msg.compare(0, kCoroPrefix.size(), kCoroPrefix) == 0) {
      msg = msg.substr(kCoroPrefix.size());
    }
    unobservedFaultMsg_ = msg;
  }
  // Eager surface: the deferred fatal only fires when Run() completes
  // normally, but a fault that starves its observers wedges the process and
  // dies to the watchdog abort instead - that path bypasses the exit report
  // entirely. Print one line per newly-marked frame in the top-level error
  // format so the fault site is visible immediately, whether the process
  // later recovers (an observer registers and consumes the fault) or aborts.
  {
    const std::string &fname = !hf->faultFilename.empty() ? hf->faultFilename : filename();
    const std::string &cls = !hf->faultClassName.empty() ? hf->faultClassName : "RuntimeError";
    std::fprintf(stderr, "%s:%lld:%d: %s: %s\n", fname.c_str(), static_cast<long long>(hf->faultLineno),
                 hf->faultColStart, cls.c_str(), hf->faultMessage.c_str());
    std::fflush(stderr);
  }
}

std::string VM::FormatUnobservedFaults() {
  std::lock_guard<std::mutex> lock(unobservedFaultMu_);
  if (!unobservedFault_.load(std::memory_order_acquire)) {
    return "";
  }
  std::string out =
    "  Unobserved coroutine faults: " + std::to_string(unobservedFaultCount_.load(std::memory_order_acquire)) + "\n";
  out += "    " + unobservedFaultClass_ + ": " + unobservedFaultMsg_ + "  (" + unobservedFaultFile_ + ":" +
         std::to_string(unobservedFaultLine_) + ":" + std::to_string(unobservedFaultCol_) + ")\n";
  return out;
}

void VM::StdoutTeardown(HeapFrame *hf) {
  if (hf == nullptr) {
    return;
  }
  // A coro that dies while parked on a full stdout buffer (cancelled /
  // faulted before its write resumed) must not leave its registry entry
  // behind: the writability callback skips entries whose write state is
  // gone, so a stale entry keeps the level-triggered watch alive on an
  // always-writable pty and the drain loop starves the whole scheduler.
  // Same cleanup contract as ChannelSelectTeardown/WgWaitTeardown.
  EraseStdoutBlockedCoro(hf);
  if (stdoutWriteOwner_.load(std::memory_order_acquire) == hf) {
    // The owner keeps the stream across an EAGAIN park; a dying owner must
    // hand it back or every future writer parks on a dead owner forever.
    ReleaseStdoutOwnership(hf);
  }
}

// Primitive-state teardown WITHOUT the ownership bookkeeping: the same
// disposal list FinishCoro runs, but no finishBookkeeping mark, no
// resultWaiter wake, no registry prune and no queue-reference GcUnref. Used
// by the classify-rethrow path: the observer receives the fault by
// unwinding out of the drive loop, which skips the normal post-drive
// completion path - the teardowns must run NOW (a DONE frame still holding
// park states would stall everything waiting on its death), but the
// OWNERSHIP releases must NOT: the frame is typically still queued, and the
// queue entry keeps its reference until the sweep's FinishCoro pops it.
// Consuming that reference early left a queued entry whose frame could be
// freed (or re-sliced with a cleared stack) - heap corruption. Every
// disposal here is idempotent, so the sweep's FinishCoro re-running them is
// a no-op.
void VM::FinishCoroTeardownOnly(HeapFrame *hf) {
  ChannelSelectTeardown(hf);
  WgWaitTeardown(hf);
  StdoutTeardown(hf);
  WaitAnyParkTeardown(hf);
  ChannelDetachParked(hf);
  MutexDetachParked(hf);
  WgDetachParked(hf);
  EraseStdinBlockedCoro(hf);
  DetachResultWait(hf);
}

void VM::FinishCoro(HeapFrame *hf) {
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] finish-coro hf=%p id=%llu faulted=%d msg=%.80s resultType=%d\n", (void *)hf,
                 (unsigned long long)hf->logCoroId, (int)hf->faulted, hf->faultMessage.c_str(), (int)hf->result.Type());
  }
  // Exactly-once: the frame can complete on several paths (worker pop,
  // assist drive, the legacy readyQueue_ sweeps) and any of them may call
  // this; the ownership GcUnref and the unobserved-fault accounting must
  // not repeat.
  if (hf->finishBookkeeping.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  // A coroutine that faulted (or was cancelled) while parked in a
  // channelSelect never resumes the instruction: dispose its poll-timer
  // state here so the timer and its heap context do not outlive the frame.
  // Same disposal for a wg.wait(timeout) timer armed by the dead frame, and
  // for the stdout park registry (a cancelled stdout writer must not wedge
  // the writability watch).
  ChannelSelectTeardown(hf);
  WgWaitTeardown(hf);
  StdoutTeardown(hf);
  WaitAnyParkTeardown(hf);
  // The dead frame must not hold waiter entries in any primitive: a
  // handoff to a dead waiter silently loses the value (its wake is
  // rejected), and a stale mutex/wg waiter jams the queue. The park paths
  // normally erase their own entry on re-dispatch; this covers the windows
  // where the frame dies with an entry still registered.
  ChannelDetachParked(hf);
  MutexDetachParked(hf);
  WgDetachParked(hf);
  // Same contract for the stdin registry: a dead reader's entry would
  // CoroUnblock freed memory (or a slab-reused frame) at the next
  // feedInput/StdinReadyCallback.
  EraseStdinBlockedCoro(hf);
  // A frame that dies while parked as a result observer (MnWaitForResult)
  // leaves a stale registration plus a pin on its target: deregister both
  // or the pin keeps the target's refcount elevated forever.
  DetachResultWait(hf);
  PruneParkedNativeCoros();
  hf->retainedClosure = Slot();
  // Result-wait observers register in resultWaiters under BOTH runtimes
  // (the waitAny worker park is runtime-agnostic): drain and wake them.
  // The parallel runtime mutates the lists under the scheduler lock; the
  // single-worker runtime is single-threaded and needs no lock - skipping
  // the drain there stranded a parked observer whose target completed
  // (nothing else re-dispatches a WAITING frame with no driver).
  std::vector<HeapFrame *> waiters;
  if (sched_ != nullptr) {
    std::lock_guard<std::mutex> lock(sched_->mu);
    waiters = hf->resultWaiters;
    hf->resultWaiters.clear();
  } else {
    waiters = hf->resultWaiters;
    hf->resultWaiters.clear();
  }
  if (hf->faulted && waiters.empty() && !hf->scopeObserved.load(std::memory_order_acquire) &&
      !hf->faultExemptUnobserved) {
    MarkUnobservedFault(hf);
  }
  // Direct wake (no CoroUnblock context matching): these waiters parked via
  // MnParkForResult, which preserves their enclosing native wait slot -
  // a context-matched wake would be rejected as foreign and strand them.
  for (auto *waiter : waiters) {
    if (!waiter->TryTransition(CORO_WAITING, CORO_READY)) {
      continue;
    }
    EnqueueRunnable(waiter);
  }
  GcUnref(reinterpret_cast<GcHeader *>(hf));
}

void VM::MnWorkerLoop() {
  // Alternate signal stack for this worker: sigaltstack is a per-thread
  // property, and a stack-overflow fault on a worker must still reach the
  // crash forensics (SA_ONSTACK handlers run on the registered alt stack).
  lang::RegisterSignalAltStack();
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] worker-loop enter tid=%s\n", GetTidStr().c_str());
  }
  auto *exec = new VMExec();
  BindExec(exec);
  int workerId = -1;
  uint64_t popTick = 0;
  std::atomic<int> phase{0};
  {
    std::lock_guard<std::mutex> lock(sched_->mu);
    workerId = static_cast<int>(sched_->execs.size());
    exec->schedWorkerId = workerId;
    sched_->execs.push_back(exec);
  }
  {
    std::lock_guard<std::mutex> pl(sched_->phaseMutex_);
    while (static_cast<int>(sched_->workerPhase_.size()) < workerId) {
      sched_->workerPhase_.push_back(nullptr);
    }
    if (workerId == static_cast<int>(sched_->workerPhase_.size())) {
      sched_->workerPhase_.push_back(&phase);
    }
  }
  for (;;) {
    MnEnterSafepointIfRequested();
    HeapFrame *hf = nullptr;
    bool finishPopped = false;
    {
      std::unique_lock<std::mutex> lock(sched_->mu);
      if (sched_->shutdown && (!sched_->drainOnShutdown || sched_->AllQueuesEmpty())) {
        break;
      }
      hf = sched_->PopFor(workerId, popTick);
      ++popTick;
      if (hf == nullptr) {
        ++sched_->idleCount;
        phase.store(0, std::memory_order_relaxed);
        sched_->cv.wait(lock, [this] { return sched_->shutdown || !sched_->AllQueuesEmpty() || sched_->gcRequested; });
        phase.store(4, std::memory_order_relaxed);
        --sched_->idleCount;
        if (sched_->shutdown && (!sched_->drainOnShutdown || sched_->AllQueuesEmpty())) {
          break;
        }
        if (sched_->AllQueuesEmpty()) {
          continue;  // woken for a safepoint request
        }
        hf = sched_->PopFor(workerId, popTick);
        ++popTick;
        if (hf == nullptr) {
          continue;
        }
      }
      // Queue hygiene: stale entries for a coroutine that is already owned
      // (RUNNING) or parked again (WAITING) are dropped here - its runner or
      // wakeup path will re-enqueue it. Ownership itself is claimed inside
      // RunCoroSlice (READY/SUSPENDED -> RUNNING CAS), which arbitrates when
      // a duplicate queue entry let two workers pull the same frame: exactly
      // one wins the slice, the loser just drops the entry. DONE entries are
      // finished OUTSIDE the lock (FinishCoro takes sched_->mu).
      if (hf->state == CORO_DONE) {
        finishPopped = true;
      } else if (hf->state == CORO_RUNNING || hf->state == CORO_WAITING ||
                 hf->parkTeardown.load(std::memory_order_seq_cst)) {
        // Mid-park-teardown frames (a waker may have flipped them READY
        // while the parking thread still holds their stack) are dropped
        // here too: the teardown flush re-enqueues them after the stack
        // swap-back. EnqueueRunnable's deferral keeps fresh entries out;
        // this drop covers any stale entry enqueued before that gate.
        if (CoroTraceEnabled()) {
          std::fprintf(stderr, "[COROTRACE] pop-drop hf=%p id=%llu state=%d\n", (void *)hf,
                       (unsigned long long)hf->logCoroId, (int)hf->state);
        }
        hf = nullptr;
      }
    }
    if (finishPopped) {
      FinishCoro(hf);
      continue;
    }
    if (hf == nullptr) {
      continue;
    }
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE %lld] worker-run hf=%p id=%llu state=%d\n",
                   (long long)(std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count() %
                               1000000),
                   (void *)hf, (unsigned long long)hf->logCoroId, (int)hf->state);
    }
    phase.store(4, std::memory_order_relaxed);
    // Worker-busy census: covers the pop-run-post-slice window. The
    // quiescence deadlock check reads it because a frame between the slice
    // end and its re-enqueue is invisible to every queue scan yet may still
    // act as a waker.
    mnWorkersBusy_.fetch_add(1, std::memory_order_acq_rel);
    {
      // Worker top-level slice: no observer exists on this thread, so faults
      // take the sliceNoObserver containment inside RunCoroSlice. The guard
      // (not a bare flag set/clear) keeps the marker exception-safe: a slice
      // that escapes via a non-contained unwind must not leave the marker
      // set for the next popped frame.
      SliceFaultClassifyGuard classifyGuard(E(), nullptr, true);
      RunCoroSlice(hf, StressSliceSize());
    }
    // Stress scheduling: slices are shrunk (see StressSliceSize) and each is
    // followed by a forced worker hand-off, so coroutines migrate threads at
    // every opportunity and race windows widen far beyond production timing
    // (repro amplifier for low-probability M:N races: AL_CO_SCHED_STRESS=on
    // turns "1 failure in 100 runs" into "failure on most runs of the same
    // test").
    if (mnStress_) {
      std::this_thread::yield();
    }
    phase.store(0, std::memory_order_relaxed);
    // A frame whose in-slice claim was lost (another runner took it between
    // our pop and the claim) is still RUNNING on its owner thread: leave
    // affinity and scheduling of it to that owner.
    if (hf->state != CORO_RUNNING) {
      hf->lastRunner.store(workerId, std::memory_order_relaxed);
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] post-slice hf=%p id=%llu state=%d\n", (void *)hf,
                     (unsigned long long)hf->logCoroId, (int)hf->state);
      }
      if (hf->state == CORO_READY || hf->state == CORO_SUSPENDED) {
        // Route through EnqueueRunnable, never the raw queue push: this
        // re-enqueue can execute arbitrarily late (the worker may have been
        // preempted between the slice return and here), and by then the
        // frame may already be parked again in a LATER slice whose teardown
        // still holds its stack - the state read above then reflects that
        // later cycle. EnqueueRunnable's park-teardown deferral hands the
        // push to that teardown's flush, which runs after the stack
        // swap-back, instead of queueing a frame a popper would claim with
        // an empty stack.
        EnqueueRunnable(hf);
      } else if (hf->state == CORO_DONE) {
        FinishCoro(hf);
      }
    }
    // CORO_WAITING: parked mid-slice; completion re-enqueues via CoroUnblock.
    mnWorkersBusy_.fetch_sub(1, std::memory_order_acq_rel);
  }
  {
    std::lock_guard<std::mutex> lock(sched_->mu);
    for (size_t i = 0; i < sched_->execs.size(); ++i) {
      if (sched_->execs[i] == exec) {
        sched_->execs.erase(sched_->execs.begin() + static_cast<ssize_t>(i));
        break;
      }
    }
  }
  delete exec;
  BindExec(nullptr);
}

// GC safepoint barrier: when a threshold request is pending, every executor
// (workers + main) stops between slices; the last one to arrive runs the
// collection while all others stay parked. Called with no GC references held
// in C++ locals (slice boundaries only).
//
// Pool-thread participants (CallFunctionAndReturn on non-executor threads)
// arrive at the nested dispatch loop's cadence check instead. They count
// into the quorum via poolArrived but NEVER run the collection: GcMarkRoots
// walks coordinator-only structures (readyQueue_, pending wake drains) that
// a pool thread must not touch. When a pool arrival (or a member's leave,
// see PoolQuorumLeave) completes the quorum, quorumReached wakes a parked
// executor which claims the collection under mu.
void VM::MnEnterSafepointIfRequested() {
  if (sched_ == nullptr || !sched_->gcPendingFlag_.load(std::memory_order_acquire)) {
    return;
  }
  // GcGuard active: this thread is inside a C++ region holding unrooted GC
  // temporaries (list/set/dict intrinsic construction, native adapters). The
  // guard only suppresses THIS thread's inline collection - a barrier round
  // runs on another thread and would sweep those temporaries. Defer the
  // arrival: guards are instruction-scoped, so the next cadence check past
  // the region's exit arrives and the barrier wait stays bounded.
  if (GcCollector::DisableDepth() > 0) {
    return;
  }
  // Thread-cache integrity at the barrier: each arriving thread walks its
  // OWN cache chains - the residency neither the shared-freelist walk nor
  // the canary window covers (the FA-class crash faulted exactly there).
  // Bounded (kCacheHighWater per bucket), once per GC round per thread.
  GcCollector::instance().slab().VerifyThreadCaches();
  const bool isPool = E().schedWorkerId < 0;
  std::unique_lock<std::mutex> lock(sched_->mu);
  // Shared collection body: runs mark+sweep with the quiesced-heap window.
  // Called with mu held and the caller's own arrival increment counted in;
  // releases that increment at the end (every barrier waiter still owes its
  // own decrement on wake).
  auto runCollection = [&](void) -> void {
    auto &gc = GcCollector::instance();
    sched_->collecting = true;
    sched_->collectInFlight_.store(1, std::memory_order_relaxed);
    sched_->collectStartMs_.store(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count(),
      std::memory_order_relaxed);
    gc.BeginSweep();
    lock.unlock();
    GcMarkRoots();
    gc.Collect();
    gc.EndSweep();
    sched_->collectInFlight_.store(0, std::memory_order_relaxed);
    sched_->collectCount_.fetch_add(1, std::memory_order_relaxed);
    lock.lock();
    sched_->collecting = false;
    sched_->gcRequested = false;
    sched_->gcPendingFlag_.store(false, std::memory_order_release);
    sched_->quorumReached = false;
    lastGcCompletedMs_ =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
    // Release only the collector's own increment: every barrier waiter
    // still owes one decrement when it wakes (its re-arrive loop keeps
    // that balanced). Resetting the count here went NEGATIVE with the
    // waiters' owed decrements and permanently starved later quorums.
    --sched_->safepointCount;
    lock.unlock();
    sched_->gcCv.notify_all();
  };
  for (;;) {
    if (sched_->collecting) {
      // A collection is in flight: this arrival belongs to the NEXT round.
      // Wait without counting (the collector's own increment still holds
      // the count at totalWorkers - counting here would fire a second
      // concurrent collection and corrupt the heap list).
      sched_->gcCv.wait(lock, [this] { return !sched_->collecting || sched_->shutdown; });
      if (!sched_->gcRequested || sched_->shutdown) {
        return;
      }
      continue;  // new round: arrive normally
    }
    if (!sched_->gcRequested) {
      return;
    }
    if (isPool) {
      ++sched_->poolArrived;
    } else {
      ++sched_->safepointCount;
    }
    const bool quorum = sched_->safepointCount == sched_->totalWorkers && sched_->poolArrived == sched_->poolMembers;
    if (quorum && !isPool) {
      // Last executor in with every pool member parked: run the collection.
      // Mark+sweep see a quiesced heap (every executor is parked, every pool
      // member is parked; native-thread frees are deferred by the collector's
      // sweeping gate; native allocations keep marked=true). The scheduler
      // lock must be RELEASED here: GcMarkRoots itself takes it (registered
      // executors / runnable scan), and every other thread is parked at the
      // barrier, so the quiesced-heap window holds unlocked.
      runCollection();
      return;
    }
    if (quorum && isPool) {
      // This pool arrival completed the quorum but pool threads must not
      // collect: wake a parked executor (the first to wake claims the
      // collection via quorumReached under mu). All executors are already
      // counted in (safepointCount == totalWorkers), so one of them is
      // parked at the barrier wait below or about to enter it - the
      // predicate-form wait cannot miss the handoff.
      sched_->quorumReached = true;
      lock.unlock();
      sched_->gcCv.notify_all();
      lock.lock();
    }
    // Barrier wait: sleep until THIS round completes (gcRequested cleared),
    // the quorum handoff fires (quorumReached - a pool member or a leaving
    // member completed the quorum), or shutdown. The predicate must NOT
    // include !collecting - with a new request pending (gcRequested=true)
    // while collecting=false, that term makes the wait return immediately
    // and the arrival loop spin while holding the scheduler mutex, starving
    // every other thread (observed as a permanent barrier with
    // safepointCount stuck below the quorum).
    sched_->gcCv.wait(lock, [this] { return !sched_->gcRequested || sched_->quorumReached || sched_->shutdown; });
    if (isPool) {
      --sched_->poolArrived;
    } else {
      --sched_->safepointCount;
    }
    if (!sched_->gcRequested || sched_->shutdown) {
      return;
    }
    if (!isPool && sched_->quorumReached && !sched_->collecting) {
      // Claim the handoff: re-count our arrival (decremented above) and run
      // the collection. Exactly one executor wins - quorumReached is tested
      // and cleared under mu; losers fall through to the loop top and park
      // on the collecting gate.
      ++sched_->safepointCount;
      sched_->quorumReached = false;
      runCollection();
      return;
    }
    // A NEW GC request may have arrived while this waiter slept through the
    // previous round's completion: without re-arriving, this thread's stale
    // increment from the old round would pollute the new round's count (the
    // barrier would fire early - with a thread still mid-slice mutating the
    // heap during mark - or never reach its quorum at all). Loop back and
    // enter the new round's barrier cleanly.
    continue;
  }
}

// Pool-exec quorum membership: join at the outermost CallFunctionAndReturn
// on a pool thread, before the call's first heap-touching op. A round
// pending at join time now also waits for this thread's first arrival at
// the dispatch-loop check (instruction 0): the quorum target grew before
// any instruction ran, so the join cannot let an in-flight request collect
// while this thread starts mutating the heap.
void VM::PoolQuorumJoin() {
  if (sched_ == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(sched_->mu);
  ++sched_->poolMembers;
}

// Leave on every exit path of the outermost pool-thread call. The leaving
// thread may COMPLETE the quorum (Go's entersyscall P-handback shape: the
// departing thread's contribution is consumed without it executing another
// instruction). It never collects here - pool threads must not walk the
// coordinator-only structures GcMarkRoots touches - it just wakes a parked
// executor via quorumReached. Collecting rounds are not disturbed: their
// quorum was already consumed, and a leaving member's frames are stable
// (stale-frame tracing keeps them safe through the round).
void VM::PoolQuorumLeave() {
  if (sched_ == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(sched_->mu);
  --sched_->poolMembers;
  if (!sched_->collecting && sched_->gcRequested && !sched_->quorumReached &&
      sched_->safepointCount == sched_->totalWorkers && sched_->poolArrived == sched_->poolMembers) {
    sched_->quorumReached = true;
    sched_->gcCv.notify_all();
  }
}

void VM::HandleGcThreshold() {
  if (sched_ == nullptr) {
    // No scheduler: either the pre-Run() construction phase (constant
    // interning, entry frames - a tiny allocation volume whose objects stay
    // marked-true until the first barrier round roots the reachable ones and
    // reaps the rest), or post-shutdown (MnShutdownWorkers already freed the
    // scheduler mid-teardown; a pool call racing the host's stop window must
    // not collect inline against other in-flight threads). Either way:
    // skip - the safepoint barrier is the only collection path. An inline
    // collect here has no quorum protection and historically deadlocked on
    // the unallocated scheduler in the parallel modes.
    return;
  }
  // Unified barrier path (single worker and parallel alike): the allocating
  // thread only REQUESTS the round; the collection itself runs at the
  // safepoint barrier on an executor (single worker: main arrives at its
  // drive/wait loop tops; parallel: the last executor or the quorum
  // handoff). This is what makes a pool-exec allocation safe in every mode -
  // an inline collect on a pool thread would mark the heap while main is
  // mid-slice. Rate-limit: a low (or 1) GC threshold would otherwise demand
  // a full stop-the-world barrier per allocation; coalescing to one request
  // per interval keeps stress workloads viable while the heap grows
  // proportionally to the allocation rate between GCs.
  auto nowMs =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  {
    std::lock_guard<std::mutex> lock(sched_->mu);
    if (sched_->gcRequested || nowMs - lastGcCompletedMs_ < kMinGcIntervalMs) {
      return;
    }
    sched_->gcRequested = true;
    sched_->gcPendingFlag_.store(true, std::memory_order_release);
  }
  sched_->cv.notify_all();
  sched_->gcCv.notify_all();
  // Bounce the coordinator out of a quiet event-loop pump: a main thread
  // parked inside RunEventLoop with no pending events reaches its next
  // safepoint check only when the pump returns. The stop-fd write is
  // thread-safe (the same mechanism posted completions use) and bounds the
  // quorum delay that a pool allocation requesting the barrier - or a
  // request racing a quiet pump - would otherwise suffer.
  if (eventLoop_ != nullptr) {
    lang::StopEventLoop(eventLoop_);
  }
}

const std::vector<VMExec *> &VM::RegisteredExecs() {
  // Returns a snapshot under the scheduler lock; callers must treat it as
  // read-only (valid until the next scheduler lock acquisition).
  execSnapshot_.clear();
  if (sched_ != nullptr) {
    std::lock_guard<std::mutex> lock(sched_->mu);
    execSnapshot_ = sched_->execs;
  }
  return execSnapshot_;
}

// Worker-side bounded wait: park the calling coroutine until hf reaches
// CORO_DONE (registered as a result waiter), or the deadline passes. The
// park uses the standard CoroBlock protocol (rewind + re-dispatch of the
// observing instruction) and a CoroParkedSignal unwind out of the slice.
// Release the observer pin this coroutine holds on hf. Called after the
// observer has read the result/fault (the target may legitimately be freed
// by its own GcUnref at that point - the pin was the last reference).
void VM::ReleaseResultPin(HeapFrame *self, HeapFrame *hf) {
  if (self == nullptr || hf == nullptr || self->resultPinFor != hf) {
    return;
  }
  self->resultPinFor = nullptr;
  GcUnref(reinterpret_cast<GcHeader *>(hf));
}

// Cancel/DONE bookkeeping for a frame that dies while parked as a result
// observer: its target's waiter entry is stale (the wake would be rejected
// against a DONE frame) and the resultPinFor reference would keep the
// target's refcount elevated forever.
void VM::DetachResultWait(HeapFrame *hf) {
  HeapFrame *target = hf->resultPinFor;
  if (target == nullptr) {
    return;
  }
  if (sched_ != nullptr) {
    std::lock_guard<std::mutex> lock(sched_->mu);
    target->resultWaiters.erase(std::remove(target->resultWaiters.begin(), target->resultWaiters.end(), hf),
                                target->resultWaiters.end());
  }
  ReleaseResultPin(hf, target);
}

// Timeout path: leave the wait queue and drop the pin before throwing, so a
// timed-out observer never pins (or is woken as) a stale waiter.
void VM::AbandonResultWait(HeapFrame *self, HeapFrame *hf) {
  if (self == nullptr || hf == nullptr || sched_ == nullptr) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(sched_->mu);
    auto &w = hf->resultWaiters;
    for (size_t i = 0; i < w.size(); ++i) {
      if (w[i] == self) {
        w.erase(w.begin() + static_cast<ssize_t>(i));
        break;
      }
    }
  }
  if (self->resultPinFor == hf) {
    self->resultPinFor = nullptr;
    GcUnref(reinterpret_cast<GcHeader *>(hf));
  }
}

void VM::MnWaitForResult(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline) {
  HeapFrame *self = E().currentCoro_;
  if (self == nullptr || self == hf || !mnParallel_) {
    return;
  }
  if (deadline != nullptr && std::chrono::steady_clock::now() >= *deadline) {
    AbandonResultWait(self, hf);
    throw TimeoutError("wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  if (hf->state != CORO_DONE) {
    {
      std::lock_guard<std::mutex> lock(sched_->mu);
      // Re-check under the lock: the target may have finished between the
      // caller's state read and here. Registering AND pinning happen under
      // the same lock as FinishCoro's waiter drain, so the target cannot
      // complete-and-free between registration and park.
      if (hf->state != CORO_DONE) {
        // Wait-cycle detection: resultPinFor links each parked observer to
        // its target. Meeting ourselves while walking the target's chain
        // means a mutual/loop wait - every member would park forever with
        // no runner left (silent hang). Surface it as a catchable error.
        // The hop bound also guards against walking a pre-existing cycle
        // this park is not part of.
        {
          HeapFrame *x = hf->resultPinFor;
          int hops = 0;
          while (x != nullptr && hops < 128) {
            if (x == self) {
              RuntimeError cycleError("coroutine wait cycle detected: coroutines are waiting on each other",
                                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                                      GetCurrentColLen());
              // Chain-exempt: the detection error rides the observation
              // chains of every cycle member; the unobserved-fault
              // accounting must not fire for any of its echoes.
              cycleError.setCoroFaultRedelivery(true);
              throw cycleError;
            }
            x = x->resultPinFor;
            ++hops;
          }
          if (hops >= 128) {
            RuntimeError deepError("coroutine wait chain too deep (possible wait cycle)", GetCurrentFileName(),
                                   GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            deepError.setCoroFaultRedelivery(true);
            throw deepError;
          }
        }
        hf->resultWaiters.push_back(self);
        if (self->resultPinFor != hf) {
          self->resultPinFor = hf;
          GcRef(reinterpret_cast<GcHeader *>(hf));
        }
      }
    }
    if (hf->state != CORO_DONE) {
      // Park WITHOUT touching coroNativeContext: the waiter may be parked
      // inside an enclosing native call (http.serve) whose resume context
      // must survive the wait. The pc rewind makes the resume re-dispatch
      // the observing instruction.
      MnParkForResult(self);
    } else {
      // Completed in the registration window: drop this call's registration
      // (FinishCoro skipped us as RUNNING) and let the caller observe.
      AbandonResultWait(self, hf);
    }
  }
}

void VM::RegisterBlockingPump(void (*pump)(void *ctx), void *ctx) {
  blockingPumpFunc_ = pump;
  blockingPumpCtx_ = ctx;
}

void VM::InitEventLoop() {
  eventLoop_ = lang::NewEventLoop();
  lang::SetDefaultEventLoop(eventLoop_);
#ifdef _WIN32
  // The loop owned by this VM is the one the resize sweep drains against
  // (see gResizeSweepVm): RunEventLoop always runs on this VM's loop. The
  // registry itself is Windows-only (console resize records do not exist on
  // POSIX - the kernel delivers SIGWINCH directly).
  gResizeSweepVm = this;
#endif
}

void VM::VMBlockingPump(void *ctx) {
  auto *vm = static_cast<VM *>(ctx);
  LOG_D << "VMBlockingPump: entering lang::RunEventLoop";
  if (vm->eventLoop_ != nullptr) {
    vm->coordinatorPumping_.store(true, std::memory_order_release);
    lang::RunEventLoop(vm->eventLoop_);
    vm->coordinatorPumping_.store(false, std::memory_order_release);
  }
  LOG_D << "VMBlockingPump: returned from lang::RunEventLoop";
}

// Trace every frame of a frame stack (vars, operand slots, per-frame name
// maps, saved var snapshots, module object). Shared by the main executor's
// roots and the parallel workers' registered executors. Stale frames above
// the live depth are traced on purpose (see GcMarkRoots section 1).
void VM::TraceFrameStack(GcCollector &gc, std::vector<Frame> &stack) {
  for (size_t i = 0; i < stack.size(); ++i) {
    auto &f = stack[i];
    for (auto &v : f.vars) {
      gc.TraceSlot(v);
    }
    for (auto &s : f.slots) {
      gc.TraceSlot(s);
    }
    if (f.names) {
      for (auto &[_, s] : *f.names) {
        gc.TraceSlot(s);
      }
    }
    if (f.savedVars != nullptr) {
      for (auto &sv : *f.savedVars) {
        gc.TraceSlot(sv);
      }
    }
    if (f.moduleObject != nullptr) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(f.moduleObject));
    }
  }
}

void VM::GcMarkRoots() {
  auto &gc = GcCollector::instance();

  // Clear all marks before tracing. GcNew sets marked=true on every freshly
  // allocated object (a stale guard); without this clear, those objects appear
  // "already marked" to TraceObject (which early-returns on marked objects),
  // so SweepPhase treats them as alive even when unreachable. The net effect
  // was that nothing allocated since the last sweep was freed on the *next*
  // sweep - cycles accumulated across the whole program when only one GC fired
  // (e.g. gc_cycle_basic). With this clear, mark-sweep behaves correctly:
  // only roots reachable from the stack/frames/modules end up marked, and
  // unreachable new objects are freed. C++-local GC temporaries are protected
  // by GcGuard (GC is deferred while a guard is active) or, for the
  // list/set/dict intrinsics, by temporary root registration (traced below);
  // any temporary not covered by either is a latent UAF bug that marked=true
  // was masking.
  gc.ClearAllMarks();

  // 2. Temporary C++-local roots (objects created by the list/set/dict
  //    intrinsics before they are pushed onto the operand stack).
  for (GcHeader *t : gc.TempRoots()) {
    gc.TraceObject(t);
  }

  // 1. All frames in E().frameStack_, not just [0, E().frameDepth_). Frames at
  //    [E().frameDepth_, size()) are stale: PopFrame and exception unwind leave
  //    them in place without clearing their vars/slots. SweepPhase frees
  //    unmarked non-string objects regardless of refcount, so a stale frame
  //    holding the only reference to an object would let the sweep free it
  //    before PushFrame's reset GcUnrefs the slot - a use-after-free. Tracing
  //    all frames (like the HeapFrame trace in gc.cc already does for hf->stack)
  //    keeps stale-frame references marked and safe. Stale slots are released
  //    when the frame is reused (PushFrame clears vars/slots). Never-used
  //    default-constructed frames (empty vars/slots, null pointers) are safe.
  TraceFrameStack(gc, E().frameStack_);

  // 1b. Saved main stack during coroutine execution (GC safety)
  //     Same stale-frame rationale as section 1: trace all frames, not just
  //     [0, coroSavedDepth_).
  if (E().coroSavedStack_ != nullptr) {
    TraceFrameStack(gc, *E().coroSavedStack_);
  }

  // 1c. Parallel-runtime roots: scheduler-owned runnable coroutines and every
  //     registered worker executor's live state. Workers are parked at the
  //     safepoint barrier while this runs, so their frame stacks are stable.
  //     A parked worker's saved main stack (coroSavedStack_) and thrown slot
  //     hold GC references exactly like the main thread's.
  if (sched_ != nullptr) {
    {
      std::lock_guard<std::mutex> lock(sched_->mu);
      for (auto *hf : sched_->globalQueue) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
      }
      for (auto &dq : sched_->localQueues) {
        for (auto *hf : dq) {
          gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
        }
      }
      for (auto *hf : sched_->inFlightDrives_) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
      }
    }
    for (auto *we : RegisteredExecs()) {
      TraceFrameStack(gc, we->frameStack_);
      if (we->coroSavedStack_ != nullptr) {
        TraceFrameStack(gc, *we->coroSavedStack_);
      }
      gc.TraceSlot(we->thrownValue_);
      gc.TraceSlot(we->coroExceptionValue);
      if (we->currentCoro_ != nullptr) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(we->currentCoro_));
      }
    }
    // The main thread's executor (execDefault_) is never registered in
    // sched_->execs (only MnWorkerLoop registers); a worker collector must
    // trace it the same way: main can sit at the safepoint barrier mid-
    // nested-drive with live frames in its exec (a native callback
    // re-entering ALang observes .result and pumps), and its currentCoro_
    // may be a frame popped from every queue mid-slice.
    TraceFrameStack(gc, execDefault_.frameStack_);
    if (execDefault_.coroSavedStack_ != nullptr) {
      TraceFrameStack(gc, *execDefault_.coroSavedStack_);
    }
    gc.TraceSlot(execDefault_.thrownValue_);
    gc.TraceSlot(execDefault_.coroExceptionValue);
    if (execDefault_.currentCoro_ != nullptr) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(execDefault_.currentCoro_));
    }
    // Pool-thread execs (chunk callbacks etc.): their frames hold live GC
    // references while a native call drives ALang code on a pool thread.
    std::lock_guard<std::mutex> poolLock(poolExecMutex_);
    for (auto *pe : poolExecs_) {
      TraceFrameStack(gc, pe->frameStack_);
      if (pe->coroSavedStack_ != nullptr) {
        TraceFrameStack(gc, *pe->coroSavedStack_);
      }
      gc.TraceSlot(pe->thrownValue_);
      gc.TraceSlot(pe->coroExceptionValue);
      if (pe->currentCoro_ != nullptr) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(pe->currentCoro_));
      }
    }
  }

  // 2. Module cache
  for (auto &[_, s] : moduleCache_) {
    gc.TraceSlot(s);
  }

  // 2b. Native module cache - trace namespace objects
  for (auto &[_, entry] : nativeModuleCache_) {
    if (entry.namespaceObj != nullptr) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(entry.namespaceObj));
    }
  }

  // 3. Upvalue heap values
  // Open upvalues (in the E().openUpvalues_ chain) point to live frame vars which
  // are already traced via the frame walk above. Closed upvalues are NOT in
  // the chain (CloseUpvaluesForFrame unlinks them) but still hold a captured
  // GC reference in heapValue. Walk the all-upvalues list to trace captured
  // values held by closed upvalues; without this, a closed upvalue whose
  // closure was freed would let the GC sweep free its captured object while
  // the upvalue's heapValue Slot still references it, leaving a dangling
  // pointer that corrupts the slab freelist when the upvalue is later reaped.
  upvaluePool_.ForEachUpvalue([&gc](Upvalue *uv) {
    if (uv->isClosed) {
      gc.TraceSlot(uv->heapValue);
    }
  });

  // 4. Thrown/coroutine exception values
  gc.TraceSlot(E().thrownValue_);
  gc.TraceSlot(E().coroExceptionValue);

  // 5. Coroutine queues - trace all HeapFrame entries
  DrainPendingWakes();
  for (auto *hf : readyQueue_) {
    gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
  }
  // Coroutines submitted by pool execs that the coordinator has not merged
  // into readyQueue_ yet (single-worker RunFunctionToCompletion handoff).
  {
    std::lock_guard<std::mutex> lock(externalSubmitMutex_);
    for (auto *hf : externalSubmitCoros_) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
    }
  }
  for (auto *hf : CopyStdinBlockedCoros()) {
    gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
  }
  // Coroutines parked on cooperative stdout (full-buffer parks and
  // write-ownership waiters) are reachable only from these lists; without
  // tracing, a GC cycle while a coroutine is parked would sweep it. The
  // snapshots are NON-destructive: a swap-out here would unpin every parked
  // writer for the rest of the cycle and empty the drain registry.
  for (auto *hf : CopyStdoutBlockedCoros()) {
    gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
  }
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    for (auto *hf : stdoutLockWaiters_) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
    }
  }
  // Coroutines parked on a native wait (CoroBlock/CoroBlockWithCleanup) with
  // no other reference - e.g. a bare `co { s.serve() }` whose handle was
  // discarded - are kept alive by the parked-coroutine pins (see
  // ParkNativeCoros); trace them so a mark-sweep cycle mid-wait never frees
  // a frame that a wakeup or teardown will still touch.
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    for (auto *hf : nativeParkedCoros_) {
      gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
    }
  }

  // 6. Interned strings in string pool
  stringPool_.GcTraceAll();

  // 7. Trace hook function (sys.setTrace)
  gc.TraceSlot(traceHook_);

  // 8. Debug callback function (debug module)
  gc.TraceSlot(debugCallback_);

  // 8b. Exit handlers (registerExitHandler) and the main-module global-var
  // mirror used by RunExitHandlers. Without these roots, a GC cycle triggered
  // while an exit handler runs could sweep the registered functions
  // (CallableExt upvalues) or the mirrored module values.
  for (auto &h : exitHandlers_) {
    gc.TraceSlot(h);
  }
  for (auto &v : moduleVarsMirror_) {
    gc.TraceSlot(v);
  }

  // 8c. Sync-primitive and generator payloads reachable only from their
  // owning Object: channel buffers/waiters, mutex/WaitGroup/coScope waiters,
  // and the suspended HeapFrame of a generator object. The pre-parallel GC
  // relied on these coroutines being referenced elsewhere (e.g. a live
  // handle Slot in the creator's frame); the parallel runtime parks many
  // more coroutines at safepoints, so the collector traces the payloads
  // directly. Traced from the creation-time registry instead of a full-heap
  // walk - the walk made threshold-driven GC quadratic under churn (a
  // 30-second mark under ASan stalled the whole safepoint barrier).
  {
    std::lock_guard<std::mutex> lock(syncPayloadMutex_);
    for (auto *o : syncPayloadObjects_) {
      if (o == nullptr) {
        continue;
      }
      // Deliberately NOT taking each payload's primitive mutex: allocations
      // happen inside primitive critical sections (e.g. the select scan's
      // returnPair under the channel lock), and a single-worker inline
      // collection on the allocating thread - or a barrier collection on any
      // executor - acquiring the same mutex here self-deadlocks. Mutation
      // during the mark is excluded by the safepoint barrier: executor
      // threads park at slice boundaries and pool-thread members (the
      // CallFunctionAndReturn quorum guard) park at the nested dispatch
      // loop's cadence check, so no ALang execution is in flight while this
      // runs.
      if (o->chanData != nullptr) {
        for (auto &v : o->chanData->buffer) {
          gc.TraceSlot(v);
        }
        for (auto &w : o->chanData->sendWaiters) {
          if (w.hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(w.hf));
          }
          gc.TraceSlot(w.value);
        }
        for (auto &w : o->chanData->recvWaiters) {
          if (w.hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(w.hf));
          }
          gc.TraceSlot(w.value);
        }
      }
      if (o->waitData != nullptr) {
        for (auto *hf : o->waitData->waiters) {
          if (hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
          }
        }
      }
      if (o->mutexData != nullptr) {
        for (auto &w : o->mutexData->waiters) {
          if (w.hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(w.hf));
          }
        }
      }
      if (o->scopeData != nullptr) {
        for (auto *hf : o->scopeData->children) {
          if (hf != nullptr) {
            gc.TraceObject(reinterpret_cast<GcHeader *>(hf));
          }
        }
      }
      if (o->generatorHf != nullptr) {
        gc.TraceObject(reinterpret_cast<GcHeader *>(o->generatorHf));
      }
    }
  }

  // 9. CallFunction auto-retainer objects (thread_local in module_api.cc)
  GcTraceCallResultRetainers(gc);

  // Deferred marking: process the worklist until the reachable set is fully
  // marked. SweepPhase (in Collect) relies on complete marks.
  gc.DrainMarkStack();
}

size_t VM::GetFreeVarCount(ssize_t codeIndex) const {
  if (codeIndex < 0 || static_cast<size_t>(codeIndex) >= codes_.size()) {
    return 0;
  }
  return codes_[static_cast<size_t>(codeIndex)].freeVarNames.size();
}

// Load the constants by index from const pool.
void VM::InstLoadConst(ssize_t offset) {
  if (offset == -1) {
    // Placeholder for non-literal default (will be filled by class bytecode execution)
    LOG_D << "offset: -1 (placeholder for class init)";
    Slot placeholder;
    placeholder = Slot::Void();
    CurrentStack().EmplaceBack(std::move(placeholder));
    return;
  }
  if (offset < 0 || static_cast<size_t>(offset) >= consts().size()) {
    throw IndexError(
      "constant pool index " + std::to_string(offset) + " out of bounds (size=" + std::to_string(consts().size()) + ")",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[offset];
  LOG_D << "offset: " << offset << ", type: " << cons.type;

  // Direct load from pre-converted constant - no string parsing
  Slot slot;
  switch (cons.type) {
    case ConstType_void:
      slot = Slot::Void();
      break;
    case ConstType_bool:
      slot = Slot::Bool(cons.value.bool_);
      break;
    case ConstType_int:
      slot = Slot::Int(cons.value.int_);
      break;
    case ConstType_float:
      slot = Slot::Float(cons.value.float_);
      break;
    case ConstType_str:
    case ConstType_fstr: {
      // Reuse the pre-interned GcString for this constant (filled by
      // PreInternCodeStringConstants) to avoid a hash lookup per LoadConst.
      const auto &code = codes_[E().frame_->code];
      GcString *gs = (static_cast<size_t>(offset) < code.constInternedGcStrings.size())
                       ? const_cast<GcString *>(
                           static_cast<const GcString *>(code.constInternedGcStrings[static_cast<size_t>(offset)]))
                       : nullptr;
      if (gs == nullptr) {
        gs = stringPool_.Intern(cons.value.str);
      }
      slot = Slot::InternedString(gs);
      break;
    }
    case ConstType_bytes: {
      const char *raw = cons.value.str != nullptr ? cons.value.str : "";
      auto *gb = GcNew<GcBytes>(raw, cons.strLen > 0 ? cons.strLen : std::strlen(raw));
      slot = Slot::Bytes(gb);
      break;
    }
    default:
      throw TypeError("unexpected constant type " + std::to_string(cons.type), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }
  CurrentStack().EmplaceBack(std::move(slot));
}

// Load a value by name which stored before.
void VM::InstLoadName(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalSyms().size());
  const auto &name = LocalSyms()[offset];

  LOG_D << "offset: " << offset << ", name: " << name;

  // Check inline cache first (only for data values: int, float, bool, string)
  // NOT for functions, classes, or closure refs which need FindLoadedName's full resolution
  size_t pc = E().frame_->pc - 1;  // Current instruction index (pc was already incremented)
  uint64_t cacheKey = (static_cast<uint64_t>(E().frame_->code) << 32) | pc;
  auto *cacheVal = E().inlineCache_.Find(cacheKey);
  if (cacheVal != nullptr) {
    auto [frameDepth, varIndex, isValid] = *cacheVal;
    // Only depth 0 (the current frame) may hit. The key (code, pc) does not
    // identify an activation: entries recorded at distance d > 0 point at
    // whatever frame sat below the top when cached, and after the call
    // returns that array slot holds an inactive or unrelated frame whose
    // vars still carry old values - the type-tag check below happily serves
    // them. Frames are recycled at the same array index, so no cheap
    // identity check can rescue a d > 0 entry; only the current frame is
    // self-identifying (frameStack_.back() by construction).
    if (isValid && frameDepth == 0 && varIndex >= 0 &&
        varIndex < static_cast<ssize_t>(E().frameStack_.back().vars.size())) {
      Frame &cachedFrame = E().frameStack_.back();
      Slot &slot = cachedFrame.vars[varIndex];
      // Only use cache for simple data types (int, float, bool, string)
      if (slot.Type() == SlotInt || slot.Type() == SlotFloat || slot.Type() == SlotBool || slot.Type() == SlotString) {
        LOG_D << "inline cache hit: depth=" << frameDepth << ", index=" << varIndex;
        CurrentStack().EmplaceBack(slot);
        return;
      }
    }
  }

  // Cache miss or complex type - use full resolution
  auto *slot = FindLoadedName(name);
  if (slot == nullptr) {
    throw NameError("not defined symbol: '" + name + "'.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }

  // Cache only simple data types found in the CURRENT frame's vars (not
  // functions, objects, refs, and not parent-frame slots - see hit path).
  if (slot->Type() == SlotInt || slot->Type() == SlotFloat || slot->Type() == SlotBool || slot->Type() == SlotString) {
    Frame &cur = E().frameStack_.back();
    if (cur.vars.size() > 0 && slot >= &cur.vars[0] && slot < &cur.vars[0] + cur.vars.size()) {
      ssize_t idx = static_cast<ssize_t>(slot - &cur.vars[0]);
      E().inlineCache_.Insert(cacheKey, {0, idx, true});
      LOG_D << "cached: depth=0, index=" << idx;
    }
  }

  LOG_D << "load: " << ToString(*slot);
  CurrentStack().EmplaceBack(*slot);
}

// Store a slot by name for latish load.
void VM::InstStoreName(ssize_t offset) {
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty.\nfail to store name.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &name = LocalSyms()[offset];
  LOG_D << "offset: " << offset << ", name: " << name;

  // Check inline cache first (fast path: direct vars access)
  size_t pc = E().frame_->pc - 1;
  uint64_t cacheKey = (static_cast<uint64_t>(E().frame_->code) << 32) | pc;
  auto *cacheVal = E().storeCache_.Find(cacheKey);
  if (cacheVal != nullptr) {
    auto [frameDepth, varIndex, isVars] = *cacheVal;
    // Same activation rule as the load cache: only depth 0 (the current
    // frame) may hit. A d > 0 entry writes into whatever frame now sits at
    // that distance - after the cached call returned, that is an inactive or
    // unrelated frame, so the stored value would land outside the live
    // activation entirely.
    if (frameDepth == 0) {
      Frame &cachedFrame = E().frameStack_.back();
      if (isVars && varIndex >= 0 && varIndex < static_cast<ssize_t>(cachedFrame.vars.size())) {
        cachedFrame.vars[varIndex] = std::move(CurrentStack().Back());
        CurrentStack().PopBack();
        LOG_D << "store cache hit: depth=" << frameDepth << ", vars index=" << varIndex;
        return;
      }
    }
  }

  // Cache miss - use full resolution
  Slot *slot = FindLoadedName(name);
  if (slot == nullptr) {
    // Not found - create new variable in current frame's names
    LOG_D << "no defined symbol: '" + name + "' in current frame, creating new.";
    names()[name] = std::move(CurrentStack().Back());
  } else {
    // Check if the found slot belongs to a parent frame (not the current eval frame).
    // StoreName is only used for module-level code and eval/exec - closures use
    // StoreUpvalue for outer scope variables. If the slot is in a parent frame,
    // redirect the store to the current frame's names dict so eval/exec with
    // custom namespace dicts properly capture the variable.
    bool isCurrentFrame = !E().frame_->vars.empty() && slot >= &E().frame_->vars[0] &&
                          slot < &E().frame_->vars[0] + E().frame_->vars.size();
    if (!isCurrentFrame) {
      LOG_D << "slot in parent frame, redirecting to names dict.";
      names()[name] = std::move(CurrentStack().Back());
    } else {
      LOG_D << "found symbol: '" + name + "', storing value.";
      *slot = std::move(CurrentStack().Back());

      // Cache the location for future stores (only for vars slots, not names
      // hash map; only the current frame's vars - see the hit path above).
      Frame &cur = E().frameStack_.back();
      if (cur.vars.size() > 0 && slot >= &cur.vars[0] && slot < &cur.vars[0] + cur.vars.size()) {
        ssize_t idx = static_cast<ssize_t>(slot - &cur.vars[0]);
        E().storeCache_.Insert(cacheKey, {0, idx, true});
        LOG_D << "store cached: depth=0, vars index=" << idx;
      }
    }
  }
  CurrentStack().PopBack();
}

// Load a value by offset which stored before.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstLoadLocal(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalVars().size());
  auto &slot = LocalVars()[offset];
  if (slot.Type() == SlotInvalid) {
    // SlotInvalid means the variable was never assigned in this scope.
    // This can happen with forward-referenced variables added by the
    // compiler's fallback path (e.g., variables referenced before their
    // defining exec() call).  Fall through to FindLoadedName to search
    // the full active frame stack.
    const auto &name = LocalSyms()[offset];
    Slot *found = FindLoadedName(name);
    if (found != nullptr) {
      CurrentStack().EmplaceBack(*found);
      return;
    }
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  // Hot-path trace gate: the decision is cached at first call so the disabled
  // cost is one plain load + branch instead of the logger's atomic gate read
  // on every instruction dispatch. These traces are Verbose-level so
  // AL_LOG_MODULES=vm:debug stays readable (use vm:verbose for them).
  static const bool sTraceLocals = ::lang::log::ShouldLog(::lang::log::Level::Verbose, __FILE__);
  if (sTraceLocals) {
    const auto &dbgName = LocalSyms()[offset];
    LOG_V << "offset: " << offset << ", name: " << dbgName << ", load: " << ToString(slot);
  }
  CurrentStack().EmplaceBack(slot);
}
#pragma GCC diagnostic pop

// Mirror a store into the main module frame's global-var array (moduleVarsMirror_).
// Only mirrors when the store targets the actual main module root frame
// (E().frameStack_[0] with code index 0) - function-local stores use function-
// symbol offsets and must NOT be mirrored. The mirror survives the main
// coroutine's DONE cleanup (which clears the real module frame) so exit
// handlers can read module globals after the program's main code has finished.
void VM::MirrorMainModuleVar(ssize_t offset, const Slot &slot) {
  if (E().frame_ == nullptr || &E().frameStack_[0] != E().frame_ || E().frame_->type != CodeModule ||
      E().frame_->code != 0) {
    return;
  }
  auto globalLock = LockGlobalVars();
  if (offset + 1 > static_cast<ssize_t>(moduleVarsMirror_.size())) {
    moduleVarsMirror_.resize(offset + 1);
  }
  moduleVarsMirror_[offset] = slot;
}

// A fused in-place arithmetic op (IncLocal/ArithLocal/DecLocalInt family)
// mutated a module-frame local. Module-frame locals ARE module globals, so
// the new value must reach the module namespace attrs exactly like the
// StoreLocal module branch does; otherwise function-frame LoadGlobal readers
// resolve through the attrs and see a stale value
// (test_http_post_streaming_large.al: the http handler read the pre-loop
// bigBody). Self-guarded: function/class frames return immediately.
void VM::SyncMutatedModuleLocal(size_t localIndex, const Slot &slot) {
  if (E().frame_ != nullptr && E().frame_->type == CodeModule && E().frame_->moduleObject != nullptr) {
    SyncModuleAttr(LocalSyms()[localIndex], slot);
    MirrorMainModuleVar(static_cast<ssize_t>(localIndex), slot);
  }
}

// Store a slot by offset for latish load.
void VM::InstStoreLocal(ssize_t offset) {
  // Same cached hot-path trace gate as InstLoadLocal (see comment there).
  static const bool sTraceLocals = ::lang::log::ShouldLog(::lang::log::Level::Verbose, __FILE__);
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty.\nfail to store local.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto slot = CurrentStack().Back();
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalSyms().size());
  if (E().frame_->moduleObject != nullptr && E().frame_->type == CodeModule) {
    // Module frame: needs name lookup, initializer override, module attr sync
    const auto &name = LocalSyms()[offset];
    slot = ApplyModuleInitializerOverride(name, slot);
    if (offset >= static_cast<ssize_t>(LocalVars().size())) {
      LocalVars().resize(offset + 1);
    }
    LocalVars()[offset] = slot;
    if (E().frameDepth_ == 1 && E().frame_ == &E().frameStack_[0]) {
      E().syncedVarWrites_.push_back(offset);
    }
    SyncModuleAttr(name, slot);
    MirrorMainModuleVar(offset, slot);
    if (sTraceLocals) {
      LOG_V << "offset: " << offset << ", name: " << name << ", store: " << ToString(slot);
    }
  } else if (!LocalVars().empty() && LocalVars()[0].Type() == SlotObject) {
    if (offset >= static_cast<ssize_t>(LocalVars().size())) {
      LocalVars().resize(offset + 1);
    }
    Object *obj = static_cast<Object *>(LocalVars()[0].GetPtr());
    uint32_t nameId = SymInternId(offset);
    if (obj != nullptr && obj->attrs.Find(nameId) != nullptr &&
        (LocalVars()[offset].Type() == SlotInvalid || LocalVars()[offset].Type() == SlotEnd)) {
      obj->attrs.Insert(nameId, slot);
    }
    LocalVars()[offset] = slot;
    if (sTraceLocals) {
      const auto &name = LocalSyms()[offset];
      LOG_V << "offset: " << offset << ", name: " << name << ", store: " << ToString(slot);
    }
  } else {
    // Regular function: fast path - just store directly, no function calls or lookups
    LocalVars()[offset] = slot;
    MirrorMainModuleVar(offset, slot);
    if (sTraceLocals) {
      const auto &name = LocalSyms()[offset];
      LOG_V << "offset: " << offset << ", name: " << name << ", store: " << ToString(slot);
    }
  }
  CurrentStack().PopBack();
}

// Declare a variable without initialization.
void VM::InstDeclareVar(ssize_t offset) {
  static const bool sTraceLocals = ::lang::log::ShouldLog(::lang::log::Level::Verbose, __FILE__);
  if (sTraceLocals) {
    LOG_V << "offset: " << offset << ", name: " << LocalSyms()[offset];
  }
  // Ensure the slot exists and mark as declared but uninitialized.
  if (offset >= static_cast<ssize_t>(LocalVars().size())) {
    LocalVars().resize(offset + 1);
  }
  // SlotInvalid marks the variable as declared but uninitialized.
  LocalVars()[offset] = Slot();
}

// Load a value by offset which stored before.
void VM::InstLoadGlobal(ssize_t offset) {
  if (E().frame_->moduleObject != nullptr) {
    // Parallel-safe: the attrs Find/Insert pair must not race a concurrent
    // module-global store from another worker.
    auto globalLock = LockGlobalVars();
    const auto &moduleCode = codes_[E().frame_->moduleObject->classCodeIndex];
    if (offset >= 0 && offset < static_cast<ssize_t>(moduleCode.symbols.size())) {
      const auto &name = moduleCode.symbols[offset];
      uint32_t nameId = SymInternId(E().frame_->moduleObject->classCodeIndex, offset);
      auto *found = E().frame_->moduleObject->attrs.Find(nameId);
      if (found == nullptr) {
        // Check if this name is a registered native class (lazy creation).
        // Entry-module functions previously reached this name through the
        // legacy path (which performs this check); keep parity now that they
        // resolve through the module-attr path.
        auto ncIt = nativeClassIndex_.find(name);
        if (ncIt != nativeClassIndex_.end()) {
          Slot ncSlot;
          ncSlot = Slot::NativeClass(static_cast<int64_t>(ncIt->second));
          E().frame_->moduleObject->attrs.Insert(nameId, ncSlot);
          CurrentStack().EmplaceBack(ncSlot);
          return;
        }
        // Check for incorrect capitalization of known renamed symbols
        if (name == "mkdir") {
          throw AttributeError("'mkdir' is incorrect, use 'mkDir'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "chdir") {
          throw AttributeError("'chdir' is incorrect, use 'chDir'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "findall") {
          throw AttributeError("'findall' is incorrect, use 'findAll'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "fullmatch") {
          throw AttributeError("'fullmatch' is incorrect, use 'fullMatch'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "finditer") {
          throw AttributeError("'finditer' is incorrect, use 'findIter'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "zeros_like") {
          throw AttributeError("'zeros_like' is incorrect, use 'zerosLike'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "ones_like") {
          throw AttributeError("'ones_like' is incorrect, use 'onesLike'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "PI") {
          throw AttributeError("'PI' is incorrect, use 'pi'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "E") {
          throw AttributeError("'E' is incorrect, use 'e'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "udpSendto") {
          throw AttributeError("'udpSendto' is incorrect, use 'udpSendTo'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "udpRecvfrom") {
          throw AttributeError("'udpRecvfrom' is incorrect, use 'udpRecvFrom'", GetCurrentFileName(),
                               GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        } else if (name == "cwd") {
          throw AttributeError("'cwd' is incorrect, use 'os.getCwd()'", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
        }
        if (CoroTraceEnabled()) {
          std::fprintf(stderr,
                       "[COROTRACE] loadglobal-miss module=%p moduleCode=%zu frameCode=%zu offset=%zd name=%.30s "
                       "nameId=%u attrsSize=%zu coro=%p\n",
                       (void *)E().frame_->moduleObject, (size_t)E().frame_->moduleObject->classCodeIndex,
                       (size_t)E().frame_->code, offset, name.c_str(), nameId, E().frame_->moduleObject->attrs.Size(),
                       (void *)E().currentCoro_);
          E().frame_->moduleObject->attrs.ForEach([this](const uint32_t &k, const Slot &) {
            std::fprintf(stderr, "[COROTRACE]   attr-present id=%u name=%.30s\n", k, this->NameFromId(k).c_str());
          });
        }
        throw NameError("undefined module symbol '" + name + "'", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      LOG_D << "module global load: " << name << " = " << ToString(*found);
      CurrentStack().EmplaceBack(*found);
      return;
    }
  }
  if (offset < 0 || static_cast<size_t>(offset) >= GlobalSyms().size()) {
    throw IndexError("global symbol offset out of bounds: " + std::to_string(offset), GetCurrentFileName(),
                     GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &name = GlobalSyms()[offset];
  LOG_D << "offset: " << offset << "/" << GlobalVars().size() << ", name: " << name;
  if (offset >= static_cast<ssize_t>(GlobalVars().size())) {
    GlobalVars().resize(offset + 1);
  }
  auto *slot = &GlobalVars()[offset];
  LOG_D << "load: " << ToString(*slot);
  if (slot->Type() == SlotInvalid || slot->Type() == SlotEnd) {
    // Check if this name is a registered native class (lazy creation).
    auto ncIt = nativeClassIndex_.find(name);
    if (ncIt != nativeClassIndex_.end()) {
      Slot ncSlot;
      ncSlot = Slot::NativeClass(static_cast<int64_t>(ncIt->second));
      *slot = ncSlot;
      CurrentStack().EmplaceBack(ncSlot);
      return;
    }
    throw NameError("undefined symbol '" + name + "'", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                    GetCurrentColLen());
  }
  CurrentStack().EmplaceBack(*slot);
}

// Store a slot by offset for latish load.
void VM::InstStoreGlobal(ssize_t offset) {
  if (E().frame_->moduleObject != nullptr) {
    const auto &moduleCode = codes_[E().frame_->moduleObject->classCodeIndex];
    if (offset >= 0 && offset < static_cast<ssize_t>(moduleCode.symbols.size())) {
      const auto &name = moduleCode.symbols[offset];
      if (CurrentStack().Empty()) {
        throw RuntimeError("stack is empty.\nfail to store module global.", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
      }
      auto slot = CurrentStack().Back();
      slot = ApplyModuleInitializerOverride(name, slot);
      uint32_t nameId = SymInternId(E().frame_->moduleObject->classCodeIndex, offset);
      if (CoroTraceEnabled() && name == "ticker") {
        std::fprintf(stderr, "[COROTRACE] store-global ticker nameId=%u val=%lld\n", nameId,
                     (long long)(slot.IsInt() ? slot.GetInt() : -1));
      }
      {
        auto globalLock = LockGlobalVars();
        E().frame_->moduleObject->attrs.Insert(nameId, slot);
      }
      // Only module-level frames keep their module variables in LocalVars().
      // For method/function frames (e.g. a class method writing a module
      // global via extern), LocalVars() is the method's own local array and
      // must NOT be written here - the offset is a module-symbol index, not
      // a local slot, and writing would silently clobber a method local
      // (lama input.al: textResult slot 48 overwritten by _draftInput=="").
      if (E().frame_->type == CodeModule && offset < static_cast<ssize_t>(LocalVars().size())) {
        LocalVars()[offset] = slot;
      }
      // When the store targets the coroutine root's own module, also sync the
      // root's global-var array: module-level code of that module reads its
      // globals through the vars array (StoreLocal/LoadLocal), so an
      // extern store from a function frame that only updates the module attrs
      // would leave module-level readers with a stale value
      // (tests/basic/test_extern_nested.al: module `b` stays 100).
      if (!E().frameStack_.empty() && E().frameStack_.front().moduleObject == E().frame_->moduleObject) {
        auto &rootVars = E().frameStack_.front().vars;
        if (offset >= static_cast<ssize_t>(rootVars.size())) {
          rootVars.resize(offset + 1);
        }
        rootVars[offset] = slot;
        E().syncedVarWrites_.push_back(offset);
      }
      // Keep moduleVarsMirror_ fresh for exit handlers (self-guarded to the
      // main module frame).
      MirrorMainModuleVar(offset, slot);
      CurrentStack().PopBack();
      LOG_D << "module global store: " << name << " = " << ToString(slot);
      return;
    }
  }
  if (offset < 0 || static_cast<size_t>(offset) >= GlobalSyms().size()) {
    throw IndexError("global symbol pool index " + std::to_string(offset) +
                       " out of bounds (size=" + std::to_string(GlobalSyms().size()) + ")",
                     GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &name = GlobalSyms()[offset];
  LOG_D << "offset: " << offset << ", name: " << name;
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty.\nfail to store global.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  if (offset >= static_cast<ssize_t>(GlobalVars().size())) {
    GlobalVars().resize(offset + 1);
  }
  GlobalVars()[offset] = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  // Mirror stores that target the main module frame (GlobalVars() of a code-0
  // root) so exit handlers can still read module globals after the main
  // coroutine is cleaned up. Guarded by E().frameStack_[0].code to avoid mirroring
  // imported-module coroutine roots that use different symbol offsets.
  if (!E().frameStack_.empty() && E().frameStack_[0].type == CodeModule && E().frameStack_[0].code == 0) {
    const Slot &mirrorVal = GlobalVars()[offset];
    if (offset + 1 > static_cast<ssize_t>(moduleVarsMirror_.size())) {
      moduleVarsMirror_.resize(offset + 1);
    }
    moduleVarsMirror_[offset] = mirrorVal;
  }
  // For module-level code in sub-frames (eval), sync to local vars too
  if (E().frameDepth_ > 1 && E().frame_->type == CodeModule && offset < static_cast<ssize_t>(LocalVars().size())) {
    LocalVars()[offset] = GlobalVars()[offset];
  }
}

// Load an intrinsic by offset.
void VM::InstLoadIntrin(ssize_t offset) {
  const auto &name = GlobalSyms()[offset];
  LOG_D << "offset: " << offset << "/" << GlobalVars().size() << ", name: " << name;
  Slot intrinSlot;
  switch (offset) {
    case intrinsic::IntrinsicType_bool: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_bool);
      break;
    }
    case intrinsic::IntrinsicType_int: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_int);
      break;
    }
    case intrinsic::IntrinsicType_float: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_float);
      break;
    }
    case intrinsic::IntrinsicType_str: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_str);
      break;
    }
    case intrinsic::IntrinsicType_fstr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_fstr);
      break;
    }
    case intrinsic::IntrinsicType_bytes: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_bytes);
      break;
    }
    case intrinsic::IntrinsicType_list: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_list);
      break;
    }
    case intrinsic::IntrinsicType_set: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_set);
      break;
    }
    case intrinsic::IntrinsicType_dict: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_dict);
      break;
    }
    case intrinsic::IntrinsicType_tensor: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_tensor);
      break;
    }
    case intrinsic::IntrinsicType_void: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_void);
      break;
    }
    case intrinsic::IntrinsicType_print: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_print);
      break;
    }
    case intrinsic::IntrinsicType_assert: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_assert);
      break;
    }
    case intrinsic::IntrinsicType_eval: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_eval);
      break;
    }
    case intrinsic::IntrinsicType_exec: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_exec);
      break;
    }
    case intrinsic::IntrinsicType_readLine: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_readLine);
      break;
    }
    case intrinsic::IntrinsicType_type: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_type);
      break;
    }
    case intrinsic::IntrinsicType_len: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_len);
      break;
    }
    case intrinsic::IntrinsicType_range: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_range);
      break;
    }
    case intrinsic::IntrinsicType_chr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_chr);
      break;
    }
    case intrinsic::IntrinsicType_ord: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_ord);
      break;
    }
    case intrinsic::IntrinsicType_abs: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_abs);
      break;
    }
    case intrinsic::IntrinsicType_min: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_min);
      break;
    }
    case intrinsic::IntrinsicType_max: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_max);
      break;
    }
    case intrinsic::IntrinsicType_exit: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_exit);
      break;
    }
    case intrinsic::IntrinsicType_registerExitHandler: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_registerExitHandler);
      break;
    }
    case intrinsic::IntrinsicType_input: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_input);
      break;
    }
    case intrinsic::IntrinsicType_feedInput: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_feedInput);
      break;
    }
    case intrinsic::IntrinsicType_setRawMode: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_setRawMode);
      break;
    }
    case intrinsic::IntrinsicType_readRaw: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_readRaw);
      break;
    }
    case intrinsic::IntrinsicType_waitGroup: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_waitGroup);
      break;
    }
    case intrinsic::IntrinsicType_waitAll: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_waitAll);
      break;
    }
    case intrinsic::IntrinsicType_waitAny: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_waitAny);
      break;
    }
    case intrinsic::IntrinsicType_channel: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_channel);
      break;
    }
    case intrinsic::IntrinsicType_channelSelect: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_channelSelect);
      break;
    }
    case intrinsic::IntrinsicType_panic: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_panic);
      break;
    }
    case intrinsic::IntrinsicType_recover: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_recover);
      break;
    }
    case intrinsic::IntrinsicType_mutex: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_mutex);
      break;
    }
    case intrinsic::IntrinsicType_atomic: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_atomic);
      break;
    }
    case intrinsic::IntrinsicType_coScope: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_coScope);
      break;
    }
    case intrinsic::IntrinsicType_coroutines: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_coroutines);
      break;
    }
    case intrinsic::IntrinsicType_println: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_println);
      break;
    }
    case intrinsic::IntrinsicType_eprint: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_eprint);
      break;
    }
    case intrinsic::IntrinsicType_repr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_repr);
      break;
    }
    case intrinsic::IntrinsicType_isinstance: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_isinstance);
      break;
    }
    case intrinsic::IntrinsicType_hasattr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_hasattr);
      break;
    }
    case intrinsic::IntrinsicType_getattr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_getattr);
      break;
    }
    case intrinsic::IntrinsicType_setattr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_setattr);
      break;
    }
    case intrinsic::IntrinsicType_delattr: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_delattr);
      break;
    }
    case intrinsic::IntrinsicType_hash: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_hash);
      break;
    }
    case intrinsic::IntrinsicType_id: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_id);
      break;
    }
    case intrinsic::IntrinsicType_hex: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_hex);
      break;
    }
    case intrinsic::IntrinsicType_oct: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_oct);
      break;
    }
    case intrinsic::IntrinsicType_bin: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_bin);
      break;
    }
    case intrinsic::IntrinsicType_sorted: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_sorted);
      break;
    }
    case intrinsic::IntrinsicType_reversed: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_reversed);
      break;
    }
    case intrinsic::IntrinsicType_enumerate: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_enumerate);
      break;
    }
    case intrinsic::IntrinsicType_zip: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_zip);
      break;
    }
    case intrinsic::IntrinsicType_map: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_map);
      break;
    }
    case intrinsic::IntrinsicType_filter: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_filter);
      break;
    }
    case intrinsic::IntrinsicType_sum: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_sum);
      break;
    }
    case intrinsic::IntrinsicType_iter: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_iter);
      break;
    }
    case intrinsic::IntrinsicType_next: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_next);
      break;
    }
    case intrinsic::IntrinsicType_callable: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_callable);
      break;
    }
    case intrinsic::IntrinsicType_dir: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_dir);
      break;
    }
    case intrinsic::IntrinsicType_vars: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_vars);
      break;
    }
    case intrinsic::IntrinsicType_open: {
      // Index placeholder: the slot exists so later intrinsics keep their
      // offsets; calling it is rejected with a guiding error (SPEC sec.12.3:
      // file access lives exclusively in fs.open).
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_open);
      break;
    }
    case intrinsic::IntrinsicType_format: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_format);
      break;
    }
    case intrinsic::IntrinsicType_any: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_any);
      break;
    }
    case intrinsic::IntrinsicType_all: {
      intrinSlot = Slot::Intrinsic(intrinsic::IntrinsicType_all);
      break;
    }
    default:
      break;
  }

  CurrentStack().EmplaceBack(std::move(intrinSlot));
}

// Load an ops by offset.
void VM::InstLoadOps(ssize_t offset) {
  const auto &name = ops::ToStr((ops::Op)offset);
  LOG_D << "offset: " << offset << ", name: " << name;
  Slot opsSlot;
  opsSlot = Slot::Ops((ops::Op)offset);
  CurrentStack().EmplaceBack(std::move(opsSlot));
}

// Just pop up the top slot.
void VM::InstPopTop(ssize_t offset) {
  LOG_D << "offset: " << offset
        << ", return value: " << (CurrentStack().Empty() ? "<null>" : ToString(CurrentStack().Back()))
        << ", stack size: " << CurrentStack().Size();
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty.\nfail to pop top.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  CurrentStack().PopBack();
}

// Custom InstBinaryAdd: extends the BINARY_OP macro pattern with list support
void VM::InstBinaryAdd(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary + (Add)", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.IsInt() && rhs.IsInt()) {
    auto lhsVal = lhs.GetInt();
    auto rhsVal = rhs.GetInt();
    // Unsigned add: well-defined two's-complement wraparound (signed overflow is UB).
    auto res = static_cast<int64_t>(static_cast<uint64_t>(lhsVal) + static_cast<uint64_t>(rhsVal));
    Slot slot = Slot::Int(res);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsDouble() && rhs.IsDouble()) {
    auto lhsVal = lhs.GetFloat();
    auto rhsVal = rhs.GetFloat();
    auto res = lhsVal + rhsVal;
    Slot slot = Slot::Float(res);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsInt() && rhs.IsDouble()) {
    auto lhsVal = lhs.GetInt();
    auto rhsVal = rhs.GetFloat();
    auto res = ((double)lhsVal) + rhsVal;
    Slot slot = Slot::Float(res);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsDouble() && rhs.IsInt()) {
    auto lhsVal = lhs.GetFloat();
    auto rhsVal = rhs.GetInt();
    auto res = lhsVal + ((double)rhsVal);
    Slot slot = Slot::Float(res);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsObject() && lhs.GetPtr() != nullptr && static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
    GcGuard _g;
    Object *srcObj = static_cast<Object *>(lhs.GetPtr());
    List *srcData = srcObj->listData;
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard2(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "list";
    newObj->classCodeIndex = 0;
    List *newData = GcNew<List>();
    newObj->listData = newData;

    // Concatenate into a freshly reserved buffer sized to the exact result so
    // the growing buffer never reallocates (avoids copy-then-grow churn that
    // otherwise doubles capacity and throws every freed buffer at the global
    // allocator, which ASan quarantines).
    bool rhsIsList =
      rhs.IsObject() && rhs.GetPtr() != nullptr && static_cast<Object *>(rhs.GetPtr())->listData != nullptr;
    List *rhsData = rhsIsList ? static_cast<Object *>(rhs.GetPtr())->listData : nullptr;
    bool intModeResult = srcData->intMode && (!rhsIsList ? rhs.IsInt() : rhsData->intMode);
    if (intModeResult) {
      size_t total = srcData->intElements.size() + (rhsIsList ? rhsData->intElements.size() : 1);
      newData->intElements.reserve(total);
      newData->intElements.insert(newData->intElements.end(), srcData->intElements.begin(), srcData->intElements.end());
      if (rhsIsList) {
        newData->intElements.insert(newData->intElements.end(), rhsData->intElements.begin(),
                                    rhsData->intElements.end());
      } else {
        newData->intElements.push_back(rhs.GetInt());
      }
    } else {
      newData->intMode = false;
      size_t total = srcData->Len() + (rhsIsList ? rhsData->Len() : 1);
      newData->elements.reserve(total);
      if (srcData->intMode) {
        for (int64_t v : srcData->intElements) {
          newData->elements.emplace_back(Slot::Int(v));
        }
      } else {
        newData->elements.insert(newData->elements.end(), srcData->elements.begin(), srcData->elements.end());
      }
      if (rhsIsList) {
        if (rhsData->intMode) {
          for (int64_t v : rhsData->intElements) {
            newData->elements.emplace_back(Slot::Int(v));
          }
        } else {
          newData->elements.insert(newData->elements.end(), rhsData->elements.begin(), rhsData->elements.end());
        }
      } else {
        newData->elements.push_back(rhs);
      }
    }
    Slot slot = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    LOG_D << "result: list + " << ToString(rhs) << " = list[" << newData->Len() << "]";
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsBytes() && rhs.IsBytes()) {
    GcGuard _g;
    // Bytes concatenation (SPEC sec.9.8: bytes follow Python 3 semantics).
    // Slab-routed buffer like the str fast path so looped concat reuses
    // buffers instead of churning the global allocator.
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
    GcBytes *nb = GcNew<GcBytes>(std::move(result));
    Slot slot = Slot::Bytes(nb);
    LOG_D << "result: bytes[" << (lb != nullptr ? lb->ByteLen() : 0) << "] + bytes["
          << (rb != nullptr ? rb->ByteLen() : 0) << "]";
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.IsString() && rhs.IsString()) {
    GcGuard _g;
    // Direct concatenation without stringstream or interning hash lookup.
    // GcStrData routes the buffer through the slab so repeated concat in a
    // loop reuses buffers instead of churning the global allocator (which,
    // under ASan, keeps every freed buffer in its quarantine).
    GcStrData result;
    result.reserve(GetSlotStrLen(lhs) + GetSlotStrLen(rhs));
    AppendSlotStr(lhs, result);
    AppendSlotStr(rhs, result);
    GcString *gs = stringPool_.StoreUnique(std::move(result));
    Slot slot = Slot::String(gs);
    LOG_D << "result: " << ToString(lhs) << " + " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    // Mixed str+non-str addition is a TypeError (SPEC sec.4.2: no implicit
    // concatenation) - "1 + \"s\"" must not silently produce "1s".
    if (lhs.IsString() || rhs.IsString()) {
      throw TypeError(std::string("'") + GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) +
                        "' cannot be added; use str(x) for explicit conversion",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    throw TypeError(
      "only support int, float or string "
      "binary operation[+], but got {" +
        ToString(lhs) + ", " + ToString(rhs) + "}.",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

BINARY_OP(Sub, -)  // VM::InstBinarySub
BINARY_OP(Mul, *)  // VM::InstBinaryMul
BINARY_OP(Div, /)  // VM::InstBinaryDiv

// Modulo operation - special handling for float types (requires fmod)
void VM::InstBinaryMod(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary mod", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());

  Slot slot;
  if (lhs.IsInt() && rhs.IsInt()) {
    auto lhsVal = lhs.GetInt();
    auto rhsVal = rhs.GetInt();
    if (rhsVal == 0) {
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    // Guard INT64_MIN % -1, which would otherwise raise SIGFPE (UB in C++).
    slot = Slot::Int((lhsVal == std::numeric_limits<int64_t>::min() && rhsVal == -1) ? 0 : lhsVal % rhsVal);
  } else if (lhs.IsDouble() && rhs.IsDouble()) {
    auto lhsVal = lhs.GetFloat();
    auto rhsVal = rhs.GetFloat();
    if (rhsVal == 0.0) {
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    slot = Slot::Float(std::fmod(lhsVal, rhsVal));
  } else if (lhs.IsInt() && rhs.IsDouble()) {
    auto lhsVal = lhs.GetInt();
    auto rhsVal = rhs.GetFloat();
    if (rhsVal == 0.0) {
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    slot = Slot::Float(std::fmod((double)lhsVal, rhsVal));
  } else if (lhs.IsDouble() && rhs.IsInt()) {
    auto lhsVal = lhs.GetFloat();
    auto rhsVal = rhs.GetInt();
    if (rhsVal == 0) {
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    slot = Slot::Float(std::fmod(lhsVal, (double)rhsVal));
  } else {
    throw TypeError(
      "only support int or float modulo operation, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  LOG_D << "result: " << ToString(lhs) << " % " << ToString(rhs) << " = " << ToString(slot);
  CurrentStack().Back() = std::move(slot);
}

// Bitwise AND: lhs & rhs (int only)
void VM::InstBinaryBitwiseAnd(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary &", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    slot = Slot::Int(lhs.GetInt() & rhs.GetInt());
    LOG_D << "result: " << ToString(lhs) << " & " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("bitwise AND only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Bitwise OR: lhs | rhs (int only)
void VM::InstBinaryBitwiseOr(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary |", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    slot = Slot::Int(lhs.GetInt() | rhs.GetInt());
    LOG_D << "result: " << ToString(lhs) << " | " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("bitwise OR only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Bitwise XOR: lhs ^ rhs (int only)
void VM::InstBinaryBitwiseXor(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary ^", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    slot = Slot::Int(lhs.GetInt() ^ rhs.GetInt());
    LOG_D << "result: " << ToString(lhs) << " ^ " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("bitwise XOR only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Left shift: lhs << rhs (int only)
void VM::InstBinaryShiftLeft(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary <<", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    const int64_t shiftCount = rhs.GetInt();
    if (shiftCount < 0 || shiftCount > 63) {
      throw ValueError("shift count out of range for <<, expected 0..63, got: " + ToString(rhs), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    // Unsigned shift: left-shifting a negative value is UB in C++ (the shift
    // count is already validated above), so shift the two's-complement bits
    // and reinterpret - matching the VM's wrap-around int arithmetic.
    slot = Slot::Int(static_cast<int64_t>(static_cast<uint64_t>(lhs.GetInt()) << shiftCount));
    LOG_D << "result: " << ToString(lhs) << " << " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("left shift only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Right shift: lhs >> rhs (int only, arithmetic shift)
void VM::InstBinaryShiftRight(ssize_t offset) {
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for binary >>", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    Slot slot;
    const int64_t shiftCount = rhs.GetInt();
    if (shiftCount < 0 || shiftCount > 63) {
      throw ValueError("shift count out of range for >>, expected 0..63, got: " + ToString(rhs), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    const int64_t value = lhs.GetInt();
    // Arithmetic right shift (sign-extending), implemented portably: C++
    // defines >> on negative values only as implementation-defined.
    const int64_t result = (value < 0) ? static_cast<int64_t>(~(~static_cast<uint64_t>(value) >> shiftCount))
                                       : static_cast<int64_t>(static_cast<uint64_t>(value) >> shiftCount);
    slot = Slot::Int(result);
    LOG_D << "result: " << ToString(lhs) << " >> " << ToString(rhs) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError("right shift only supports int, but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Unary operations
UNARY_MINUS_OP()  // VM::InstUnaryMinus
UNARY_NOT_OP()    // VM::InstUnaryNot

// Call a function or graph by function/graph slot and argument slots, and
// create a new frame. The first(reverse stack) slot is function/graph object
// created by DefineFunc/DefineGraph instruction. The left slot is arguments.
void VM::InstDoCall(ssize_t offset) {
  auto &stack = CurrentStack();
  if (stack.Size() < 1) {
    throw RuntimeError("invalid function. stack size: " + std::to_string(stack.Size()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto argsSize = static_cast<size_t>(offset);
  const auto &funcNameSlot = *(stack.crbegin() + argsSize);

  // Handle native C function call (SlotNativeFunc)
  if (funcNameSlot.Type() == SlotNativeFunc) {
    auto nativeFunc = reinterpret_cast<LangNativeFunc>(funcNameSlot.GetNativeFunc()->func);
    auto *apiStruct = static_cast<LangModuleApi *>(funcNameSlot.GetNativeFunc()->api);

    // Convert stack Slots to LangSlot array
    LangSlotScopeGuard lsg;
    std::vector<LangSlot> langArgs(argsSize);
    auto argStartIndex = stack.Size() - argsSize;
    for (size_t i = 0; i < argsSize; ++i) {
      langArgs[i] = ConvertVmSlotToLangSlot(this, stack[argStartIndex + i]);
    }

    bool yielded = false;
    Slot vmResult = CallNative(nativeFunc, apiStruct, langArgs.data(), static_cast<int>(argsSize), &yielded);
    if (yielded) {
      // CallNative rewound PC; func + args stay on the stack for re-dispatch.
      return;
    }

    // Pop func + args from stack, push result
    for (size_t i = 0; i < argsSize + 1; ++i) {
      CurrentStack().PopBack();
    }
    CurrentStack().EmplaceBack(std::move(vmResult));
    return;
  }

  // Handle class instantiation via SlotClass (e.g., local = mod.ClassName; local())
  if (funcNameSlot.Type() == SlotClass || funcNameSlot.Type() == SlotNativeClass) {
    Slot classSlot = funcNameSlot;
    auto &s = CurrentStack();
    std::vector<Slot> args(argsSize);
    for (size_t i = 0; i < argsSize; ++i) {
      args[argsSize - 1 - i] = s.Back();
      s.PopBack();
    }
    s.PopBack();  // pop func slot (class)
    s.EmplaceBack(std::move(classSlot));
    for (auto &arg : args) {
      s.EmplaceBack(std::move(arg));
    }
    InstNewObject(static_cast<ssize_t>(argsSize));
    return;
  }

  if (funcNameSlot.Type() != SlotFunction && funcNameSlot.Type() != SlotGraph) {
    throw TypeError("expected callable slot, got: " + std::string(GetSlotTypeStr(funcNameSlot)), GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const auto codeIndex = funcNameSlot.GetCallable()->codeIndex;
  CHECK_IF_FAIL(codeIndex >= 0 && static_cast<size_t>(codeIndex) < codes().size());
  const auto moduleObject = static_cast<Object *>(funcNameSlot.GetCallable()->module);
  const auto upvalues = funcNameSlot.GetCallable()->upvalues;
  const auto &callCode = codes()[codeIndex];
  LOG_D << "offset: " << offset << ", type: " << callCode.type << ", name: " << callCode.name
        << ", id: " << E().frameStack_.size() << ", arg size: " << argsSize;

  // NOTE: deliberately no moduleObject check here. The 5-instruction shape
  // accepted by TryRunRecursiveAddSub touches only local[0] and int constants
  // (symbols.size()==1, no LoadGlobal/LoadName/attr reads), so the callee's
  // defining module is unobservable and the fast path is semantics-preserving
  // whether module is null or the entry/imported module namespace. Gating on
  // moduleObject==nullptr here silently killed this path for ALL entry-module
  // functions once the entry module got a namespace object (b0f21b85) --
  // recursion/fibonacci regressed 6-7ms -> 220ms.
  if (argsSize == 1 && upvalues == nullptr) {
    Slot result;
    if (TryRunRecursiveAddSub(codeIndex, stack.Back(), result)) {
      stack.PopBack();
      stack.PopBack();
      stack.EmplaceBack(std::move(result));
      return;
    }
  }

  if (CallCode(codeIndex, argsSize, moduleObject, upvalues)) {
    // Move the function slot into the callee's frame to keep the closure (and
    // its upvalues array) alive for the duration of the call. Without this,
    // popping the function slot here could free a temporary closure (e.g.
    // step1(5)(10)) before the callee runs, leaving E().frame_->upvalues dangling.
    E().frame_->retainedCallable = std::move(stack.Back());
    stack.PopBack();
  }
}

Slot VM::CallNative(LangNativeFunc nativeFunc, LangModuleApi *apiStruct, LangSlot *langArgs, int argc, bool *yielded) {
  *yielded = false;
  // Parallel runtime: the shared LangModuleApi struct's per-call fields would
  // race across workers - use this thread's shallow clone instead (function
  // pointers and stable context pointers are shared with the original).
  apiStruct = CloneApiForThread(apiStruct);

  // Set heap_frame to current coroutine (nullptr if not in coroutine context)
  apiStruct->heapFrame = E().currentCoro_;
  // Set resume_context only when re-dispatching a yielded native instruction
  // coroResumingNative is set by RunCoroSlice when resuming from CORO_WAITING
  if (E().currentCoro_ != nullptr && E().currentCoro_->coroResumingNative) {
    apiStruct->resumeContext = E().currentCoro_->coroNativeContext;
    E().currentCoro_->coroResumingNative = false;
    E().currentCoro_->coroNativeContext = nullptr;
  } else {
    apiStruct->resumeContext = nullptr;
  }
  // Status-form error slot: per invocation (the thread's api clone is reused
  // across calls, so a stale pending error must never leak into this one).
  apiStruct->pendingErrorTypeName = nullptr;
  apiStruct->pendingErrorMsg = nullptr;

  // Call native function. GcGuard protects GC objects referenced only by C++
  // locals inside the native function (and the returned resultSlot while it is
  // still in a local) from being swept by SweepPhase, which only sees VM roots.
  // Without it, a sweep triggered by an allocation inside the native call frees
  // such objects, then the native code writes into freed slab slots and
  // corrupts the freelist.
  GcGuard _g;
  LangSlot resultSlot;
  LOG_D << "NATIVE-CALL> CallNative native=" << (void *)nativeFunc << " argc=" << argc << CoroTag();
  try {
    resultSlot = nativeFunc(apiStruct, langArgs, argc);
  } catch (...) {
    LOG_D << "NATIVE-CALL< CallNative THREW native=" << (void *)nativeFunc << CoroTag();
    // nativeFunc threw: langArgs' LangFuncRef / strdup'd strings and leftover
    // s_langSlotOwnedStrings were never consumed (cleanup below is bypassed).
    // Free them now, before ~LangSlotScopeGuard (in the caller) discards the
    // tracking sets via PopLangSlotScope - otherwise they leak.
    CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
    throw;
  }

  LOG_D << "NATIVE-CALL< CallNative returned native=" << (void *)nativeFunc << CoroTag();

  // If CoroBlock was called (yield), rewind PC so instruction is re-dispatched
  // on resume. The caller must leave the operand stack intact (func + args).
  // parkTeardown is the authoritative yielded marker: a completion thread's
  // CoroUnblock can CAS WAITING->READY between the parking thread's WAITING
  // publication and this check, so state alone can read READY even though the
  // native call yielded. parkTeardown is armed before that publication and
  // only cleared by this thread's slice-end teardown, which runs after this
  // check.
  if (E().currentCoro_ != nullptr &&
      (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
    // The native function returned a result before yielding (typically
    // MakeString("") / MakeVoid()). ConvertLangSlotToVmSlot would free the
    // strdup'd string - but since we skip conversion, free it here.
    if (resultSlot.type == LANG_SLOT_STRING) {
      FreeLangSlotString(resultSlot.value.strVal);
    }
    FreeLangSlotFunction(resultSlot);
    ConsumeLangSlotGCRef(resultSlot, langArgs, static_cast<size_t>(argc));
    CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
    // ~LangSlotScopeGuard (in the caller) calls PopLangSlotScope()
    E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
    E().frame_->pc = E().ip_ - E().frame_->instsBase;  // Must update pc too - E().AnchorIP() uses it on resume
    E().coroYieldRequested_ = true;                    // Exit dispatch loop so pump can be called
    *yielded = true;
    return Slot::Void();
  }

  // Status-form error (SetPendingError): the native function reported a
  // failure without throwing. Consume the slot and raise the equivalent
  // typed exception HERE - inside the VM's own frames, so no C++ exception
  // crossed the module boundary (the whole point of the status form; pure-C
  // or foreign-toolchain modules can report errors this way). Discard the
  // returned value and clean up the call scope exactly like the throw path.
  if (apiStruct->pendingErrorMsg != nullptr || apiStruct->pendingErrorTypeName != nullptr) {
    const char *pendingTypeName = apiStruct->pendingErrorTypeName;
    const char *pendingMsg = apiStruct->pendingErrorMsg;
    apiStruct->pendingErrorTypeName = nullptr;
    apiStruct->pendingErrorMsg = nullptr;
    if (resultSlot.type == LANG_SLOT_STRING) {
      FreeLangSlotString(resultSlot.value.strVal);
    }
    FreeLangSlotFunction(resultSlot);
    ConsumeLangSlotGCRef(resultSlot, langArgs, static_cast<size_t>(argc));
    CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
    std::string filename;
    int lineno = 0;
    int colStart = 0;
    int colLen = 1;
    filename = GetCurrentFileName();
    lineno = GetCurrentLineno();
    colStart = GetCurrentColStart();
    colLen = GetCurrentColLen();
    RuntimeError err(pendingMsg != nullptr ? pendingMsg : "native function failed", filename, lineno, colStart, colLen);
    if (pendingTypeName != nullptr) {
      err.setClassName(pendingTypeName);
    }
    throw err;
  }

  // Convert result back to VM Slot
  Slot vmResult = ConvertLangSlotToVmSlot(this, resultSlot);

  ConsumeLangSlotGCRef(resultSlot, langArgs, static_cast<size_t>(argc));

  CleanupUnconsumedArgs(langArgs, static_cast<size_t>(argc));
  return vmResult;
}

Slot VM::CallNativeKw(NativeFuncExt *nativeFuncExt, const std::vector<Slot> &posArgs,
                      const std::vector<std::pair<std::string, Slot>> &kwPairs, size_t posCount, bool *yielded) {
  *yielded = false;
  const std::vector<std::string> &argNames = nativeFuncExt->argNames;
  if (argNames.empty()) {
    throw TypeError("native functions do not support keyword arguments", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  auto paramsSize = argNames.size();
  if (posCount > paramsSize) {
    throw TypeError("too many positional arguments (" + std::to_string(posCount) +
                      ") for native function (max: " + std::to_string(paramsSize) + ")",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Build reordered args in parameter order (copies - posArgs/kwPairs stay
  // intact so the caller can restore the operand stack if the native yields).
  std::vector<Slot> initArgs(paramsSize);
  for (auto &s : initArgs) {
    s = Slot::Void();
  }
  std::unordered_map<std::string, std::string> filledNames;
  for (size_t i = 0; i < posCount; ++i) {
    initArgs[i] = posArgs[i];
    filledNames[argNames[i]] = "positional";
  }
  for (auto &kw : kwPairs) {
    if (kw.first.empty()) {
      throw TypeError("invalid keyword argument name (empty string)", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t paramIdx = -1;
    for (size_t pi = 0; pi < paramsSize; ++pi) {
      if (argNames[pi] == kw.first) {
        paramIdx = static_cast<ssize_t>(pi);
        break;
      }
    }
    if (paramIdx == -1) {
      throw TypeError("native function has no parameter named '" + kw.first + "'", GetCurrentFileName(),
                      GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (filledNames.count(kw.first)) {
      throw TypeError("parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    initArgs[paramIdx] = kw.second;
    filledNames[kw.first] = "keyword";
  }

  auto nativeFunc = reinterpret_cast<LangNativeFunc>(nativeFuncExt->func);
  auto *apiStruct = static_cast<LangModuleApi *>(nativeFuncExt->api);

  // GcGuard protects initArgs (GC-referenced C++ locals, not VM roots) during
  // conversion and the native call.
  GcGuard _g;
  LangSlotScopeGuard lsg;
  std::vector<LangSlot> langArgs(paramsSize);
  for (size_t i = 0; i < paramsSize; ++i) {
    langArgs[i] = ConvertVmSlotToLangSlot(this, initArgs[i]);
  }

  return CallNative(nativeFunc, apiStruct, langArgs.data(), static_cast<int>(paramsSize), yielded);
}

// Call function with keyword args. offset = (posCount << 20) | kwPairCount
// Stack layout: [func_slot, posArg0..posArgN-1, kwNameStr0, kwVal0, kwNameStr1, kwVal1, ...]
void VM::InstDoCallKw(ssize_t offset) {
  auto posCount = static_cast<size_t>(offset >> 20);
  auto kwPairCount = static_cast<size_t>(offset & 0xFFFFF);
  auto &stack = CurrentStack();
  auto totalSlotsOnStack = posCount + kwPairCount * 2 + 1;  // func + pos args + kw pairs
  if (stack.Size() < totalSlotsOnStack) {
    throw RuntimeError("invalid keyword call. stack size: " + std::to_string(stack.Size()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Pop keyword pairs from stack (kwNameStr, kwValue)
  std::vector<std::pair<std::string, Slot>> kwPairs(kwPairCount);
  for (size_t i = kwPairCount; i > 0; --i) {
    kwPairs[i - 1].second = stack.Back();
    stack.PopBack();  // kwValue
    const Slot &kwNameSlot = stack.Back();
    kwPairs[i - 1].first = kwNameSlot.GetString()->c_str();
    stack.PopBack();  // kwNameStr
  }

  // Pop positional args from stack
  std::vector<Slot> posArgs(posCount);
  for (size_t i = posCount; i > 0; --i) {
    posArgs[i - 1] = stack.Back();
    stack.PopBack();
  }

  // Pop function slot
  const Slot funcSlot = stack.Back();
  stack.PopBack();

  // Handle class instantiation via SlotClass
  if (funcSlot.Type() == SlotClass) {
    const auto &classCode = codes_[funcSlot.GetCallable()->codeIndex];
    auto paramsSize = classCode.argNames.size();
    std::vector<Slot> initArgs(paramsSize);
    for (auto &s : initArgs) {
      s = Slot::Void();
    }
    // Fill positional args
    std::vector<char> filled(paramsSize, 0);
    for (size_t i = 0; i < posCount && i < paramsSize; ++i) {
      initArgs[i] = std::move(posArgs[i]);
      filled[i] = 1;
    }
    // Fill keyword args by name
    std::unordered_map<std::string, std::string> filledNames;
    for (size_t i = 0; i < posCount && i < paramsSize; ++i) {
      filledNames[classCode.argNames[i]] = "positional";
    }
    for (auto &kw : kwPairs) {
      if (kw.first.empty()) {
        throw TypeError("invalid keyword argument name (empty string)", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      ssize_t paramIdx = -1;
      for (size_t pi = 0; pi < classCode.argNames.size(); ++pi) {
        if (classCode.argNames[pi] == kw.first) {
          paramIdx = static_cast<ssize_t>(pi);
          break;
        }
      }
      if (paramIdx == -1) {
        throw AttributeError("class '" + classCode.name + "' has no attribute named '" + kw.first + "'",
                             GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      if (filledNames.count(kw.first)) {
        throw TypeError("attribute '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      initArgs[paramIdx] = std::move(kw.second);
      filled[paramIdx] = 1;
      filledNames[kw.first] = "keyword";
    }
    // Fill unspecified attributes with their declared default values (mirrors
    // InstNewObject's constants fallback), so `mod.Box(kw=..)` keeps the
    // defaults of the attributes the caller omitted.
    for (size_t i = 0; i < paramsSize; ++i) {
      if (!filled[i] && i < classCode.constants.size() && classCode.constants[i].type != End) {
        initArgs[i] = ConvertConstType(classCode.constants[i]);
      }
    }
    // Push class slot + reordered args, delegate to InstNewObject
    stack.EmplaceBack(funcSlot);
    for (auto &arg : initArgs) {
      stack.EmplaceBack(std::move(arg));
    }
    InstNewObject(static_cast<ssize_t>(paramsSize));
    return;
  }

  // Handle native function call with keyword args (parameter names must have
  // been registered via RegisterFunctionN). Absent optional params are filled
  // with Void slots so the native can detect them by type/argc.
  if (funcSlot.Type() == SlotNativeFunc) {
    auto *nativeFuncExt = funcSlot.GetNativeFunc();
    bool yielded = false;
    Slot vmResult = CallNativeKw(nativeFuncExt, posArgs, kwPairs, posCount, &yielded);
    if (yielded) {
      // CallNative rewound PC; restore the original stack layout so the
      // instruction re-dispatches identically on resume. Name slots were
      // popped already - recreate them from the copied strings.
      stack.EmplaceBack(funcSlot);
      for (auto &arg : posArgs) {
        stack.EmplaceBack(std::move(arg));
      }
      for (auto &kw : kwPairs) {
        stack.EmplaceBack(Slot::InternedString(InternString(kw.first.c_str())));
        stack.EmplaceBack(std::move(kw.second));
      }
      return;
    }

    // Push result (func + args were already popped above).
    CurrentStack().EmplaceBack(std::move(vmResult));
    return;
  }

  if (funcSlot.Type() != SlotFunction && funcSlot.Type() != SlotGraph) {
    throw TypeError("expected callable slot, got: " + std::string(GetSlotTypeStr(funcSlot)), GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const auto codeIndex = funcSlot.GetCallable()->codeIndex;
  CHECK_IF_FAIL(codeIndex >= 0 && static_cast<size_t>(codeIndex) < codes_.size());
  const auto moduleObject = static_cast<Object *>(funcSlot.GetCallable()->module);
  const auto upvalues = funcSlot.GetCallable()->upvalues;
  const auto &callCode = codes_[codeIndex];
  auto paramsSize = callCode.argNames.size();

  if (posCount > paramsSize) {
    throw TypeError("too many positional arguments (" + std::to_string(posCount) + ") for function '" + callCode.name +
                      "' (max: " + std::to_string(paramsSize) + ")",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Build reordered args by parameter order
  std::vector<Slot> reorderedArgs(paramsSize);
  std::unordered_map<std::string, std::string> filledNames;
  // Fill positional args
  for (size_t i = 0; i < posCount; ++i) {
    reorderedArgs[i] = std::move(posArgs[i]);
    filledNames[callCode.argNames[i]] = "positional";
  }
  // Fill keyword args by name
  for (auto &kw : kwPairs) {
    if (kw.first.empty()) {
      throw TypeError("invalid keyword argument name (empty string)", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t paramIdx = -1;
    for (size_t pi = 0; pi < callCode.argNames.size(); ++pi) {
      if (callCode.argNames[pi] == kw.first) {
        paramIdx = static_cast<ssize_t>(pi);
        break;
      }
    }
    if (paramIdx == -1) {
      throw TypeError("function '" + callCode.name + "' has no parameter named '" + kw.first + "'",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (filledNames.count(kw.first)) {
      throw TypeError("parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    reorderedArgs[paramIdx] = std::move(kw.second);
    filledNames[kw.first] = "keyword";
  }
  // Fill defaults for unfilled slots
  for (size_t i = 0; i < paramsSize; ++i) {
    if (!filledNames.count(callCode.argNames[i])) {
      const auto &def = callCode.argDefaults[i];
      if (HasArgDefault(def)) {
        reorderedArgs[i] = ConvertConstType(def);
      } else {
        throw TypeError("missing required argument '" + callCode.argNames[i] + "' for function '" + callCode.name + "'",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
  }

  // Push reordered args onto stack and call
  for (auto &arg : reorderedArgs) {
    stack.EmplaceBack(std::move(arg));
  }
  if (CallCode(codeIndex, paramsSize, moduleObject, upvalues)) {
    // CallCode consumed the args; no func slot to pop (we already popped it)
  }
}

// Forward declaration for LazyPopulateAttrs (defined later in the file but used by len() path).
static void LazyPopulateAttrs(struct Object *obj, const struct Code &classCode);

// === Builtin helper functions (shared by intrinsics) ===

std::string VM::ReprValue(const Slot &val) {
  switch (val.Type()) {
    case SlotVoid:
      return "void";
    case SlotBool:
      return val.GetBool() ? "true" : "false";
    case SlotInt:
      return std::to_string(val.GetInt());
    case SlotFloat: {
      double d = val.GetFloat();
      if (std::isnan(d)) {
        return "nan";
      }
      if (std::isinf(d)) {
        return std::signbit(d) ? "-inf" : "inf";
      }
      std::string s = std::to_string(d);
      // Trim trailing zeros after decimal point
      if (s.find('.') != std::string::npos) {
        size_t last = s.find_last_not_of('0');
        if (s[last] == '.') {
          s.erase(last);
        } else {
          s.erase(last + 1);
        }
      }
      return s;
    }
    case SlotString: {
      // repr: strings are shown in double quotes, with embedded quotes and
      // backslashes escaped so the output is a valid re-parseable literal
      // (repr('a"b') -> "\"a\\\"b\"" which round-trips to 'a"b').
      std::string s = "\"";
      for (const char *p = val.GetString()->c_str(); *p != '\0'; ++p) {
        unsigned char ch = static_cast<unsigned char>(*p);
        switch (ch) {
          case '"':
            s += "\\\"";
            break;
          case '\\':
            s += "\\\\";
            break;
          case '\n':
            s += "\\n";
            break;
          case '\t':
            s += "\\t";
            break;
          case '\r':
            s += "\\r";
            break;
          default:
            if (ch < 0x20) {
              char buf[8];
              snprintf(buf, sizeof(buf), "\\x%02x", ch);
              s += buf;
            } else {
              s += static_cast<char>(ch);
            }
            break;
        }
      }
      s += "\"";
      return s;
    }
    case SlotBytes: {
      return "<bytes>";
    }
    case SlotObject: {
      Object *o = val.GetObject();
      if (o->listData != nullptr) {
        std::string s = "[";
        List *arr = o->listData;
        arr->FlushIntElements();
        for (size_t i = 0; i < arr->elements.size(); ++i) {
          if (i > 0) s += ", ";
          s += ReprValue(arr->elements[i]);
        }
        s += "]";
        return s;
      }
      if (o->dictData != nullptr) {
        std::string s = "{";
        Dict *d = o->dictData;
        size_t i = 0;
        d->entries.ForEach([&](const Slot &key, Slot &val) {
          if (i > 0) s += ", ";
          s += ReprValue(key) + ": " + ReprValue(val);
          ++i;
        });
        s += "}";
        return s;
      }
      if (o->setData != nullptr) {
        std::string s = "{";
        Set *set = o->setData;
        size_t i = 0;
        set->members.ForEach([&](const Slot &elem) {
          if (i > 0) s += ", ";
          s += ReprValue(elem);
          ++i;
        });
        s += "}";
        return s;
      }
      return "<" + o->className + " object>";
    }
    case SlotException: {
      ExceptionInfo *info = val.GetException();
      return "<" + info->className + ">";
    }
    default:
      return "<" + std::string(GetSlotTypeStr(val)) + ">";
  }
}

bool VM::IsTruthy(const Slot &val) {
  switch (val.Type()) {
    case SlotVoid:
      return false;
    case SlotBool:
      return val.GetBool();
    case SlotInt:
      return val.GetInt() != 0;
    case SlotFloat:
      return val.GetFloat() != 0.0;
    case SlotString: {
      GcString *gs = val.GetString();
      return gs != nullptr && gs->ByteLen() > 0;
    }
    case SlotBytes: {
      GcBytes *bb = val.GetBytes();
      return bb != nullptr && bb->ByteLen() > 0;
    }
    case SlotPtr:
      return val.GetPtr() != nullptr;
    default:
      return true;
  }
}

bool VM::HasObjectAttr(Object *obj, const char *attrName) {
  if (obj == nullptr) return false;
  uint32_t attrId = nameIntern_.Intern(std::string(attrName));
  auto *slot = obj->attrs.Find(attrId);
  if (slot != nullptr && slot->Type() != SlotInvalid) return true;
  // Also check flatAttrs via classCodeIndex
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId && obj->flatAttrs[fi].Type() != SlotInvalid &&
          obj->flatAttrs[fi].Type() != SlotVoid) {
        return true;
      }
    }
  }
  return false;
}

bool VM::FindObjectAttr(Object *obj, const char *attrName, Slot &out) {
  if (obj == nullptr) return false;
  std::string name(attrName);
  uint32_t attrId = nameIntern_.Intern(name);
  // Check flatAttrs via classCodeIndex first
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId && obj->flatAttrs[fi].Type() != SlotInvalid &&
          obj->flatAttrs[fi].Type() != SlotVoid) {
        out = obj->flatAttrs[fi];
        return true;
      }
    }
  }
  auto *slot = obj->attrs.Find(attrId);
  if (slot != nullptr && slot->Type() != SlotInvalid && slot->Type() != SlotVoid) {
    out = *slot;
    return true;
  }
  return false;
}

void VM::SetObjectAttr(Object *obj, const char *attrName, const Slot &val) {
  if (obj == nullptr) return;
  std::string name(attrName);
  uint32_t attrId = nameIntern_.Intern(name);
  // Try flatAttrs first
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        obj->flatAttrs[fi] = val;
        return;
      }
    }
  }
  obj->attrs.Insert(attrId, val);
}

bool VM::DelObjectAttr(Object *obj, const char *attrName) {
  if (obj == nullptr) return false;
  std::string name(attrName);
  uint32_t attrId = nameIntern_.Intern(name);
  // flatAttrs is the primary storage for class instances; remove there first.
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        obj->flatAttrs[fi] = Slot();  // Default-constructed slot is SlotInvalid
        auto *slot = obj->attrs.Find(attrId);
        if (slot != nullptr) {
          *slot = Slot();
        }
        return true;
      }
    }
  }
  auto *slot = obj->attrs.Find(attrId);
  if (slot != nullptr) {
    *slot = Slot();  // Default-constructed slot is SlotInvalid
    return true;
  }
  return false;
}

Slot VM::CallSlotFunction(const Slot &funcSlot, const std::vector<Slot> &args) {
  if (funcSlot.Type() == SlotIntrinsic) {
    // InstCallIntrin expects the intrinsic slot pushed first, then the args
    // on top (matching the compiler's LoadIntrin + arg pushes layout).
    CurrentStack().EmplaceBack(funcSlot);
    for (const auto &arg : args) {
      CurrentStack().EmplaceBack(arg);
    }
    InstCallIntrin(static_cast<ssize_t>(args.size()));
    Slot result = CurrentStack().Back();
    CurrentStack().PopBack();
    return result;
  } else if (funcSlot.Type() == SlotNativeFunc) {
    std::vector<LangSlot> langArgs(args.size());
    for (size_t i = 0; i < args.size(); ++i) {
      langArgs[i] = ConvertVmSlotToLangSlot(this, args[i]);
    }
    bool yielded = false;
    NativeFuncExt *nf = funcSlot.GetNativeFunc();
    LangModuleApi *api = reinterpret_cast<LangModuleApi *>(nf->api);
    LangNativeFunc nativeFunc = reinterpret_cast<LangNativeFunc>(nf->func);
    Slot result = CallNative(nativeFunc, api, langArgs.data(), static_cast<int>(langArgs.size()), &yielded);
    return result;
  } else if (funcSlot.Type() == SlotFunction) {
    CallableExt *callable = funcSlot.GetCallable();
    if (callable == nullptr || callable->codeIndex < 0 || static_cast<size_t>(callable->codeIndex) >= codes_.size()) {
      throw RuntimeError("invalid function callback", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    return CallFunctionAndReturn(static_cast<size_t>(callable->codeIndex), static_cast<Object *>(callable->module),
                                 callable->upvalues, args);
  }
  throw TypeError("map/filter callback must be a function", GetCurrentFileName(), GetCurrentLineno(),
                  GetCurrentColStart(), GetCurrentColLen());
}

// Allocate a GC-managed Iterator over `container` (a List/Dict/Set/GcString/
// GcBytes). The container is NOT refcounted for List/Dict/Set (mirrors
// Object.listData): it is kept alive while the iterator is live via GC tracing
// (TraceObject -> container) and freed independently by the sweep when
// unreachable. String/Bytes containers get a refcount hold because their
// lifetime is refcount-managed. The caller must immediately GcRef the returned
// iterator (matching the listObj pattern in the list()/set()/dict() intrinsics).
Iterator *CreateIterator(IteratorKind kind, GcHeader *container) {
  auto *it = GcNew<Iterator>();
  it->kind = kind;
  it->container = container;
  it->index = 0;
  if (container != nullptr && (container->type == GcType_String || container->type == GcType_Bytes)) {
    GcRef(container);
  }
  if (container != nullptr && container->type == GcType_HeapFrame) {
    // Generator-backed iterator: pin the suspended frame for the iterator's
    // lifetime (released when the iterator is cleared/destroyed).
    GcRef(container);
  }
  return it;
}

// Advance an iterator one step, storing the yielded value in valueSlot.
// Throws StopIteration when exhausted.
void VM::AdvanceIterator(Iterator *it, Slot &valueSlot) {
  bool hasValue = false;
  switch (it->kind) {
    case IteratorList: {
      List *lst = reinterpret_cast<List *>(it->container);
      if (lst == nullptr) {
        break;
      }
      lst->FlushIntElements();
      size_t len = lst->Len();
      if (it->index >= 0 && static_cast<size_t>(it->index) < len) {
        valueSlot = lst->elements[static_cast<size_t>(it->index)];
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorReversed: {
      List *lst = reinterpret_cast<List *>(it->container);
      if (lst == nullptr) {
        break;
      }
      lst->FlushIntElements();
      size_t len = lst->Len();
      if (it->index >= 0 && static_cast<size_t>(it->index) < len) {
        valueSlot = lst->elements[len - 1 - static_cast<size_t>(it->index)];
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorDict: {
      Dict *dict = reinterpret_cast<Dict *>(it->container);
      if (dict == nullptr) {
        break;
      }
      auto iter = dict->entries.begin();
      for (int64_t i = 0; i < it->index; ++i) {
        ++iter;
      }
      if (iter != dict->entries.end()) {
        valueSlot = iter.Key();
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorSet: {
      Set *set = reinterpret_cast<Set *>(it->container);
      if (set == nullptr) {
        break;
      }
      auto iter = set->members.begin();
      for (int64_t i = 0; i < it->index; ++i) {
        ++iter;
      }
      if (iter != set->members.end()) {
        valueSlot = *iter;
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorStr: {
      GcString *gs = reinterpret_cast<GcString *>(it->container);
      if (gs == nullptr) {
        break;
      }
      size_t cpCount = gs->CodepointCount();
      if (it->index >= 0 && static_cast<size_t>(it->index) < cpCount) {
        size_t bytePos = CodepointToByteIndex(gs->data, static_cast<size_t>(it->index));
        size_t clen = ValidSeqLenAt(gs->data, bytePos);
        if (clen == 0) {
          clen = 1;
        }
        if (bytePos + clen > gs->data.size()) {
          clen = gs->data.size() - bytePos;
        }
        valueSlot = Slot::String(stringPool_.StoreUnique(gs->data.substr(bytePos, clen)));
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorBytes: {
      GcBytes *gb = reinterpret_cast<GcBytes *>(it->container);
      if (gb == nullptr) {
        break;
      }
      size_t byteLen = gb->ByteLen();
      if (it->index >= 0 && static_cast<size_t>(it->index) < byteLen) {
        uint8_t byteVal = static_cast<uint8_t>(static_cast<unsigned char>(gb->data[static_cast<size_t>(it->index)]));
        valueSlot = Slot::Int(static_cast<int64_t>(byteVal));
        ++it->index;
        hasValue = true;
      }
      break;
    }
    case IteratorGenerator: {
      // container = the generator HeapFrame (GcRef'd at creation). Step it
      // until the next `yield expr` (the yielded value) or completion
      // (StopIteration, matching the iterator protocol's exhaustion signal).
      auto *hf = reinterpret_cast<HeapFrame *>(it->container);
      if (hf == nullptr) {
        throw StopIteration("generator exhausted", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                            GetCurrentColLen());
      }
      valueSlot = DriveGeneratorStep(hf);
      ++it->index;
      hasValue = true;
      break;
    }
    case IteratorNative: {
      // Callback-driven generator (module_api MakeNativeIterator). The next
      // callback fills a LangSlot; convert it to a VM slot. Returning false
      // means exhausted.
      if (it->nativeNext != nullptr) {
        LangSlot out;
        out.type = LANG_SLOT_VOID;
        if (it->nativeNext(it->nativeCtx, &out)) {
          valueSlot = ConvertLangSlotToVmSlot(this, out);
          ++it->index;
          hasValue = true;
        }
      }
      break;
    }
    case IteratorEnumerate: {
      // slots[0] = source iterator, slots[1] = start index.
      if (it->slots.size() >= 2) {
        Slot &src = it->slots[0];
        if (src.Type() == SlotIterator) {
          // Recursively advance the wrapped iterator.
          Slot inner;
          AdvanceIterator(src.GetIterator(), inner);
          // If the source is exhausted, StopIteration propagates naturally
          // (matching Python's enumerate).
          int64_t startIdx = it->slots[1].Type() == SlotInt ? it->slots[1].GetInt() : 0;
          // The pairObj below is a C++ local (not yet on the operand stack)
          // between GcNew<Object> and GcNew<List>; root it as a temporary root
          // the moment it exists so a sweep firing during the List allocation
          // cannot free it (sweep ignores refcount for non-strings).
          Object *pairObj = GcNew<Object>();
          GcRef(reinterpret_cast<GcHeader *>(pairObj));
          GcCollector::TempRootGuard pairGuard(reinterpret_cast<GcHeader *>(pairObj));
          pairObj->className = "list";
          pairObj->classCodeIndex = 0;
          List *pairData = GcNew<List>();
          pairObj->listData = pairData;
          pairData->intMode = false;
          pairData->elements.emplace_back(Slot::Int(startIdx + it->index));
          pairData->elements.emplace_back(std::move(inner));
          ++it->index;
          valueSlot = Slot::MakeObject(pairObj);
          GcUnref(reinterpret_cast<GcHeader *>(pairObj));
          hasValue = true;
        }
      }
      break;
    }
    case IteratorMap: {
      // slots[0] = callable, slots[1..N] = source iterators (one per map arg).
      if (it->slots.size() >= 2) {
        size_t srcCount = it->slots.size() - 1;
        std::vector<Slot> callArgs;
        callArgs.reserve(srcCount);
        bool allValid = true;
        for (size_t i = 0; i < srcCount; ++i) {
          const Slot &src = it->slots[1 + i];
          if (src.Type() != SlotIterator) {
            allValid = false;
            break;
          }
          Slot inner;
          AdvanceIterator(src.GetIterator(), inner);
          callArgs.emplace_back(std::move(inner));
        }
        if (allValid) {
          // StopIteration propagates naturally from any exhausted source,
          // matching Python's map().
          valueSlot = CallSlotFunction(it->slots[0], callArgs);
          ++it->index;
          hasValue = true;
        }
      }
      break;
    }
    case IteratorFilter: {
      // slots[0] = predicate, slots[1] = source iterator. Repeatedly advance
      // the source, yielding elements for which the predicate is truthy.
      if (it->slots.size() >= 2) {
        const Slot &pred = it->slots[0];
        const Slot &src = it->slots[1];
        if (src.Type() == SlotIterator) {
          // Loop until the predicate accepts an element or the source is
          // exhausted (StopIteration propagates).
          while (true) {
            Slot inner;
            AdvanceIterator(src.GetIterator(), inner);
            std::vector<Slot> callArgs = {inner};
            Slot verdict = CallSlotFunction(pred, callArgs);
            if (IsTruthy(verdict)) {
              valueSlot = std::move(inner);
              ++it->index;
              hasValue = true;
              break;
            }
          }
        }
      }
      break;
    }
    default:
      break;
  }
  if (!hasValue) {
    StopIteration ex("StopIteration", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
    throw ex;
  }
}

// Call an intrinsic.
// Returns a GcRef'd source iterator over a List or an existing iterator.
// Both shapes are accepted by the lazy pipeline builtins (map/filter/sum).
// Returns nullptr for any other shape. The caller must GcUnref the result.
static Iterator *SourceIteratorFromSlot(const Slot &slot) {
  if (slot.Type() == SlotObject && slot.GetObject() != nullptr && slot.GetObject()->listData != nullptr) {
    List *src = slot.GetObject()->listData;
    src->FlushIntElements();
    Iterator *srcIt = CreateIterator(IteratorList, reinterpret_cast<GcHeader *>(src));
    GcRef(reinterpret_cast<GcHeader *>(srcIt));
    return srcIt;
  }
  if (slot.Type() == SlotIterator) {
    Iterator *it = slot.GetIterator();
    if (it != nullptr) {
      GcRef(reinterpret_cast<GcHeader *>(it));
    }
    return it;
  }
  return nullptr;
}

void VM::InstCallIntrin(ssize_t offset) {
  if (CurrentStack().Size() < 1) {
    throw RuntimeError("invalid intrinsic call. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // offset is either a plain arg count (no kwargs) or a packed
  // (posCount << 20) | kwPairCount when keyword arguments are present.
  size_t posCount = static_cast<size_t>(offset >> 20);
  size_t kwPairCount = static_cast<size_t>(offset & 0xFFFFF);
  size_t argsSize;
  if ((offset >> 20) != 0) {
    argsSize = posCount + 2 * kwPairCount;
  } else {
    // Plain positional call: all slots are positional args.
    argsSize = static_cast<size_t>(offset);
    posCount = argsSize;
    kwPairCount = 0;
  }
  const auto &intrinsicSlot = *(CurrentStack().crbegin() + argsSize);

  Slot resultSlot;
  resultSlot = Slot::Void();
  switch (intrinsicSlot.GetIntrinsic()) {
    case intrinsic::IntrinsicType_bool: {
      if (argsSize != 1) {
        throw TypeError("bool() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotInt:
          resultSlot = Slot::Bool((arg.GetInt() != 0));
          break;
        case SlotFloat:
          resultSlot = Slot::Bool((arg.GetFloat() != 0.0));
          break;
        case SlotString:
          // Carried byte length, not strlen: embedded NULs are legal (SPEC 9.3).
          resultSlot = Slot::Bool((arg.GetString() != nullptr && arg.GetString()->ByteLen() > 0));
          break;
        case SlotBytes:
          resultSlot = Slot::Bool((arg.GetBytes() && arg.GetBytes()->ByteLen() > 0));
          break;
        case SlotBool:
          resultSlot = Slot::Bool(arg.GetBool());
          break;
        case SlotVoid:
          resultSlot = Slot::Bool(false);
          break;
        case SlotObject: {
          // empty containers are falsy; non-empty are truthy.
          ContainerGuard containerGuard(*this);
          Object *o = arg.GetObject();
          if (o == nullptr) {
            resultSlot = Slot::Bool(false);
          } else if (o->listData != nullptr) {
            resultSlot = Slot::Bool(o->listData->Len() > 0);
          } else if (o->dictData != nullptr) {
            resultSlot = Slot::Bool(!o->dictData->entries.Empty());
          } else if (o->setData != nullptr) {
            resultSlot = Slot::Bool(!o->setData->members.Empty());
          } else {
            resultSlot = Slot::Bool(true);
          }
          break;
        }
        default:
          resultSlot = Slot::Bool(true);
          break;
      }
      break;
    }
    case intrinsic::IntrinsicType_int: {
      if (argsSize != 1) {
        TypeError ex("int() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotInt:
          resultSlot = Slot::Int(arg.GetInt());
          break;
        case SlotFloat: {
          const double f = arg.GetFloat();
          // The C++ float->int64 cast is UB outside the int64 range (x86
          // cvttsd2si yields INT64_MIN garbage) - NaN fails both bounds and
          // is rejected too.
          if (!(f >= -9223372036854775808.0 && f < 9223372036854775808.0)) {
            OverflowError ex("cannot convert float to int: value out of int64 range: " + ToString(arg),
                             GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          resultSlot = Slot::Int(static_cast<ssize_t>(f));
          break;
        }
        case SlotBool:
          resultSlot = Slot::Int(arg.GetBool() ? 1 : 0);
          break;
        case SlotString: {
          // Strict parse (SPEC sec.18.6, aligned with Python/Go): the string
          // must be one integer literal (base-0 prefixes 0x/0b/0o, otherwise
          // decimal - a leading "0" no longer implies octal), with only
          // surrounding whitespace tolerated. Trailing garbage, unknown
          // prefix shapes and invalid digits raise ValueError instead of
          // silently truncating ("12abc" -> 12, "0o17" -> 0) or misvaluing
          // ("0755" -> 493).
          const char *ws = " \t\n\r\f\v";
          std::string raw(arg.GetString()->c_str(), arg.GetString()->ByteLen());
          const size_t begin = raw.find_first_not_of(ws);
          if (begin == std::string::npos) {
            ValueError ex("cannot convert string to int: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          const size_t end = raw.find_last_not_of(ws);
          std::string body = raw.substr(begin, end - begin + 1);

          size_t pos = 0;
          bool negative = false;
          if (body[pos] == '+' || body[pos] == '-') {
            negative = body[pos] == '-';
            ++pos;
          }
          std::string digits = body.substr(pos);
          int base = 10;
          if (digits.size() >= 2 && digits[0] == '0') {
            const char p = static_cast<char>(tolower(static_cast<unsigned char>(digits[1])));
            if (p == 'x') {
              base = 16;
            } else if (p == 'b') {
              base = 2;
            } else if (p == 'o') {
              base = 8;
            }
            if (base != 10) {
              digits = digits.substr(2);
            }
          }
          if (digits.empty()) {
            ValueError ex("cannot convert string to int: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          for (const char c : digits) {
            int v = isdigit(static_cast<unsigned char>(c)) ? c - '0' : -1;
            if (base == 16) {
              v = isxdigit(static_cast<unsigned char>(c))
                    ? (isdigit(static_cast<unsigned char>(c)) ? c - '0'
                                                              : tolower(static_cast<unsigned char>(c)) - 'a' + 10)
                    : -1;
            } else if (v >= base) {
              v = -1;
            }
            if (v < 0 || v >= base) {
              ValueError ex("cannot convert string to int: invalid digit in '" + raw + "'", GetCurrentFileName(),
                            GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
          }
          try {
            // Runtime int() is a strict conversion, not a source-literal
            // parse: ParseInt64Literal's uint64 fallback would wrap values
            // in (INT64_MAX, 2^64] (INT64_MAX+1 became INT64_MIN with
            // rc=0), splitting overflow handling in two depending on
            // digit count. stoll's out_of_range is caught below and raised
            // as ValueError uniformly for every base -- strtol ERANGE
            // semantics (SPEC sec.18.6/22.3).
            resultSlot = Slot::Int(std::stoll((negative ? "-" : "") + digits, nullptr, base));
          } catch (...) {
            ValueError ex("cannot convert string to int: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          break;
        }
        default:
          throw ValueError(std::string("int() cannot convert type ") + GetSlotTypeStr(arg), GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      break;
    }
    case intrinsic::IntrinsicType_float: {
      if (argsSize != 1) {
        TypeError ex("float() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotInt:
          resultSlot = Slot::Float(static_cast<double>(arg.GetInt()));
          break;
        case SlotFloat:
          resultSlot = Slot::Float(arg.GetFloat());
          break;
        case SlotBool:
          resultSlot = Slot::Float(arg.GetBool() ? 1.0 : 0.0);
          break;
        case SlotString: {
          // Strict parse (SPEC sec.18.6, mirroring the int() contract): one
          // floating literal with only surrounding whitespace tolerated.
          // Trailing garbage ("1.5x"), bare signs and empty strings raise
          // ValueError instead of silently truncating at the prefix.
          const char *fws = " \t\n\r\f\v";
          std::string raw(arg.GetString()->c_str(), arg.GetString()->ByteLen());
          const size_t fbegin = raw.find_first_not_of(fws);
          if (fbegin == std::string::npos) {
            ValueError ex("cannot convert string to float: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          const size_t fend = raw.find_last_not_of(fws);
          std::string fbody = raw.substr(fbegin, fend - fbegin + 1);

          // stod consumes the sign itself; the skip only shapes the
          // special-token (inf/nan) and digit validation windows.
          size_t fpos = 0;
          if (fbody[fpos] == '+' || fbody[fpos] == '-') {
            ++fpos;
          }
          std::string lower;
          for (char c : fbody.substr(fpos)) {
            lower += static_cast<char>(tolower(static_cast<unsigned char>(c)));
          }
          bool special = lower == "inf" || lower == "infinity" || lower == "nan";
          bool valid = special;
          if (!valid) {
            size_t i = fpos;
            bool sawDigits = false;
            while (i < fbody.size() && isdigit(static_cast<unsigned char>(fbody[i]))) {
              ++i;
              sawDigits = true;
            }
            if (i < fbody.size() && fbody[i] == '.') {
              ++i;
              while (i < fbody.size() && isdigit(static_cast<unsigned char>(fbody[i]))) {
                ++i;
                sawDigits = true;
              }
            }
            valid = sawDigits;
            if (valid && i < fbody.size() && (fbody[i] == 'e' || fbody[i] == 'E')) {
              ++i;
              if (i < fbody.size() && (fbody[i] == '+' || fbody[i] == '-')) {
                ++i;
              }
              bool expDigits = false;
              while (i < fbody.size() && isdigit(static_cast<unsigned char>(fbody[i]))) {
                ++i;
                expDigits = true;
              }
              valid = expDigits;
            }
            valid = valid && i == fbody.size();
          }
          if (!valid) {
            ValueError ex("cannot convert string to float: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          try {
            resultSlot = Slot::Float(std::stod(fbody));
          } catch (const std::out_of_range &) {
            // stod raises out_of_range for BOTH ERANGE directions, and on
            // some libc's also for in-range subnormals. Re-parse with
            // strtod and consult errno: an underflow ("1e-400", value 0.0)
            // or a subnormal ("1e-323") is representable and returns as-is
            // (strtod/Python/Go semantics; source literals underflow the
            // same way), while a true overflow ("1e309") parses to
            // HUGE_VAL with ERANGE and stays a ValueError, aligned with
            // the source-literal rule (spec 2.2 rejects out-of-range
            // magnitudes).
            errno = 0;
            const double parsed = std::strtod(fbody.c_str(), nullptr);
            if (errno == ERANGE && (parsed == HUGE_VAL || parsed == -HUGE_VAL)) {
              ValueError ex("cannot convert string to float: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                            GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
            resultSlot = Slot::Float(parsed);
          } catch (...) {
            ValueError ex("cannot convert string to float: '" + raw + "'", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          break;
        }
        default: {
          TypeError ex(std::string("float() cannot convert type ") + GetSlotTypeStr(arg), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
      }
      break;
    }
    case intrinsic::IntrinsicType_str: {
      if (argsSize != 1) {
        TypeError ex("str() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() == SlotInt) {
        // int renders as std::to_string in ToString too - keep this fast path
        // to avoid the stringstream ToString() builds on every call.
        resultSlot = Slot::String(stringPool_.StoreUnique(std::to_string(arg.GetInt())));
      } else if (arg.Type() == SlotBytes) {
        // str(b) == b.decode(): UTF-8 decode with replacement for invalid bytes.
        GcBytes *gb = arg.GetBytes();
        std::string_view raw(gb != nullptr ? gb->data.data() : "", gb != nullptr ? gb->data.size() : 0);
        GcStrData decoded;
        DecodeUtf8Bytes(raw, decoded, /*strict=*/false);
        resultSlot = Slot::String(stringPool_.StoreUnique(std::move(decoded)));
      } else {
        // SPEC 18.6: str(x) renders via the built-in ToString - the same
        // formatter as print/fstr/interpolation. The old float branch used
        // std::to_string (fixed 6 decimals), so str(4.0) was "4.000000" while
        // print/fstr said "4" and str(1e20) exploded to a 26-char fixed string.
        std::string strVal = ToString(arg);
        resultSlot = Slot::String(MakeDataString(std::move(strVal)));
      }
      break;
    }
    case intrinsic::IntrinsicType_bytes: {
      if (argsSize != 1) {
        throw TypeError("bytes() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() == SlotBytes) {
        // bytes(b) returns the same object.
        resultSlot = arg;
      } else if (arg.Type() == SlotString) {
        // bytes(s): UTF-8 encode the string into raw bytes.
        GcString *gs = arg.GetString();
        auto *gb = GcNew<GcBytes>(gs != nullptr ? gs->data : GcStrData());
        resultSlot = Slot::Bytes(gb);
      } else {
        throw ValueError("bytes() cannot convert type " + std::string(GetSlotTypeStr(arg)), GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      break;
    }
    case intrinsic::IntrinsicType_fstr: {
      // f-string intrinsic: concatenate all args into result string.
      // Use direct AppendSlotStr to avoid the stringstream that ToString()
      // constructs internally on every arg.
      std::string result;
      if (argsSize > 0) {
        auto argStartIndex = CurrentStack().Size() - argsSize;
        size_t reserveLen = 0;
        for (size_t i = 0; i < argsSize; ++i) {
          reserveLen += GetSlotStrLen(CurrentStack()[argStartIndex + i]);
        }
        result.reserve(reserveLen);
        for (size_t i = 0; i < argsSize; ++i) {
          AppendSlotStr(CurrentStack()[argStartIndex + i], result);
        }
      }
      resultSlot = Slot::String(MakeDataString(std::move(result)));
      break;
    }
    case intrinsic::IntrinsicType_list: {
      // The listObj below is a C++ local (not yet on the operand stack)
      // between GcNew<Object> and GcNew<List>; a mark-clear-then-sweep cycle
      // (GcMarkRoots clears marks) would free the unrooted listObj during the
      // List allocation and reuse its slot - a silent UAF. Instead of a
      // GcGuard (which defers GC for the whole intrinsic, starving the sweep
      // of chances to reclaim orphaned containers in list-heavy loops), root
      // listObj as a temporary root the moment it exists so GC may run freely.
      Object *listObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(listObj));
      GcCollector::TempRootGuard listGuard(reinterpret_cast<GcHeader *>(listObj));
      listObj->className = "list";
      listObj->classCodeIndex = 0;
      List *listData = GcNew<List>();
      listObj->listData = listData;

      LOG_D << "Creating list, stack size: " << CurrentStack().Size() << ", argsSize: " << argsSize;
      if (argsSize == 1) {
        // list(iterable): single iterator argument is expanded by consuming it
        // (Python semantics). This powers list(reversed(lst)),
        // list(map(f, xs)), list(filter(p, xs)), etc.
        const auto &arg = CurrentStack()[CurrentStack().Size() - 1];
        if (arg.Type() == SlotIterator) {
          listData->intMode = false;
          Iterator *it = arg.GetIterator();
          while (true) {
            // Advance the iterator directly. StopIteration on exhaustion
            // terminates the loop; other exceptions propagate.
            try {
              Slot value;
              AdvanceIterator(it, value);
              listData->elements.emplace_back(std::move(value));
            } catch (Exception &ex) {
              if (ex.className() == "StopIteration") {
                break;
              }
              throw;
            }
          }
        }
      }
      if (listData->intMode) {
        // Not an iterator-expansion path: build the list from the args.
        if (argsSize > 0) {
          auto argStartIndex = CurrentStack().Size() - argsSize;
          bool allInt = true;
          for (size_t i = 0; i < argsSize; ++i) {
            if (!CurrentStack()[argStartIndex + i].IsInt()) {
              allInt = false;
              break;
            }
          }
          if (allInt) {
            listData->intElements.reserve(argsSize);
            for (size_t i = 0; i < argsSize; ++i) {
              listData->intElements.push_back(CurrentStack()[argStartIndex + i].GetInt());
            }
          } else {
            listData->intMode = false;
            listData->elements.reserve(argsSize);
            for (size_t i = 0; i < argsSize; ++i) {
              listData->elements.emplace_back(CurrentStack()[argStartIndex + i]);
            }
          }
        }
      }

      resultSlot = Slot::MakeObject(listObj);
      GcUnref(reinterpret_cast<GcHeader *>(listObj));
      LOG_D << "Created list object with " << listData->Len() << " elements";
      break;
    }
    case intrinsic::IntrinsicType_set: {
      // See IntrinsicType_list: root setObj immediately instead of deferring GC.
      Object *setObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(setObj));
      GcCollector::TempRootGuard setGuard(reinterpret_cast<GcHeader *>(setObj));
      setObj->className = "set";
      setObj->classCodeIndex = 0;
      Set *setData = GcNew<Set>();
      setObj->setData = setData;

      if (argsSize > 0) {
        auto argStartIndex = CurrentStack().Size() - argsSize;
        for (size_t i = 0; i < argsSize; ++i) {
          const auto &elemSlot = CurrentStack()[argStartIndex + i];

          if (!IsLegalContainerKey(elemSlot)) {
            throw TypeError(
              "set element must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
              "container, got: " +
                std::string(GetSlotTypeStr(elemSlot)),
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          setData->members.Insert(elemSlot);
        }
      }

      resultSlot = Slot::MakeObject(setObj);
      GcUnref(reinterpret_cast<GcHeader *>(setObj));
      LOG_D << "Created set object with " << setData->members.Size() << " unique elements";
      break;
    }
    case intrinsic::IntrinsicType_dict: {
      // See IntrinsicType_list: root dictObj immediately instead of deferring GC.
      Object *dictObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(dictObj));
      GcCollector::TempRootGuard dictGuard(reinterpret_cast<GcHeader *>(dictObj));
      dictObj->className = "dict";
      dictObj->classCodeIndex = 0;
      Dict *dictData = GcNew<Dict>();
      dictObj->dictData = dictData;

      if (argsSize % 2 != 0) {
        throw TypeError("dict() requires even number of arguments (key-value pairs)", GetCurrentFileName(),
                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }

      size_t numEntries = argsSize / 2;
      if (argsSize > 0) {
        auto argStartIndex = CurrentStack().Size() - argsSize;
        for (size_t i = 0; i < numEntries; ++i) {
          const auto &keySlot = CurrentStack()[argStartIndex + 2 * i];
          const auto &valSlot = CurrentStack()[argStartIndex + 2 * i + 1];

          if (!IsLegalContainerKey(keySlot)) {
            throw TypeError(
              "dict key must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
              "container, got: " +
                std::string(GetSlotTypeStr(keySlot)),
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          dictData->entries.Insert(keySlot, valSlot);
        }
      }

      resultSlot = Slot::MakeObject(dictObj);
      GcUnref(reinterpret_cast<GcHeader *>(dictObj));
      LOG_D << "Created dict object with " << numEntries << " entries";
      break;
    }
    case intrinsic::IntrinsicType_tensor: {
      auto tensor = graphExecutor().AddTensor();
      resultSlot = Slot::Tensor(tensor);
      break;
    }
    case intrinsic::IntrinsicType_void: {
      resultSlot = Slot::Void();
      break;
    }
    case intrinsic::IntrinsicType_print: {
      // print(...any) - variadic args, space-separated, no newline. Routed
      // through the cooperative stdout writer so a full output buffer can
      // never freeze the VM thread (same reasoning as InstStdCout). The
      // argument slots stay on the stack across a park; the dispatcher pops
      // them when the re-executed instruction completes.
      // Serialize with the cooperative writer's ownership: park when another
      // coroutine owns the in-flight stdout write, then re-execute (same
      // gate and park semantics as InstStdCout).
      if (StdoutOwnershipWait()) {
        break;
      }
      const size_t stackSize = CurrentStack().Size();
      StdoutWriteState *st = TakeStdoutResumeState();
      if (st == nullptr) {
        st = new StdoutWriteState();
        for (size_t i = 0; i < argsSize; ++i) {
          if (i > 0) {
            st->data += ' ';
          }
          st->data += ToString(CurrentStack()[stackSize - argsSize + i]);
        }
      }
      if (WriteStdoutCooperative(st)) {
        delete st;
      }
      break;
    }
    case intrinsic::IntrinsicType_assert: {
      // assert(cond) or assert(cond, message)
      // accepts any truthy value (not just SlotBool); failure
      // throws AssertionError (Error subclass), not RuntimeError.
      const size_t stackSize = CurrentStack().Size();
      const auto &condSlot = CurrentStack()[stackSize - argsSize];
      // Truthiness matches InstJumpTrue semantics (vm.cc:8027): bool/int/
      // float/string/bytes/void/ptr have direct truthiness; other types
      // (objects, arrays, exceptions) are considered true.
      bool isTrue = false;
      switch (condSlot.Type()) {
        case SlotBool:
          isTrue = condSlot.GetBool();
          break;
        case SlotInt:
          isTrue = (condSlot.GetInt() != 0);
          break;
        case SlotFloat:
          isTrue = (condSlot.GetFloat() != 0.0);
          break;
        case SlotString: {
          const auto *gs = condSlot.GetString();
          isTrue = (gs != nullptr && gs->ByteLen() > 0);
          break;
        }
        case SlotBytes: {
          const auto *bb = condSlot.GetBytes();
          isTrue = (bb != nullptr && bb->ByteLen() > 0);
          break;
        }
        case SlotVoid:
          isTrue = false;
          break;
        case SlotPtr:
          isTrue = (condSlot.GetPtr() != nullptr);
          break;
        default:
          isTrue = true;
          break;
      }
      if (!isTrue) {
        std::string msg = "assertion failed, got " + ToString(condSlot);
        if (argsSize >= 2) {
          const auto &msgSlot = CurrentStack()[stackSize - argsSize + 1];
          if (msgSlot.Type() == SlotString) {
            msg = msgSlot.GetString()->data;
          }
        }
        AssertionError ex(msg, GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        ex.setFilename(GetCurrentFileName());
        throw ex;
      }
      break;
    }
    case intrinsic::IntrinsicType_eval:
    case intrinsic::IntrinsicType_exec: {
      if (argsSize < 1) {
        throw TypeError("" +
                          std::string(intrinsicSlot.GetIntrinsic() == intrinsic::IntrinsicType_eval ? "eval" : "exec") +
                          "() requires at least 1 argument",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      const size_t stackSize = CurrentStack().Size();
      const auto &codeSlot = CurrentStack()[stackSize - argsSize];
      if (codeSlot.Type() != SlotString) {
        throw TypeError("" +
                          std::string(intrinsicSlot.GetIntrinsic() == intrinsic::IntrinsicType_eval ? "eval" : "exec") +
                          "() requires a string as first argument",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      Object *globalDict = nullptr;
      Object *localDict = nullptr;
      if (argsSize >= 2) {
        const auto &globalSlot = CurrentStack()[stackSize - argsSize + 1];
        if (globalSlot.Type() == SlotObject && globalSlot.GetPtr() != nullptr) {
          Object *obj = static_cast<Object *>(globalSlot.GetPtr());
          if (obj->dictData != nullptr) {
            globalDict = obj;
          }
        } else if (globalSlot.Type() != SlotVoid) {
          throw TypeError("second argument must be a dict or void", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        if (argsSize >= 3) {
          if (globalSlot.Type() == SlotVoid) {
            // If globals is void, locals must also be void
            if (CurrentStack()[stackSize - argsSize + 2].Type() != SlotVoid) {
              throw TypeError("locals cannot be provided without globals", GetCurrentFileName(), GetCurrentLineno(),
                              GetCurrentColStart(), GetCurrentColLen());
            }
          } else {
            const auto &localSlot = CurrentStack()[stackSize - argsSize + 2];
            if (localSlot.Type() == SlotObject && localSlot.GetPtr() != nullptr) {
              Object *obj = static_cast<Object *>(localSlot.GetPtr());
              if (obj->dictData != nullptr) {
                localDict = obj;
              }
            } else if (localSlot.Type() != SlotVoid) {
              throw TypeError("third argument must be a dict or void", GetCurrentFileName(), GetCurrentLineno(),
                              GetCurrentColStart(), GetCurrentColLen());
            }
          }
        }
      }
      const bool isEval = (intrinsicSlot.GetIntrinsic() == intrinsic::IntrinsicType_eval);
      Slot evalResult = EvalOrExec(codeSlot.GetString()->c_str(), globalDict, localDict, isEval);
      if (isEval) {
        resultSlot = std::move(evalResult);
      }
      break;
    }
    case intrinsic::IntrinsicType_readLine: {
      // Flush stdout before reading input to ensure prompt is visible
      std::cout << std::flush;

      // Accept 0 or 1 int argument (maxDisplayWidth)
      if (argsSize >= 1) {
        const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
        if (arg.Type() != SlotInt) {
          throw TypeError("readLine() argument must be int", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
      }
      if (argsSize > 1) {
        throw TypeError("readLine() takes 0 or 1 arguments", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }

      // Check input queue first (for testing via feedInput). ConsumeInputQueueLine
      // accumulates single-character console keystrokes into one line until a
      // CR/LF appears; multi-character entries (feedInput, pipe chunks) are
      // complete lines. It returns kBlock when no complete line is available -
      // then the coroutine blocks below (a terminator-less keystroke fragment
      // is restored to the queue and resumed after more input).
      std::string line;
      QueueLineResult qResult = ConsumeInputQueueLine(line);
      if (qResult == QueueLineResult::kEof) {
        // EOF contract (unified across all read paths): readLine returns
        // void -- the same sentinel readRaw maps to void. The historical
        // "" result here (pinned by the pre-reform test_feedInput) was the
        // queue-path/getline-path disagreement this unification removes.
        resultSlot = Slot::Void();
        break;
      }
      if (qResult == QueueLineResult::kLine) {
        resultSlot = Slot::String(MakeDataString(std::move(line)));
        break;
      }
      // kBlock: no complete line available.
      if (E().currentCoro_ != nullptr) {
#if !defined(_WIN32)
        // Sync-safe stdin (regular file / non-tty char device, e.g. the
        // per-test `< file` redirects or `< /dev/null`) is read
        // synchronously BEFORE any event registration -- event-driven
        // waiting never delivers EOF for these on macOS (kqueue accepts
        // the registration but the EOF/state edge after the buffered data
        // is consumed never arrives; see StdinReadsSync). Synchronous
        // line read with the readLine keep-terminator contract: a
        // '\n'-terminated line keeps it, a terminator-less last fragment is
        // returned bare, and EOF with no bytes maps to void.
        if (StdinReadsSync()) {
          // Keep-terminator contract on the redirected-file path: the line
          // keeps its terminator, a terminator-less last fragment is
          // returned bare, and EOF with no bytes maps to void (empty result
          // here). Queued feedInput bytes are consumed first (FIFO) and the
          // stream-sourced bytes are BOM-stripped -- see the helper.
          std::string fline = SyncReadLineKeepTerminator();
          if (fline.empty()) {
            resultSlot = Slot::Void();
          } else {
            resultSlot = Slot::String(MakeDataString(std::move(fline)));
          }
          break;
        }
#endif
        // Register the stdin watcher for real stdin events (tty / pipe /
        // socket; regular files were handled above). Posted to the main
        // loop: parks run on worker threads in the parallel runtime.
        EnsureStdinWatcher();
        // Arm the teardown flush BEFORE the coro becomes CAS-wakeable: a
        // waker that wins the WAITING->READY transition below reads
        // parkTeardown==true and defers to the slice-end flush instead of
        // enqueueing a frame whose stack is still live in this exec.
        E().currentCoro_->parkTeardown.store(true, std::memory_order_seq_cst);
        QueueLineResult reResult;
        std::string reLine;
        {
          // Decide, mark WAITING, and register in ONE stdinMutex_ critical
          // section: a push landing between the kBlock above and the
          // registration would otherwise queue bytes while the pusher's
          // waiter take (which ran in between) found nobody to wake - the
          // reader parks forever with data already queued. Marking WAITING
          // inside the lock before push_back also closes the registration-
          // to-park window: a pusher that takes the waiter right after the
          // unlock sees WAITING and its CAS wake succeeds, so no wake can
          // be rejected against a still-READY registration.
          std::lock_guard<std::mutex> stdinLock(stdinMutex_);
          reResult = ConsumeInputQueueLineLocked(reLine);
          if (reResult == QueueLineResult::kBlock) {
            E().currentCoro_->ForceState(CORO_WAITING);
            stdinBlockedCoros_.push_back(E().currentCoro_);
          }
        }
        if (reResult == QueueLineResult::kLine) {
          resultSlot = Slot::String(MakeDataString(std::move(reLine)));
          break;
        }
        if (reResult == QueueLineResult::kEof) {
          resultSlot = Slot::Void();
          break;
        }
        E().currentCoro_->retryPc = E().frame_->pc - 1;
        E().coroYieldRequested_ = true;
        resultSlot = Slot::Void();
        break;
      }
      // Non-coroutine fallback. VM::Run wraps entry code in mainCoro
      // (RunCoroUntilDone), so script execution always dispatches intrinsics
      // with E().currentCoro_ != nullptr -- this branch exists for EMBEDDERS
      // that drive the VM without that coroutine wrapper. Do NOT delete it
      // as "unreachable": the historic getline/isatty branches were removed
      // exactly that way once, and readLine then silently returned void
      // here -- indistinguishable from EOF and undebuggable. The fallback
      // must block on a real synchronous read with the SAME contract as the
      // coroutine path (keep-terminator line, void at EOF), working for
      // every stdin kind (console / pipe / regular file) on every platform
      // -- SyncReadByte provides the platform split.
      std::string fline = SyncReadLineKeepTerminator();
      if (fline.empty()) {
        resultSlot = Slot::Void();
      } else {
        resultSlot = Slot::String(MakeDataString(std::move(fline)));
      }
      break;
    }
    case intrinsic::IntrinsicType_type: {
      if (argsSize != 1) {
        throw TypeError("type() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotBool:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotBool));
          break;
        case SlotInt:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotInt));
          break;
        case SlotFloat:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotFloat));
          break;
        case SlotString:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotString));
          break;
        case SlotBytes:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotBytes));
          break;
        case SlotFunction:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotFunction));
          break;
        case SlotGraph:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotGraph));
          break;
        case SlotClass:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotClass));
          break;
        case SlotModule:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotModule));
          break;
        case SlotObject: {
          Object *obj = static_cast<Object *>(arg.GetPtr());
          if (obj->listData) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("list"));
          } else if (obj->setData) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("set"));
          } else if (obj->dictData) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("dict"));
          } else if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() &&
                     codes_[obj->classCodeIndex].type == CodeClass) {
            // User-class instance: report the class's own name (mirrors the
            // native convention type(e).name == "Exception", SPEC 27.1).
            resultSlot = Slot::MakeTypeType(CachedTypeName(codes_[obj->classCodeIndex].name.c_str()));
          } else if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() &&
                     codes_[obj->classCodeIndex].type == CodeModule) {
            resultSlot = Slot::MakeTypeType(SlotTypeName(SlotModule));
          } else if (obj->generatorHf != nullptr) {
            // Built-in sync/generator payloads carry their own SPEC type
            // names (13.9.1 "generator", 13.12 "channel", 13.13 lowercase
            // primitives) instead of the plain "object" fallback.
            resultSlot = Slot::MakeTypeType(CachedTypeName("generator"));
          } else if (obj->chanData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("channel"));
          } else if (obj->mutexData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("mutex"));
          } else if (obj->atomicData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("atomic"));
          } else if (obj->waitData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("waitGroup"));
          } else if (obj->scopeData != nullptr) {
            resultSlot = Slot::MakeTypeType(CachedTypeName("coScope"));
          } else {
            resultSlot = Slot::MakeTypeType(CachedTypeName("object"));
          }
          break;
        }
        case SlotVoid:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotVoid));
          break;
        case SlotTensor:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotTensor));
          break;
        case SlotOps:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotOps));
          break;
        case SlotIntrinsic:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotIntrinsic));
          break;
        case SlotTypeType:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotTypeType));
          break;
        case SlotException: {
          auto *info = static_cast<ExceptionInfo *>(arg.GetPtr());
          if (info != nullptr && !info->className.empty()) {
            resultSlot = Slot::MakeTypeType(CachedTypeName(info->className.c_str()));
          } else {
            resultSlot = Slot::MakeTypeType(CachedTypeName("exception"));
          }
          break;
        }
        case SlotCoro:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotCoro));
          break;
        case SlotNativeFunc:
          // Native module functions report the same type name as ALang
          // functions - they are callable values of the same kind.
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotFunction));
          break;
        case SlotIterator:
          resultSlot = Slot::MakeTypeType(SlotTypeName(SlotIterator));
          break;
        default:
          resultSlot = Slot::MakeTypeType(CachedTypeName("unknown"));
          break;
      }
      break;
    }
    case intrinsic::IntrinsicType_len: {
      if (argsSize != 1) {
        throw TypeError("len() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      switch (arg.Type()) {
        case SlotString:
          // strings are codepoint sequences; len(s) returns the codepoint
          // count. For byte length use
          // s.byteLen.
          resultSlot = Slot::Int(arg.GetString() ? static_cast<ssize_t>(arg.GetString()->CodepointCount()) : 0);
          break;
        case SlotBytes:
          resultSlot = Slot::Int(arg.GetBytes() ? static_cast<ssize_t>(arg.GetBytes()->ByteLen()) : 0);
          break;
        case SlotObject: {
          ContainerGuard containerGuard(*this);
          Object *obj = static_cast<Object *>(arg.GetPtr());
          if (obj->listData) {
            resultSlot = Slot::Int(static_cast<ssize_t>(obj->listData->Len()));
          } else if (obj->dictData) {
            resultSlot = Slot::Int(static_cast<ssize_t>(obj->dictData->entries.Size()));
          } else if (obj->setData) {
            resultSlot = Slot::Int(static_cast<ssize_t>(obj->setData->members.Size()));
          } else {
            auto *lenFound = obj->attrs.Find(LenNameId());
            if (lenFound == nullptr && !obj->flatAttrs.empty() && obj->classCodeIndex > 0 &&
                obj->classCodeIndex < codes_.size()) {
              LazyPopulateAttrs(obj, codes_[obj->classCodeIndex]);
              lenFound = obj->attrs.Find(LenNameId());
            }
            if (lenFound != nullptr && lenFound->Type() == SlotInt) {
              resultSlot = Slot::Int(lenFound->GetInt());
            } else {
              throw TypeError("object has no length", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
            }
          }
          break;
        }
        default:
          throw TypeError(std::string("len() requires str, list, dict, set, or object, got ") + GetSlotTypeStr(arg),
                          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      break;
    }
    case intrinsic::IntrinsicType_range: {
      if (argsSize < 1 || argsSize > 3) {
        throw TypeError("range() requires 1-3 arguments", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      int64_t start = 0, end = 0, step = 1;
      auto argStart = CurrentStack().Size() - argsSize;
      if (argsSize == 1) {
        const auto &nSlot = CurrentStack()[argStart];
        if (nSlot.Type() != SlotInt) {
          throw TypeError("range() requires int arguments", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        end = nSlot.GetInt();
      } else if (argsSize == 2) {
        const auto &sSlot = CurrentStack()[argStart];
        const auto &eSlot = CurrentStack()[argStart + 1];
        if (sSlot.Type() != SlotInt || eSlot.Type() != SlotInt) {
          throw TypeError("range() requires int arguments", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        start = sSlot.GetInt();
        end = eSlot.GetInt();
      } else {
        const auto &sSlot = CurrentStack()[argStart];
        const auto &eSlot = CurrentStack()[argStart + 1];
        const auto &stSlot = CurrentStack()[argStart + 2];
        if (sSlot.Type() != SlotInt || eSlot.Type() != SlotInt || stSlot.Type() != SlotInt) {
          throw TypeError("range() requires int arguments", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        start = sSlot.GetInt();
        end = eSlot.GetInt();
        step = stSlot.GetInt();
        if (step == 0) {
          throw ValueError("range() step cannot be zero", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
        }
      }
      Object *listObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(listObj));
      auto &gc = GcCollector::instance();
      gc.AddTempRoot(reinterpret_cast<GcHeader *>(listObj));
      listObj->className = "list";
      listObj->classCodeIndex = 0;
      List *listData = GcNew<List>();
      listObj->listData = listData;
      // Span computed in unsigned arithmetic: (end - start) in signed math
      // overflows for extreme bounds (e.g. start = INT64_MIN, end near
      // INT64_MAX). Reserve is capped - a count beyond kMaxReserve would
      // allocate hundreds of MB up front for a range the loop itself will
      // only reach if the machine has that much memory anyway.
      static constexpr int64_t kMaxReserve = 1LL << 26;
      const auto reserveCount = [](uint64_t span, int64_t stepAbs) -> size_t {
        const uint64_t count = span / static_cast<uint64_t>(stepAbs) + (span % static_cast<uint64_t>(stepAbs) ? 1 : 0);
        return count <= static_cast<uint64_t>(kMaxReserve) ? static_cast<size_t>(count) : 0;
      };
      if (step > 0 && start < end) {
        const uint64_t span = static_cast<uint64_t>(end) - static_cast<uint64_t>(start);
        const size_t res = reserveCount(span, step);
        if (res > 0) {
          listData->intElements.reserve(res);
        }
        for (int64_t i = start; i < end; i += step) {
          listData->intElements.push_back(i);
        }
      } else if (step < 0 && start > end) {
        const uint64_t span = static_cast<uint64_t>(start) - static_cast<uint64_t>(end);
        const size_t res = reserveCount(span, -step);
        if (res > 0) {
          listData->intElements.reserve(res);
        }
        for (int64_t i = start; i > end; i += step) {
          listData->intElements.push_back(i);
        }
      }
      resultSlot = Slot::MakeObject(listObj);
      gc.RemoveTempRoot(reinterpret_cast<GcHeader *>(listObj));
      GcUnref(reinterpret_cast<GcHeader *>(listObj));
      break;
    }
    case intrinsic::IntrinsicType_chr: {
      if (argsSize != 1) {
        throw TypeError("chr() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotInt) {
        throw TypeError("chr() requires int argument", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      char buf[5] = {};
      const int64_t v64 = arg.GetInt();
      // Full int64 arguments are now reachable via heap-boxed values; the
      // old int32 truncation silently wrapped chr(2^32 + 65) into 'A' and
      // out-of-range codes produced an empty string. Validate instead.
      if (v64 < 0 || v64 > 0x10FFFF) {
        ValueError ex("chr() argument out of Unicode range: expected 0..0x10FFFF, got: " + ToString(arg),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const int v = static_cast<int>(v64);
      int len = 0;
      if (v < 0x80) {
        buf[0] = static_cast<char>(v);
        len = 1;
      } else if (v < 0x800) {
        buf[0] = static_cast<char>(0xC0 | (v >> 6));
        buf[1] = static_cast<char>(0x80 | (v & 0x3F));
        len = 2;
      } else if (v < 0x10000) {
        buf[0] = static_cast<char>(0xE0 | (v >> 12));
        buf[1] = static_cast<char>(0x80 | ((v >> 6) & 0x3F));
        buf[2] = static_cast<char>(0x80 | (v & 0x3F));
        len = 3;
      } else if (v <= 0x10FFFF) {
        buf[0] = static_cast<char>(0xF0 | (v >> 18));
        buf[1] = static_cast<char>(0x80 | ((v >> 12) & 0x3F));
        buf[2] = static_cast<char>(0x80 | ((v >> 6) & 0x3F));
        buf[3] = static_cast<char>(0x80 | (v & 0x3F));
        len = 4;
      }
      // Explicit-length construction: the const char* constructor stops at the
      // first NUL byte, which turned chr(0) into an empty string - and any
      // feedInput(chr(0)) NUL-wakeup into a false EOF sentinel for readRaw.
      resultSlot = Slot::String(MakeDataString(std::string(buf, static_cast<size_t>(len))));
      break;
    }
    case intrinsic::IntrinsicType_ord: {
      if (argsSize != 1) {
        throw TypeError("ord() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotString) {
        throw TypeError("ord() requires string argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      // Size-based emptiness check: strlen() stops at a leading NUL byte and
      // would reject the valid 1-byte chr(0) string as "empty".
      if (arg.GetString()->ByteLen() == 0) {
        throw TypeError("ord() requires non-empty string", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      // Decode the first codepoint. Strings may carry raw bytes (readRaw
      // results): a byte that does not begin a complete valid sequence is
      // reported as U+FFFD (65533), matching the bytes.decode(replace)
      // policy and the len()/s[i] codepoint walk (ValidSeqLenAt). Never
      // reads past the string: the old lead-based decode dereferenced
      // c_str()[1..3] beyond a 1-byte truncated sequence (undefined
      // behavior; a lone 0xE4 read as ord 16384 = its lead nibble bits plus
      // out-of-bounds garbage).
      const GcStrData &ordStr = arg.GetString()->data;
      size_t seqLen = ValidSeqLenAt(std::string_view(ordStr.data(), ordStr.size()), 0);
      if (seqLen == 1) {
        unsigned char uc = static_cast<unsigned char>(ordStr[0]);
        if (uc < 0x80) {
          resultSlot = Slot::Int(uc);
        } else {
          resultSlot = Slot::Int(0xFFFD);
        }
      } else {
        unsigned char uc = static_cast<unsigned char>(ordStr[0]);
        if (seqLen == 2) {
          resultSlot = Slot::Int(((uc & 0x1F) << 6) | (static_cast<unsigned char>(ordStr[1]) & 0x3F));
        } else if (seqLen == 3) {
          resultSlot = Slot::Int(((uc & 0x0F) << 12) | ((static_cast<unsigned char>(ordStr[1]) & 0x3F) << 6) |
                                 (static_cast<unsigned char>(ordStr[2]) & 0x3F));
        } else {
          resultSlot = Slot::Int(((uc & 0x07) << 18) | ((static_cast<unsigned char>(ordStr[1]) & 0x3F) << 12) |
                                 ((static_cast<unsigned char>(ordStr[2]) & 0x3F) << 6) |
                                 (static_cast<unsigned char>(ordStr[3]) & 0x3F));
        }
      }
      break;
    }
    case intrinsic::IntrinsicType_abs: {
      if (argsSize != 1) {
        throw TypeError("abs() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() == SlotInt) {
        // Unsigned negate: std::abs(INT64_MIN) is UB; two's-complement wrap
        // makes abs(INT64_MIN) == INT64_MIN, matching the unary-minus
        // semantics for the same value.
        resultSlot =
          Slot::Int(arg.GetInt() < 0 ? static_cast<int64_t>(0 - static_cast<uint64_t>(arg.GetInt())) : arg.GetInt());
      } else if (arg.Type() == SlotFloat) {
        resultSlot = Slot::Float(std::fabs(arg.GetFloat()));
      } else {
        throw TypeError("abs() requires int or float argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      break;
    }
    case intrinsic::IntrinsicType_min:
    case intrinsic::IntrinsicType_max: {
      // min/max accept variadic numeric args or a single list.
      // int+int -> int; any float involved -> float.
      const bool wantMin = intrinsicSlot.GetIntrinsic() == intrinsic::IntrinsicType_min;
      if (argsSize == 0) {
        throw TypeError("min()/max() requires at least 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      bool have = false;
      bool allInt = true;
      int64_t bestInt = 0;
      double bestFloat = 0.0;
      auto consider = [&](const Slot &s) {
        if (s.Type() == SlotInt) {
          int64_t v = s.GetInt();
          if (!have) {
            have = true;
            allInt = true;
            bestInt = v;
            bestFloat = static_cast<double>(v);
            return;
          }
          if (allInt) {
            if (wantMin ? (v < bestInt) : (v > bestInt)) {
              bestInt = v;
            }
          } else {
            double d = static_cast<double>(v);
            if (wantMin ? (d < bestFloat) : (d > bestFloat)) {
              bestFloat = d;
            }
          }
        } else if (s.Type() == SlotFloat) {
          double d = s.GetFloat();
          if (!have) {
            have = true;
            allInt = false;
            bestFloat = d;
            return;
          }
          if (allInt) {
            allInt = false;
            bestFloat = wantMin ? std::min(static_cast<double>(bestInt), d) : std::max(static_cast<double>(bestInt), d);
          } else if (wantMin ? (d < bestFloat) : (d > bestFloat)) {
            bestFloat = d;
          }
        } else {
          throw TypeError("min()/max() requires int or float arguments", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
      };
      const auto &firstArg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (argsSize == 1 && firstArg.Type() == SlotObject && firstArg.GetObject() != nullptr &&
          firstArg.GetObject()->listData != nullptr) {
        List *arr = firstArg.GetObject()->listData;
        if (arr->Len() == 0) {
          ValueError ex("min()/max() argument is an empty sequence", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
        arr->FlushIntElements();
        for (const auto &elem : arr->elements) {
          consider(elem);
        }
      } else {
        for (size_t i = 0; i < argsSize; ++i) {
          consider(CurrentStack()[CurrentStack().Size() - argsSize + i]);
        }
      }
      if (allInt) {
        resultSlot = Slot::Int(bestInt);
      } else {
        resultSlot = Slot::Float(bestFloat);
      }
      break;
    }
    case intrinsic::IntrinsicType_exit: {
      // exit(code) throws SystemExit carrying .code (mirrors
      // sys.exit). Uncaught SystemExit terminates the process with `code`.
      if (argsSize > 1) {
        throw TypeError("exit() takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      int code = 0;
      if (argsSize == 1) {
        const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
        if (arg.Type() == SlotInt) {
          code = static_cast<int>(arg.GetInt());
        } else if (arg.Type() == SlotFloat) {
          code = static_cast<int>(arg.GetFloat());
        }
      }
      SystemExit err("SystemExit", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      err.setExtAttr("code", ExceptionAttrValue::FromInt(code));
      throw err;
    }
    case intrinsic::IntrinsicType_registerExitHandler: {
      // registerExitHandler(fn) registers a function to run at process exit
      // (normal return, SystemExit from exit(), or unhandled exception), before
      // GC release. Handlers run in LIFO order as fresh coroutines so they may
      // await; the result is discarded and an exception in one handler does not
      // prevent later handlers from running.
      if (argsSize != 1) {
        TypeError ex("registerExitHandler() takes exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotFunction) {
        TypeError ex("registerExitHandler() expects a function, got: " + std::string(GetSlotTypeStr(arg)),
                     GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      exitHandlers_.push_back(arg);
      resultSlot = Slot::Void();
      break;
    }
    case intrinsic::IntrinsicType_input: {
      // input(prompt=void) -> int|float|str|void: reads a line and auto-infers
      // type per SPEC 4.8.2/18.6: Quoted -> str, has '.' -> float, else int;
      // non-numeric unquoted text stays str. EOF returns void. Optional prompt
      // must be a string; it is printed to stdout before reading.
      if (argsSize > 1) {
        TypeError ex("input() takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
        throw ex;
      }
      if (argsSize == 1) {
        const auto &promptSlot = CurrentStack()[CurrentStack().Size() - argsSize];
        if (promptSlot.Type() != SlotString) {
          TypeError ex("input() prompt must be a string", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
        // Coroutine context: serialize the prompt with the cooperative
        // stdout writer (another coroutine may own an in-flight write,
        // possibly parked mid-string - a direct std::cout write here would
        // interleave and corrupt the remainder). The writer can also park
        // on a full buffer; both parks rewind the pc and the instruction
        // re-dispatches on wake, so inputPromptDone suppresses a second
        // prompt emission.
        if (E().currentCoro_ != nullptr && eventLoop_ != nullptr) {
          if (StdoutOwnershipWait()) {
            break;
          }
          if (!E().currentCoro_->inputPromptDone) {
            StdoutWriteState *st = TakeStdoutResumeState();
            if (st == nullptr) {
              st = new StdoutWriteState();
              st->data = promptSlot.GetString()->c_str();
            }
            if (!WriteStdoutCooperative(st)) {
              break;  // parked on a full buffer; resume continues the prompt
            }
            delete st;
            E().currentCoro_->inputPromptDone = true;
          }
        } else {
          std::cout << promptSlot.GetString()->c_str() << std::flush;
        }
      }
      // Auto-infer a Slot from a newline-stripped input line. Parsing helpers
      // reuse the int()/float() semantics (base-0 via std::stoll/strtod), but
      // a parse failure here degrades to a string, never throws.
      auto inferInputType = [this](const std::string &line, Slot &out) -> bool {
        if (line.empty()) {
          out = Slot::Void();
          return true;
        }
        // Quoted -> string (strip the surrounding quotes), including empty "".
        size_t n = line.size();
        if (n >= 2 && ((line[0] == '"' && line[n - 1] == '"') || (line[0] == '\'' && line[n - 1] == '\''))) {
          out = Slot::String(MakeDataString(line.substr(1, n - 2)));
          return true;
        }
        // Integer (with sign, no leading/trailing junk) -> int. A leading '0'
        // followed by a digit would be read as octal by std::stoll(base 0); the
        // common "0" case is fine, and bare "3.14" fails int, falling to float.
        if (!line.empty()) {
          char *end = nullptr;
          errno = 0;
          long long intVal = std::strtoll(line.c_str(), &end, 0);
          if (errno != ERANGE && end != nullptr && *end == '\0') {
            out = Slot::Int(static_cast<ssize_t>(intVal));
            return true;
          }
        }
        // Float (has a fraction or exponent) -> float.
        if (line.find('.') != std::string::npos || line.find('e') != std::string::npos ||
            line.find('E') != std::string::npos) {
          char *fend = nullptr;
          errno = 0;
          double fVal = std::strtod(line.c_str(), &fend);
          if (errno != ERANGE && fend != nullptr && *fend == '\0') {
            out = Slot::Float(fVal);
            return true;
          }
        }
        // Fallback: keep as a string.
        out = Slot::String(MakeDataString(std::string(line)));
        return true;
      };
      // Coroutine context: no data available - CoroBlock regardless of epoll support
      bool stdinEmpty = false;
      bool inputClosed = false;
      {
        std::lock_guard<std::mutex> stdinLock(stdinMutex_);
        inputClosed = inputClosed_;
        stdinEmpty = inputQueue_.empty();
      }
      if (stdinEmpty && E().currentCoro_ != nullptr) {
        if (inputClosed) {
          // Stream closed (feedInput(void) / real stdin EOF): untyped
          // input() returns void at EOF -- the primitive-family sentinel
          // (readRaw/readLine/input).
          E().currentCoro_->inputPromptDone = false;
          resultSlot = Slot::Void();
          break;
        }
#if !defined(_WIN32)
        // Sync-safe stdin: read synchronously (see StdinReadsSync --
        // the event path never delivers EOF for vnodes / EOF-less char
        // devices on macOS).
        if (StdinReadsSync()) {
          std::string str = ReadInputLine();
          // Strip trailing newline(s) - input() returns the line content
          // without the line terminator.
          while (!str.empty() && (str.back() == '\n' || str.back() == '\r')) {
            str.pop_back();
          }
          inferInputType(str, resultSlot);
          E().currentCoro_->inputPromptDone = false;
          break;
        }
#endif
        // Register the stdin watcher for real stdin events (tty / pipe /
        // socket; regular files were handled above). Posted to the main
        // loop: parks run on worker threads in the parallel runtime.
        EnsureStdinWatcher();
        // Arm the teardown flush before the coro becomes CAS-wakeable (see
        // the readLine park above for the ordering contract).
        E().currentCoro_->parkTeardown.store(true, std::memory_order_seq_cst);
        bool park = false;
        {
          // Register while still holding the lock that observed the empty
          // queue: a push landing between that check and the registration
          // must either be seen here (no park) or find this registration
          // when the pusher drains the waiters - anything else loses the
          // wakeup and parks the reader with data already queued. The
          // WAITING mark happens INSIDE the lock before push_back so a
          // pusher taking the waiter right after the unlock sees WAITING
          // and its CAS wake succeeds.
          std::lock_guard<std::mutex> stdinLock(stdinMutex_);
          if (inputQueue_.empty() && !inputClosed_) {
            E().currentCoro_->ForceState(CORO_WAITING);
            stdinBlockedCoros_.push_back(E().currentCoro_);
            park = true;
          }
        }
        if (park) {
          E().currentCoro_->retryPc = E().frame_->pc - 1;
          E().coroYieldRequested_ = true;
          resultSlot = Slot::Void();
          break;
        }
        // Data arrived between the empty check and the registration - fall
        // through to the queue consume below.
      }
      std::string str = ReadInputLine();
      // Strip trailing newline(s) - input() returns the line content
      // without the line terminator.
      while (!str.empty() && (str.back() == '\n' || str.back() == '\r')) {
        str.pop_back();
      }
      inferInputType(str, resultSlot);
      if (E().currentCoro_ != nullptr) {
        E().currentCoro_->inputPromptDone = false;
      }
      break;
    }
    case intrinsic::IntrinsicType_feedInput: {
      if (argsSize != 1) {
        throw TypeError("feedInput() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      std::vector<HeapFrame *> blocked;
      {
        std::lock_guard<std::mutex> stdinLock(stdinMutex_);
        if (arg.IsVoid()) {
          // feedInput(void) CLOSES the input stream: EOF for every reader
          // (readRaw/readLine/input -- all map it to void) and EOFError for
          // typed >:x slot reads. The pushed empty entry is an internal wake
          // token only -- "" is ordinary (reader-invisible) data, never EOF.
          inputClosed_ = true;
          inputQueue_.push_back(std::string());
        } else {
          inputQueue_.push_back(ToString(arg));
        }
        blocked.swap(stdinBlockedCoros_);
      }
      // Wake all coroutines blocked on stdin read (outside the lock: the wake
      // re-enqueues them into the scheduler).
      for (auto *hf : blocked) {
        CoroUnblock(hf, nullptr);
      }
      if (eventLoop_ != nullptr) {
        lang::StopEventLoop(eventLoop_);
      }
      resultSlot = Slot::Void();
      break;
    }
    case intrinsic::IntrinsicType_setRawMode: {
      if (argsSize != 1) {
        throw TypeError("setRawMode() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotBool) {
        throw TypeError("setRawMode() requires bool argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      if (arg.GetBool()) {
        EnableRaw();
      } else {
        DisableRaw();
      }
      resultSlot = Slot::Void();
      break;
    }
    case intrinsic::IntrinsicType_readRaw: {
      if (argsSize != 1) {
        throw TypeError("readRaw() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize];
      if (arg.Type() != SlotInt) {
        throw TypeError("readRaw() requires int argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      int n = std::max(1, static_cast<int>(arg.GetInt()));
      std::string buf;
      buf.reserve(n);
      // Check input queue first (for testing via feedInput). readRaw(n>1) may
      // span multiple queue entries (per-keystroke console records), so keep
      // consuming entries until n bytes are collected; an empty entry (EOF
      // sentinel) stops the read and stays queued for the next read.
      // DrainInputQueueBytes is stdinMutex_-guarded (parallel runtime: reader
      // coros and feedInput live on different threads).
      bool eofReached = false;
      {
        auto drained = DrainInputQueueBytes(static_cast<size_t>(n));
        buf = std::move(drained.first);
        eofReached = drained.second;
      }
      if (static_cast<size_t>(buf.size()) < static_cast<size_t>(n)) {
        if (eofReached) {
          // EOF sentinel reached with a partial buffer: the buffer is final.
          // Leave the sentinel queued so a subsequent read still sees EOF.
          if (buf.empty()) {
            resultSlot = Slot::Void();
          } else {
            resultSlot = Slot::String(MakeDataString(std::move(buf)));
          }
          break;
        }
        // Coroutine context: no data available - CoroBlock regardless of epoll support
        if (E().currentCoro_ != nullptr) {
#if !defined(_WIN32)
          // Sync-safe stdin (per-test `< file` redirects, `< /dev/null`)
          // is read synchronously on every POSIX platform, BEFORE any event
          // registration. A regular file carries all its data and its EOF at
          // the current offset; event-driven waiting is meaningless for it
          // and actively broken on macOS: kqueue ACCEPTS the vnode
          // registration and delivers the initial "readable" edge, but the
          // EOF/state change after the buffered data is consumed never
          // arrives -- the coroutine parked in RunEventLoop's kevent()
          // forever (stepped probe: 4 data reads OK, the EOF read hung;
          // sample stack: kevent blocked). Non-tty char devices
          // (`< /dev/null`) never deliver an EOF edge at all. Linux reaches
          // the same sync path because epoll rejects regular files outright
          // (and EOF-less char devices park there too). Windows keeps its
          // event path: WSAPoll skips STDIN, but PollStdinOnce handles
          // console/pipe/disk handles and delivers data AND the EOF sentinel
          // (verified: cmd `< file` redirect round-trips the full suite).
          if (StdinReadsSync()) {
            // FIFO ordering: queued feedInput data precedes file bytes.
            // `buf` holds any partial progress restored below; drain the
            // queue into it first (stdinMutex_-guarded), then top up from
            // the file.
            auto drained = DrainInputQueueBytes(static_cast<size_t>(n) - buf.size());
            buf += drained.first;
            LOG_D << "readRaw: SYNC-FILE loop enter n=" << n << " have=" << (int)buf.size() << CoroTag();
            while (static_cast<int>(buf.size()) < n) {
              int c = ReadByte();
              if (c == -1) {
                break;
              }
              buf += static_cast<char>(c);
            }
            LOG_D << "readRaw: SYNC-FILE loop exit n=" << n << " have=" << (int)buf.size() << CoroTag();
            if (buf.empty()) {
              resultSlot = Slot::Void();
            } else {
              resultSlot = Slot::String(MakeDataString(std::move(buf)));
            }
            break;
          }
#endif
          // Preserve partial progress across the block: the re-dispatched
          // readRaw starts with a fresh buffer, so restore what was already
          // consumed (plus any new entries) so the next pass consumes
          // everything up to n in one go.
          // Register the stdin watcher for real stdin events (tty / pipe /
          // socket; regular files were handled above). Posted to the main
          // loop: this park runs on a worker thread in the parallel runtime.
          EnsureStdinWatcher();
          // Arm the teardown flush before the coro becomes CAS-wakeable (see
          // the readLine park above for the ordering contract).
          E().currentCoro_->parkTeardown.store(true, std::memory_order_seq_cst);
          bool park = false;
          {
            // Restore the partial progress AND decide - both under the same
            // stdinMutex_ critical section that registers the waiter. A push
            // landing between the short drain above and the registration
            // would otherwise queue bytes while the pusher's waiter take
            // (which ran in between) found nobody to wake: the reader parks
            // forever with data already queued. Re-draining under the
            // registration lock closes that window - either it completes the
            // request (no park) or the queue is empty when this reader
            // registers, so every later push sees the registration.
            std::lock_guard<std::mutex> stdinLock(stdinMutex_);
            if (!buf.empty()) {
              inputQueue_.push_front(std::move(buf));
              buf.clear();
            }
            auto redrained = DrainInputQueueBytesLocked(static_cast<size_t>(n));
            buf = std::move(redrained.first);
            if (static_cast<size_t>(buf.size()) < static_cast<size_t>(n) && !redrained.second) {
              if (!buf.empty()) {
                inputQueue_.push_front(std::move(buf));
                buf.clear();
              }
              // WAITING mark inside the lock BEFORE registration: a pusher
              // taking the waiter right after the unlock sees WAITING and
              // its CAS wake succeeds (no rejected-against-READY window).
              E().currentCoro_->ForceState(CORO_WAITING);
              stdinBlockedCoros_.push_back(E().currentCoro_);
              LOG_D << "readRaw: park-register coro state=" << static_cast<int>(E().currentCoro_->state);
              park = true;
            }
          }
          if (park) {
            E().currentCoro_->retryPc = E().frame_->pc - 1;
            E().coroYieldRequested_ = true;
            resultSlot = Slot::Void();
            break;
          }
          // The re-drain satisfied the request or reached the EOF sentinel:
          // fall through to the result mapping below.
        } else {
          // Non-coroutine context: fall back to blocking read
          LOG_D << "readRaw: BLOCKING loop enter n=" << n << " have=" << (int)buf.size() << CoroTag();
          while (static_cast<int>(buf.size()) < n) {
            int c = ReadByte();
            if (c == -1) {
              break;
            }
            buf += static_cast<char>(c);
          }
          LOG_D << "readRaw: BLOCKING loop exit n=" << n << " have=" << (int)buf.size() << CoroTag();
        }
      }
      if (buf.empty()) {
        resultSlot = Slot::Void();
      } else {
        resultSlot = Slot::String(MakeDataString(std::move(buf)));
      }
      break;
    }
    case intrinsic::IntrinsicType_waitGroup: {
      Object *wgObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(wgObj));
      wgObj->className = "waitGroup";
      wgObj->classCodeIndex = 0;
      wgObj->waitData = new WaitGroupData();
      RegisterSyncPayload(wgObj);
      resultSlot = Slot::MakeObject(wgObj);
      GcUnref(reinterpret_cast<GcHeader *>(wgObj));
      break;
    }
    case intrinsic::IntrinsicType_waitAll: {
      resultSlot = IntrinsicWaitAll(
        SlotArgsView(argsSize > 0 ? CurrentStack().Data() + CurrentStack().Size() - argsSize : nullptr, argsSize));
      break;
    }
    case intrinsic::IntrinsicType_waitAny: {
      resultSlot = IntrinsicWaitAny(
        SlotArgsView(argsSize > 0 ? CurrentStack().Data() + CurrentStack().Size() - argsSize : nullptr, argsSize));
      break;
    }
    case intrinsic::IntrinsicType_channel: {
      if (argsSize > 1) {
        throw TypeError("channel([cap]) takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      int64_t cap = 0;
      if (argsSize == 1) {
        const Slot &capSlot = CurrentStack().Back();
        if (!capSlot.IsInt()) {
          throw TypeError("cap must be an int", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                          GetCurrentColLen());
        }
        cap = capSlot.GetInt();
        if (cap < 0) {
          throw ValueError("cap must be >= 0", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
        }
      }
      ChannelData *data = new ChannelData();
      data->cap = static_cast<size_t>(cap);
      Object *chanObj = GcNew<Object>();
      RegisterSyncPayload(chanObj);
      GcRef(reinterpret_cast<GcHeader *>(chanObj));
      chanObj->className = "channel";
      chanObj->classCodeIndex = 0;
      chanObj->chanData = data;
      resultSlot = Slot::MakeObject(chanObj);
      GcUnref(reinterpret_cast<GcHeader *>(chanObj));
      break;
    }
    case intrinsic::IntrinsicType_channelSelect: {
      resultSlot = IntrinsicChannelSelect(
        SlotArgsView(argsSize > 0 ? CurrentStack().Data() + CurrentStack().Size() - argsSize : nullptr, argsSize));
      break;
    }
    case intrinsic::IntrinsicType_panic: {
      if (argsSize != 1) {
        throw TypeError("panic(value) requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      IntrinsicPanic(CurrentStack().Back());
      break;
    }
    case intrinsic::IntrinsicType_recover: {
      if (argsSize != 0) {
        throw TypeError("recover() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      resultSlot = IntrinsicRecover();
      break;
    }
    case intrinsic::IntrinsicType_mutex: {
      if (argsSize != 0) {
        throw TypeError("mutex() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      {
        Object *m = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(m));
        m->className = "mutex";
        m->classCodeIndex = 0;
        m->mutexData = new MutexData();
        RegisterSyncPayload(m);
        resultSlot = Slot::MakeObject(m);
        GcUnref(reinterpret_cast<GcHeader *>(m));
      }
      break;
    }
    case intrinsic::IntrinsicType_atomic: {
      int64_t init = 0;
      if (argsSize > 1) {
        throw TypeError("atomic([v]) takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      if (argsSize == 1) {
        const Slot &v = CurrentStack().Back();
        if (!v.IsInt()) {
          throw TypeError("atomic initial value must be an int", GetCurrentFileName(), GetCurrentLineno(),
                          GetCurrentColStart(), GetCurrentColLen());
        }
        init = v.GetInt();
      }
      {
        Object *a = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(a));
        a->className = "atomic";
        a->classCodeIndex = 0;
        a->atomicData = new AtomicData();
        RegisterSyncPayload(a);
        a->atomicData->value.store(init, std::memory_order_release);
        resultSlot = Slot::MakeObject(a);
        GcUnref(reinterpret_cast<GcHeader *>(a));
      }
      break;
    }
    case intrinsic::IntrinsicType_coroutines: {
      if (argsSize != 0) {
        throw TypeError("coroutines() takes no arguments", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      {
        List *out = GcNew<List>();
        GcCollector::TempRootGuard outGuard(reinterpret_cast<GcHeader *>(out));
        out->intMode = false;
        Object *outObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(outObj));
        outObj->className = "list";
        outObj->classCodeIndex = 0;
        outObj->listData = out;
        DrainPendingWakes();
        std::vector<HeapFrame *> seen;
        auto pushCoro = [&](HeapFrame *hf) {
          if (hf == nullptr || hf == mainCoro_ || hf->isGenerator) {
            return;
          }
          if (hf->state == CORO_DONE) {
            return;
          }
          for (HeapFrame *s : seen) {
            if (s == hf) {
              return;
            }
          }
          seen.push_back(hf);
          out->elements.push_back(Slot::Coro(hf));
        };
        for (HeapFrame *hf : readyQueue_) {
          pushCoro(hf);
        }
        // Parallel runtime: scheduler-owned runnable coroutines live in the
        // scheduler queue, not readyQueue_; merge them (snapshot under the
        // scheduler lock). Completed coroutines are not tracked.
        if (sched_ != nullptr) {
          std::vector<HeapFrame *> snapshot;
          {
            std::lock_guard<std::mutex> lock(sched_->mu);
            snapshot.assign(sched_->globalQueue.begin(), sched_->globalQueue.end());
            for (const auto &dq : sched_->localQueues) {
              snapshot.insert(snapshot.end(), dq.begin(), dq.end());
            }
          }
          for (HeapFrame *hf : snapshot) {
            pushCoro(hf);
          }
        }
        // Parked coroutines: every CoroBlock park registers in
        // nativeParkedCoros_ (channel/mutex/waitGroup/select/sleep waits,
        // native module I/O, stdin/stdout blocking). Without this registry
        // the WAITING side of the coroutine population is invisible - a
        // leaked coroutine parked forever on a primitive never shows up in
        // a runnable-only snapshot (Go's NumGoroutine counts blocked
        // goroutines; issue-class gap found by the coro audit).
        {
          std::lock_guard<std::mutex> lock(parkedCorosMutex_);
          for (HeapFrame *hf : nativeParkedCoros_) {
            pushCoro(hf);
          }
        }
        // Observers parked on a result wait (MnParkForResult) register only
        // in their target's resultWaiters: harvest them transitively from
        // the already-collected frames. Waiter lists mutate under the
        // scheduler lock in the parallel runtime.
        if (sched_ != nullptr) {
          std::vector<HeapFrame *> frontier(seen);
          for (size_t depth = 0; depth < 8 && !frontier.empty(); ++depth) {
            std::vector<HeapFrame *> next;
            {
              std::lock_guard<std::mutex> lock(sched_->mu);
              for (HeapFrame *hf : frontier) {
                for (HeapFrame *w : hf->resultWaiters) {
                  if (w == nullptr || w == mainCoro_ || w->state == CORO_DONE || w->isGenerator) {
                    continue;
                  }
                  bool known = false;
                  for (HeapFrame *s : seen) {
                    if (s == w) {
                      known = true;
                      break;
                    }
                  }
                  if (!known) {
                    seen.push_back(w);
                    out->elements.push_back(Slot::Coro(w));
                    next.push_back(w);
                  }
                }
              }
            }
            frontier = std::move(next);
          }
        }
        Slot r = Slot::MakeObject(outObj);
        GcUnref(reinterpret_cast<GcHeader *>(outObj));
        resultSlot = r;
      }
      break;
    }
    case intrinsic::IntrinsicType_coScope: {
      if (argsSize != 0) {
        throw TypeError("coScope() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      {
        Object *sc = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(sc));
        sc->className = "coScope";
        sc->classCodeIndex = 0;
        sc->scopeData = new ScopeData();
        RegisterSyncPayload(sc);
        resultSlot = Slot::MakeObject(sc);
        GcUnref(reinterpret_cast<GcHeader *>(sc));
      }
      break;
    }
    case intrinsic::IntrinsicType_println: {
      // println(...any) - variadic args, space-separated, with trailing
      // newline. Routed through the cooperative stdout writer like print:
      // a raw std::cout flush here would bypass the write-ownership
      // serialization and interleave with another coroutine's parked
      // mid-string stdout write.
      if (StdoutOwnershipWait()) {
        break;
      }
      const size_t stackSize = CurrentStack().Size();
      StdoutWriteState *st = TakeStdoutResumeState();
      if (st == nullptr) {
        st = new StdoutWriteState();
        for (size_t i = 0; i < argsSize; ++i) {
          if (i > 0) {
            st->data += ' ';
          }
          st->data += ToString(CurrentStack()[stackSize - argsSize + i]);
        }
        st->data += '\n';
      }
      if (WriteStdoutCooperative(st)) {
        delete st;
      }
      break;
    }
    case intrinsic::IntrinsicType_eprint: {
      // eprint(...any) - variadic args, space-separated, to stderr, no newline.
      const size_t stackSize = CurrentStack().Size();
      for (size_t i = 0; i < argsSize; ++i) {
        if (i > 0) {
          std::cerr << ' ';
        }
        std::cerr << ToString(CurrentStack()[stackSize - argsSize + i]);
      }
      std::cerr << std::flush;
      break;
    }
    case intrinsic::IntrinsicType_repr: {
      if (argsSize != 1) {
        TypeError ex("repr() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      resultSlot = Slot::String(MakeDataString(ReprValue(CurrentStack()[CurrentStack().Size() - 1])));
      break;
    }
    case intrinsic::IntrinsicType_isinstance: {
      if (argsSize != 2) {
        TypeError ex("isinstance() requires exactly 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &typeSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      const char *objType = GetSlotTypeStr(obj);
      bool match = false;
      std::string typeName;
      if (typeSlot.Type() == SlotString) {
        typeName = typeSlot.GetString()->c_str();
      } else if (typeSlot.Type() == SlotTypeType) {
        typeName = std::string(typeSlot.GetString()->c_str());
      } else if (typeSlot.Type() == SlotClass) {
        // Class-object argument (isinstance(d, Dog)): use the class's name.
        size_t typeCodeIdx =
          typeSlot.GetCallable() != nullptr ? static_cast<size_t>(typeSlot.GetCallable()->codeIndex) : 0;
        if (typeCodeIdx > 0 && typeCodeIdx < codes_.size() && codes_[typeCodeIdx].type == CodeClass) {
          typeName = codes_[typeCodeIdx].name;
        }
      } else if (typeSlot.Type() == SlotIntrinsic) {
        // Map intrinsic type enum to type name string
        intrinsic::IntrinsicType itype = typeSlot.GetIntrinsic();
        switch (itype) {
          case intrinsic::IntrinsicType_bool:
            typeName = "bool";
            break;
          case intrinsic::IntrinsicType_int:
            typeName = "int";
            break;
          case intrinsic::IntrinsicType_float:
            typeName = "float";
            break;
          case intrinsic::IntrinsicType_str:
            typeName = "str";
            break;
          case intrinsic::IntrinsicType_bytes:
            typeName = "bytes";
            break;
          case intrinsic::IntrinsicType_list:
            typeName = "list";
            break;
          case intrinsic::IntrinsicType_set:
            typeName = "set";
            break;
          case intrinsic::IntrinsicType_dict:
            typeName = "dict";
            break;
          case intrinsic::IntrinsicType_tensor:
            typeName = "tensor";
            break;
          case intrinsic::IntrinsicType_void:
            typeName = "void";
            break;
          case intrinsic::IntrinsicType_type:
            typeName = "type";
            break;
          default:
            typeName = "intrinsic";
            break;
        }
      }
      if (!typeName.empty()) {
        match = (strcmp(objType, typeName.c_str()) == 0);
        if (!match && obj.Type() == SlotObject) {
          Object *o = obj.GetObject();
          match = (o->className == typeName);
          // Subclass walk: a class instance passes isinstance of any ancestor
          // (SPEC builtin table: "t or one of its subclasses"). The chain is
          // resolved cross-module aware (base bindings live in the defining
          // module's namespace attrs).
          if (!match && o->classCodeIndex > 0 && o->classCodeIndex < codes_.size() &&
              codes_[o->classCodeIndex].type == CodeClass) {
            std::vector<size_t> toSearch{o->classCodeIndex};
            std::set<size_t> visited;
            while (!match && !toSearch.empty()) {
              size_t cur = toSearch.back();
              toSearch.pop_back();
              if (!visited.insert(cur).second) {
                continue;
              }
              if (cur != o->classCodeIndex && codes_[cur].name == typeName) {
                match = true;
                break;
              }
              for (const auto &baseName : codes_[cur].baseClassNames) {
                size_t baseIdx = FindBaseClassCodeIndex(cur, baseName);
                if (baseIdx != SIZE_MAX) {
                  toSearch.push_back(baseIdx);
                }
              }
            }
          }
        }
        if (!match && obj.Type() == SlotException) {
          match = IsExceptionSubclassOf(obj.GetException()->className, typeName);
        }
      }
      resultSlot = Slot::Bool(match);
      break;
    }
    case intrinsic::IntrinsicType_hasattr: {
      if (argsSize != 2) {
        TypeError ex("hasattr() requires exactly 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &nameSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      if (nameSlot.Type() != SlotString) {
        TypeError ex("hasattr() second argument must be a string", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const char *attrName = nameSlot.GetString()->c_str();
      bool found = false;
      if (obj.Type() == SlotObject) {
        Object *o = obj.GetObject();
        // SPEC sec.12.1.10: private members are outside the reflection
        // surface for external callers. The boolean probe reports them as
        // absent so existence itself does not leak (same soft form as
        // getattr's default).
        if (!(attrName[0] == '_' && !IsInternalObjectAccess(o))) {
          found = HasObjectAttr(o, attrName);
        }
      }
      resultSlot = Slot::Bool(found);
      break;
    }
    case intrinsic::IntrinsicType_getattr: {
      // getattr(obj, name [, default])
      if (argsSize < 2 || argsSize > 3) {
        TypeError ex("getattr() requires 2 or 3 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &nameSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      if (nameSlot.Type() != SlotString) {
        TypeError ex("getattr() second argument must be a string", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const char *attrName = nameSlot.GetString()->c_str();
      if (obj.Type() == SlotObject) {
        Object *o = obj.GetObject();
        Slot val;
        // SPEC sec.12.1.10: private members are invisible to external
        // reflection. The default (probing) form yields the default; the
        // direct form raises like the attribute instructions do.
        if (attrName[0] == '_' && !IsInternalObjectAccess(o)) {
          if (argsSize == 3) {
            resultSlot = CurrentStack()[CurrentStack().Size() - argsSize + 2];
          } else {
            CheckPrivateAccess(o, attrName);
          }
        } else if (FindObjectAttr(o, attrName, val)) {
          resultSlot = val;
        } else if (argsSize == 3) {
          resultSlot = CurrentStack()[CurrentStack().Size() - argsSize + 2];
        } else {
          AttributeError ex(std::string("object has no attribute '") + attrName + "'", GetCurrentFileName(),
                            GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
      } else {
        TypeError ex(std::string("getattr() not supported on type ") + GetSlotTypeStr(obj), GetCurrentFileName(),
                     GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      break;
    }
    case intrinsic::IntrinsicType_setattr: {
      if (argsSize != 3) {
        TypeError ex("setattr() requires exactly 3 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &nameSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      const auto &valSlot = CurrentStack()[CurrentStack().Size() - argsSize + 2];
      if (nameSlot.Type() != SlotString) {
        TypeError ex("setattr() second argument must be a string", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const char *attrName = nameSlot.GetString()->c_str();
      if (obj.Type() == SlotObject) {
        Object *o = obj.GetObject();
        // Same guard as the attribute store instruction: external private
        // writes are rejected instead of corrupting internal state.
        CheckPrivateAccess(o, attrName);
        SetObjectAttr(o, attrName, valSlot);
      } else {
        TypeError ex(std::string("setattr() not supported on type ") + GetSlotTypeStr(obj), GetCurrentFileName(),
                     GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      resultSlot = Slot::Void();
      break;
    }
    case intrinsic::IntrinsicType_delattr: {
      if (argsSize != 2) {
        TypeError ex("delattr() requires exactly 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &obj = CurrentStack()[CurrentStack().Size() - argsSize];
      const auto &nameSlot = CurrentStack()[CurrentStack().Size() - argsSize + 1];
      if (nameSlot.Type() != SlotString) {
        TypeError ex("delattr() second argument must be a string", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const char *attrName = nameSlot.GetString()->c_str();
      if (obj.Type() == SlotObject) {
        Object *o = obj.GetObject();
        // Same guard as the attribute instructions: external private removal
        // is rejected rather than silently succeeding on internal state.
        CheckPrivateAccess(o, attrName);
        if (!DelObjectAttr(o, attrName)) {
          AttributeError ex(std::string("object has no attribute '") + attrName + "'", GetCurrentFileName(),
                            GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
      } else {
        TypeError ex(std::string("delattr() not supported on type ") + GetSlotTypeStr(obj), GetCurrentFileName(),
                     GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      resultSlot = Slot::Void();
      break;
    }
    case intrinsic::IntrinsicType_hash: {
      if (argsSize != 1) {
        TypeError ex("hash() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      resultSlot = Slot::Int(static_cast<int64_t>(SlotHash()(val)));
      break;
    }
    case intrinsic::IntrinsicType_id: {
      if (argsSize != 1) {
        TypeError ex("id() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      // For objects, use the pointer address; for other types, use a hash
      if (val.Type() == SlotObject || val.Type() == SlotException) {
        resultSlot = Slot::Int(reinterpret_cast<int64_t>(val.GetPtr()));
      } else {
        resultSlot = Slot::Int(static_cast<int64_t>(SlotHash()(val)));
      }
      break;
    }
    case intrinsic::IntrinsicType_hex: {
      if (argsSize != 1) {
        TypeError ex("hex() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() != SlotInt) {
        TypeError ex("hex() argument must be an integer", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      int64_t n = val.GetInt();
      char buf[32];
      // LLP64 (Windows) has 32-bit unsigned long; widen to unsigned long long
      // so negative int64 renders as full 64-bit two's complement everywhere.
      snprintf(buf, sizeof(buf), "0x%llx", static_cast<unsigned long long>(n));
      resultSlot = Slot::InternedString(stringPool_.Intern(std::string(buf)));
      break;
    }
    case intrinsic::IntrinsicType_oct: {
      if (argsSize != 1) {
        TypeError ex("oct() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() != SlotInt) {
        TypeError ex("oct() argument must be an integer", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      int64_t n = val.GetInt();
      char buf[32];
      // LLP64 (Windows) has 32-bit unsigned long; widen to unsigned long long
      // so negative int64 renders as full 64-bit two's complement everywhere.
      snprintf(buf, sizeof(buf), "0o%llo", static_cast<unsigned long long>(n));
      resultSlot = Slot::InternedString(stringPool_.Intern(std::string(buf)));
      break;
    }
    case intrinsic::IntrinsicType_bin: {
      if (argsSize != 1) {
        TypeError ex("bin() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() != SlotInt) {
        TypeError ex("bin() argument must be an integer", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      int64_t n = val.GetInt();
      if (n == 0) {
        resultSlot = Slot::InternedString(stringPool_.Intern(std::string("0b0")));
      } else {
        std::string s = "0b";
        uint64_t un = static_cast<uint64_t>(n);
        int highest = 63;
        while (highest > 0 && !(un & (1ULL << highest))) {
          --highest;
        }
        for (int i = highest; i >= 0; --i) {
          s += (un & (1ULL << i)) ? '1' : '0';
        }
        resultSlot = Slot::InternedString(stringPool_.Intern(s));
      }
      break;
    }
    case intrinsic::IntrinsicType_sorted: {
      // sorted(arr, key=void, reverse=false) -> new sorted list (original unchanged)
      // SPEC: sorted(arr[, keyFn[, reverseBool]]); the key/reverse values may
      // also be passed as keyword arguments. A keyword argument that collides
      // with an already-filled positional slot is rejected.
      size_t totalSlots = argsSize;
      size_t sortedPosCount = posCount;
      size_t sortedKwCount = kwPairCount;
      bool reverseFlag = false;
      bool reverseFromPositional = false;
      Slot keySlot = Slot::Void();
      bool keyFromPositional = false;
      // Positional form: arg #1 is the key function, arg #2 the reverse flag.
      if (sortedPosCount >= 2) {
        const auto &posKey = CurrentStack()[CurrentStack().Size() - totalSlots + 1];
        if (posKey.Type() != SlotVoid) {
          keySlot = posKey;
          keyFromPositional = true;
        }
      }
      if (sortedPosCount >= 3) {
        const auto &posReverse = CurrentStack()[CurrentStack().Size() - totalSlots + 2];
        reverseFlag = IsTruthy(posReverse);
        reverseFromPositional = true;
      }
      if (sortedKwCount > 0) {
        // Scan kw pairs for "key"/"reverse".
        size_t kwStart = totalSlots - 2 * sortedKwCount;
        for (size_t i = 0; i < sortedKwCount; ++i) {
          const auto &nameSlot = CurrentStack()[CurrentStack().Size() - totalSlots + kwStart + 2 * i];
          const auto &valSlot = CurrentStack()[CurrentStack().Size() - totalSlots + kwStart + 2 * i + 1];
          if (nameSlot.Type() != SlotString) {
            TypeError ex("sorted() keyword argument name must be a string", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
          const std::string kwName = nameSlot.GetString()->c_str();
          if (kwName == "reverse") {
            if (reverseFromPositional) {
              TypeError ex("sorted() got multiple values for argument 'reverse'", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
            reverseFlag = IsTruthy(valSlot);
          } else if (kwName == "key") {
            if (keyFromPositional) {
              TypeError ex("sorted() got multiple values for argument 'key'", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
              throw ex;
            }
            keySlot = valSlot;
          } else {
            TypeError ex("sorted() got an unexpected keyword argument '" + kwName + "'", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            throw ex;
          }
        }
      }
      if (sortedPosCount < 1 || sortedPosCount > 3) {
        TypeError ex("sorted() requires 1 to 3 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - totalSlots];
      if (val.Type() != SlotObject || val.GetObject()->listData == nullptr) {
        TypeError ex("sorted() argument must be a list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
        throw ex;
      }
      List *src = val.GetObject()->listData;
      src->FlushIntElements();
      Object *sortedObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(sortedObj));
      GcCollector::TempRootGuard sortedGuard(reinterpret_cast<GcHeader *>(sortedObj));
      sortedObj->className = "list";
      sortedObj->classCodeIndex = 0;
      List *sortedData = GcNew<List>();
      sortedObj->listData = sortedData;
      sortedData->intMode = false;
      sortedData->elements.assign(src->elements.begin(), src->elements.end());
      // key=void: compare elements directly; otherwise compare key(elem).
      if (keySlot.Type() != SlotVoid) {
        if (keySlot.Type() != SlotIntrinsic && keySlot.Type() != SlotNativeFunc && keySlot.Type() != SlotFunction) {
          TypeError ex("sorted() key must be a function", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
        std::vector<Slot> keyCache;
        std::vector<GcHeader *> keyRoots;
        // The key results live in a C++ local across multiple allocations
        // (every key call can trigger a collection), so each one needs an
        // explicit temp root. The release MUST also run when the user key
        // function (or a comparator's ToString) throws - a skipped release
        // leaves a stale temp-root entry pointing at freed memory, and the
        // next collection traces that dangling registration.
        auto releaseKeyRoots = [&keyRoots]() {
          for (auto *h : keyRoots) {
            GcCollector::instance().RemoveTempRoot(h);
          }
          keyRoots.clear();
        };
        try {
          keyCache.reserve(sortedData->elements.size());
          for (size_t i = 0; i < sortedData->elements.size(); ++i) {
            std::vector<Slot> keyArgs = {sortedData->elements[i]};
            keyCache.emplace_back(CallSlotFunction(keySlot, keyArgs));
            if (auto *gc = keyCache.back().GcPtr(); gc != nullptr) {
              GcCollector::instance().AddTempRoot(gc);
              keyRoots.push_back(gc);
            }
          }
        } catch (...) {
          releaseKeyRoots();
          throw;
        }
        std::vector<size_t> order(sortedData->elements.size());
        for (size_t i = 0; i < order.size(); ++i) {
          order[i] = i;
        }
        // Key ranking (strict weak order); shared by both directions so that
        // reverse=true stays a stable sort (ties keep their original relative
        // order) instead of mirroring the ascending result.
        const bool rev = reverseFlag;
        auto keyLess = [](const Slot &ka, const Slot &kb) {
          if (ka.Type() == SlotInt && kb.Type() == SlotInt) {
            return ka.GetInt() < kb.GetInt();
          }
          if (ka.Type() == SlotFloat && kb.Type() == SlotFloat) {
            return ka.GetFloat() < kb.GetFloat();
          }
          if (ka.Type() == SlotInt && kb.Type() == SlotFloat) {
            return static_cast<double>(ka.GetInt()) < kb.GetFloat();
          }
          if (ka.Type() == SlotFloat && kb.Type() == SlotInt) {
            return ka.GetFloat() < static_cast<double>(kb.GetInt());
          }
          return ToString(ka) < ToString(kb);
        };
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
          if (rev) {
            return keyLess(keyCache[b], keyCache[a]);
          }
          return keyLess(keyCache[a], keyCache[b]);
        });
        // Rebuild the list in sorted order (List::elements uses a SlabAlloc
        // allocator, so rebuild in place rather than assigning a plain vector).
        std::vector<Slot, SlabAlloc<Slot>> reordered;
        reordered.reserve(order.size());
        for (size_t idx : order) {
          reordered.emplace_back(std::move(sortedData->elements[idx]));
        }
        sortedData->elements = std::move(reordered);
        releaseKeyRoots();
      } else {
        if (reverseFlag) {
          std::stable_sort(sortedData->elements.begin(), sortedData->elements.end(), [](const Slot &a, const Slot &b) {
            if (a.Type() == SlotInt && b.Type() == SlotInt) {
              return a.GetInt() > b.GetInt();
            }
            if (a.Type() == SlotFloat && b.Type() == SlotFloat) {
              return a.GetFloat() > b.GetFloat();
            }
            if (a.Type() == SlotInt && b.Type() == SlotFloat) {
              return static_cast<double>(a.GetInt()) > b.GetFloat();
            }
            if (a.Type() == SlotFloat && b.Type() == SlotInt) {
              return a.GetFloat() > static_cast<double>(b.GetInt());
            }
            return ToString(a) > ToString(b);
          });
        } else {
          std::stable_sort(sortedData->elements.begin(), sortedData->elements.end(), [](const Slot &a, const Slot &b) {
            if (a.Type() == SlotInt && b.Type() == SlotInt) {
              return a.GetInt() < b.GetInt();
            }
            if (a.Type() == SlotFloat && b.Type() == SlotFloat) {
              return a.GetFloat() < b.GetFloat();
            }
            if (a.Type() == SlotInt && b.Type() == SlotFloat) {
              return static_cast<double>(a.GetInt()) < b.GetFloat();
            }
            if (a.Type() == SlotFloat && b.Type() == SlotInt) {
              return a.GetFloat() < static_cast<double>(b.GetInt());
            }
            return ToString(a) < ToString(b);
          });
        }
      }
      resultSlot = Slot::MakeObject(sortedObj);
      GcUnref(reinterpret_cast<GcHeader *>(sortedObj));
      break;
    }
    case intrinsic::IntrinsicType_reversed: {
      if (argsSize != 1) {
        TypeError ex("reversed() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() != SlotObject || val.GetObject() == nullptr || val.GetObject()->listData == nullptr) {
        TypeError ex("reversed() argument must be a list", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      // reversed() returns a lazy backward iterator (SPEC section 18.6). The
      // source list is kept alive by GC tracing (Iterator.container), so no
      // refcount hold is needed - matching the iter() intrinsic.
      List *src = val.GetObject()->listData;
      src->FlushIntElements();
      Iterator *it = CreateIterator(IteratorReversed, reinterpret_cast<GcHeader *>(src));
      GcRef(reinterpret_cast<GcHeader *>(it));
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_enumerate: {
      if (argsSize < 1 || argsSize > 2) {
        TypeError ex("enumerate() requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - argsSize];
      int64_t start = 0;
      if (argsSize == 2) {
        const auto &startSlot = CurrentStack()[CurrentStack().Size() - 1];
        if (startSlot.Type() == SlotInt) {
          start = startSlot.GetInt();
        }
      }
      // Lazy path: any iterator source (including generators via iter()).
      // Wraps in IteratorEnumerate, yielding [index, value] pairs per step.
      if (val.Type() == SlotIterator || IsGeneratorObject(val)) {
        Slot sourceSlot;
        if (IsGeneratorObject(val)) {
          sourceSlot = MakeGeneratorIteratorSlot(static_cast<Object *>(val.GetPtr()));
        } else {
          sourceSlot = val;
        }
        Iterator *it = CreateIterator(IteratorEnumerate, nullptr);
        GcRef(reinterpret_cast<GcHeader *>(it));
        it->slots.push_back(sourceSlot);
        it->slots.push_back(Slot::Int(start));
        resultSlot = Slot::MakeIterator(it);
        GcUnref(reinterpret_cast<GcHeader *>(it));
        break;
      }
      if (val.Type() != SlotObject || val.GetObject()->listData == nullptr) {
        TypeError ex("enumerate() first argument must be a list, iterator or generator", GetCurrentFileName(),
                     GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      List *src = val.GetObject()->listData;
      src->FlushIntElements();
      Object *resultObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(resultObj));
      GcCollector::TempRootGuard resultObjGuard4(reinterpret_cast<GcHeader *>(resultObj));
      resultObj->className = "list";
      resultObj->classCodeIndex = 0;
      List *resultData = GcNew<List>();
      GcCollector::TempRootGuard resultDataGuard2(reinterpret_cast<GcHeader *>(resultData));
      resultObj->listData = resultData;
      resultData->intMode = false;
      for (size_t i = 0; i < src->elements.size(); ++i) {
        Object *pairObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(pairObj));
        GcCollector::TempRootGuard pairObjGuard(reinterpret_cast<GcHeader *>(pairObj));
        pairObj->className = "list";
        pairObj->classCodeIndex = 0;
        List *pairData = GcNew<List>();
        pairObj->listData = pairData;
        pairData->intMode = false;
        pairData->elements.push_back(Slot::Int(static_cast<int64_t>(start + i)));
        pairData->elements.push_back(src->elements[i]);
        resultData->elements.push_back(Slot::MakeObject(pairObj));
        GcUnref(reinterpret_cast<GcHeader *>(pairObj));
      }
      resultSlot = Slot::MakeObject(resultObj);
      GcUnref(reinterpret_cast<GcHeader *>(resultObj));
      break;
    }
    case intrinsic::IntrinsicType_zip: {
      if (argsSize < 2) {
        TypeError ex("zip() requires at least 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      size_t minLen = SIZE_MAX;
      for (size_t i = 0; i < argsSize; ++i) {
        const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize + i];
        if (arg.Type() != SlotObject || arg.GetObject()->listData == nullptr) {
          TypeError ex("zip() arguments must be lists", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
          throw ex;
        }
        arg.GetObject()->listData->FlushIntElements();
        size_t len = arg.GetObject()->listData->Len();
        if (len < minLen) {
          minLen = len;
        }
      }
      Object *resultObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(resultObj));
      GcCollector::TempRootGuard resultObjGuard3(reinterpret_cast<GcHeader *>(resultObj));
      resultObj->className = "list";
      resultObj->classCodeIndex = 0;
      List *resultData = GcNew<List>();
      GcCollector::TempRootGuard resultDataGuard(reinterpret_cast<GcHeader *>(resultData));
      resultObj->listData = resultData;
      resultData->intMode = false;
      for (size_t i = 0; i < minLen; ++i) {
        Object *tupleObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(tupleObj));
        GcCollector::TempRootGuard tupleObjGuard(reinterpret_cast<GcHeader *>(tupleObj));
        tupleObj->className = "list";
        tupleObj->classCodeIndex = 0;
        List *tupleData = GcNew<List>();
        tupleObj->listData = tupleData;
        tupleData->intMode = false;
        for (size_t j = 0; j < argsSize; ++j) {
          const auto &arg = CurrentStack()[CurrentStack().Size() - argsSize + j];
          List *srcList = arg.GetObject()->listData;
          tupleData->elements.push_back(srcList->elements[i]);
        }
        resultData->elements.push_back(Slot::MakeObject(tupleObj));
        GcUnref(reinterpret_cast<GcHeader *>(tupleObj));
      }
      resultSlot = Slot::MakeObject(resultObj);
      GcUnref(reinterpret_cast<GcHeader *>(resultObj));
      break;
    }
    case intrinsic::IntrinsicType_map: {
      if (argsSize != 2) {
        TypeError ex("map() requires exactly 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &funcSlot = CurrentStack()[CurrentStack().Size() - 2];
      const auto &listSlot = CurrentStack()[CurrentStack().Size() - 1];
      if (funcSlot.Type() != SlotIntrinsic && funcSlot.Type() != SlotNativeFunc && funcSlot.Type() != SlotFunction) {
        TypeError ex("map() first argument must be a function", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      // map() returns a lazy iterator (SPEC 18.6), not a materialized list.
      // The callback is stored in slots[0] and the source iterator in slots[1];
      // both are GC-traced via Iterator.slots. The source may be a List or an
      // existing iterator (lazy pipelines compose).
      Iterator *srcIt = SourceIteratorFromSlot(listSlot);
      if (srcIt == nullptr) {
        TypeError ex("map() second argument must be a list or iterator", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      Iterator *it = GcNew<Iterator>();
      GcRef(reinterpret_cast<GcHeader *>(it));
      it->kind = IteratorMap;
      it->index = 0;
      it->slots.push_back(funcSlot);  // copy of stack slot; refcounted callback
      it->slots.push_back(Slot::MakeIterator(srcIt));
      GcUnref(reinterpret_cast<GcHeader *>(srcIt));
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_filter: {
      if (argsSize != 2) {
        TypeError ex("filter() requires exactly 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &funcSlot = CurrentStack()[CurrentStack().Size() - 2];
      const auto &listSlot = CurrentStack()[CurrentStack().Size() - 1];
      if (funcSlot.Type() != SlotIntrinsic && funcSlot.Type() != SlotNativeFunc && funcSlot.Type() != SlotFunction) {
        TypeError ex("filter() first argument must be a function", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      // filter() returns a lazy iterator (SPEC 18.6). The predicate is stored
      // in slots[0] and the source iterator in slots[1]. The source may be a
      // List or an existing iterator (lazy pipelines compose).
      Iterator *srcIt = SourceIteratorFromSlot(listSlot);
      if (srcIt == nullptr) {
        TypeError ex("filter() second argument must be a list or iterator", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      Iterator *it = GcNew<Iterator>();
      GcRef(reinterpret_cast<GcHeader *>(it));
      it->kind = IteratorFilter;
      it->index = 0;
      it->slots.push_back(funcSlot);  // copy of stack slot; refcounted predicate
      it->slots.push_back(Slot::MakeIterator(srcIt));
      GcUnref(reinterpret_cast<GcHeader *>(srcIt));
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_sum: {
      if (argsSize < 1 || argsSize > 2) {
        TypeError ex("sum() requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - argsSize];
      List *arr = nullptr;
      Iterator *iter = nullptr;
      if (val.Type() == SlotObject && val.GetObject()->listData != nullptr) {
        arr = val.GetObject()->listData;
      } else if (val.Type() == SlotIterator) {
        iter = val.GetIterator();
      } else {
        TypeError ex("sum() argument must be a list or iterator", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      if (arr != nullptr) {
        arr->FlushIntElements();
      }
      bool allInt = true;
      double floatSum = 0.0;
      int64_t intSum = 0;
      // Optional start value (Python semantics: sum(iterable, start)).
      if (argsSize == 2) {
        const auto &start = CurrentStack()[CurrentStack().Size() - 1];
        if (start.Type() == SlotInt) {
          intSum += start.GetInt();
        } else if (start.Type() == SlotFloat) {
          allInt = false;
          floatSum += start.GetFloat();
        } else {
          TypeError ex("sum() start value must be a number", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
          throw ex;
        }
      }
      // Accumulate over a concrete list OR a lazy iterator (map/filter/
      // reversed/range/zip/enumerate...), matching Python's sum(iterable).
      auto accumulate = [&](const Slot &elem) {
        if (elem.Type() == SlotInt) {
          intSum += elem.GetInt();
        } else if (elem.Type() == SlotFloat) {
          allInt = false;
          floatSum += elem.GetFloat();
        } else {
          TypeError ex("sum() elements must be numbers", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
          throw ex;
        }
      };
      if (arr != nullptr) {
        for (const auto &elem : arr->elements) {
          accumulate(elem);
        }
      } else {
        try {
          Slot value;
          while (true) {
            AdvanceIterator(iter, value);
            accumulate(value);
          }
        } catch (Exception &ex) {
          if (ex.className() != "StopIteration") {
            throw;
          }
        }
      }
      if (allInt) {
        resultSlot = Slot::Int(intSum);
      } else {
        resultSlot = Slot::Float(floatSum + static_cast<double>(intSum));
      }
      break;
    }
    case intrinsic::IntrinsicType_any: {
      if (argsSize != 1) {
        TypeError ex("any() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() == SlotObject && val.GetObject()->listData != nullptr) {
        List *arr = val.GetObject()->listData;
        arr->FlushIntElements();
        for (const auto &elem : arr->elements) {
          if (IsTruthy(elem)) {
            resultSlot = Slot::Bool(true);
            break;
          }
        }
        if (resultSlot.Type() != SlotBool) {
          resultSlot = Slot::Bool(false);
        }
      } else {
        resultSlot = Slot::Bool(IsTruthy(val));
      }
      break;
    }
    case intrinsic::IntrinsicType_all: {
      if (argsSize != 1) {
        TypeError ex("all() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      if (val.Type() == SlotObject && val.GetObject()->listData != nullptr) {
        List *arr = val.GetObject()->listData;
        arr->FlushIntElements();
        bool allTrue = true;
        for (const auto &elem : arr->elements) {
          if (!IsTruthy(elem)) {
            allTrue = false;
            break;
          }
        }
        resultSlot = Slot::Bool(allTrue);
      } else {
        resultSlot = Slot::Bool(IsTruthy(val));
      }
      break;
    }
    case intrinsic::IntrinsicType_iter: {
      if (argsSize != 1) {
        TypeError ex("iter() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      // iter() on an existing iterator is the identity (Python semantics).
      if (val.Type() == SlotIterator) {
        resultSlot = val;
        break;
      }
      // iter() on a generator object wraps its frame in an IteratorGenerator
      // so the iterator protocol (for-in, map/filter/zip/enumerate) can drive
      // it through AdvanceIterator.
      if (IsGeneratorObject(val)) {
        resultSlot = MakeGeneratorIteratorSlot(static_cast<Object *>(val.GetPtr()));
        break;
      }
      IteratorKind kind = IteratorInvalid;
      GcHeader *container = nullptr;
      if (val.Type() == SlotObject) {
        Object *o = val.GetObject();
        if (o->listData != nullptr) {
          kind = IteratorList;
          container = reinterpret_cast<GcHeader *>(o->listData);
        } else if (o->dictData != nullptr) {
          kind = IteratorDict;
          container = reinterpret_cast<GcHeader *>(o->dictData);
        } else if (o->setData != nullptr) {
          kind = IteratorSet;
          container = reinterpret_cast<GcHeader *>(o->setData);
        }
      } else if (val.Type() == SlotString) {
        kind = IteratorStr;
        container = reinterpret_cast<GcHeader *>(val.GetString());
      } else if (val.Type() == SlotBytes) {
        kind = IteratorBytes;
        container = reinterpret_cast<GcHeader *>(val.GetBytes());
      }
      if (kind == IteratorInvalid) {
        TypeError ex(
          "iter() argument must be a list, dict, set, str, bytes or iterator, got: " + std::string(GetSlotTypeStr(val)),
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      Iterator *it = CreateIterator(kind, container);
      GcRef(reinterpret_cast<GcHeader *>(it));
      resultSlot = Slot::MakeIterator(it);
      GcUnref(reinterpret_cast<GcHeader *>(it));
      break;
    }
    case intrinsic::IntrinsicType_next: {
      if (argsSize != 1) {
        TypeError ex("next() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      // next() on a generator object steps it directly (no wrapper needed).
      if (IsGeneratorObject(val)) {
        resultSlot = DriveGeneratorStep(static_cast<Object *>(val.GetPtr())->generatorHf);
        break;
      }
      if (val.Type() != SlotIterator) {
        TypeError ex("next() argument must be an iterator, got: " + std::string(GetSlotTypeStr(val)),
                     GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      AdvanceIterator(val.GetIterator(), resultSlot);
      break;
    }
    case intrinsic::IntrinsicType_callable: {
      if (argsSize != 1) {
        TypeError ex("callable() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      bool isCallable = (val.Type() == SlotIntrinsic || val.Type() == SlotFunction || val.Type() == SlotNativeFunc ||
                         val.Type() == SlotGraph || val.Type() == SlotClass);
      resultSlot = Slot::Bool(isCallable);
      break;
    }
    case intrinsic::IntrinsicType_dir: {
      if (argsSize != 1) {
        TypeError ex("dir() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      Object *namesObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(namesObj));
      GcCollector::TempRootGuard namesObjGuard(reinterpret_cast<GcHeader *>(namesObj));
      namesObj->className = "list";
      namesObj->classCodeIndex = 0;
      List *namesData = GcNew<List>();
      namesObj->listData = namesData;
      namesData->intMode = false;
      if (val.Type() == SlotObject) {
        Object *o = val.GetObject();
        if (o->classCodeIndex > 0 && o->classCodeIndex < codes_.size()) {
          LazyPopulateAttrs(o, codes_[o->classCodeIndex]);
        }
        // SPEC sec.12.1.10: private member names are stripped from the
        // enumeration for external callers (same ownership rule as getattr).
        const bool hidePrivate = !IsInternalObjectAccess(o);
        auto it = o->attrs.begin();
        auto itEnd = o->attrs.end();
        for (; it != itEnd; ++it) {
          if (it.Value().Type() == SlotInvalid) {
            continue;
          }
          const std::string &name = NameFromId(it.Key());
          if (hidePrivate && !name.empty() && name[0] == '_') {
            continue;
          }
          namesData->elements.push_back(Slot::InternedString(stringPool_.Intern(name)));
        }
      }
      resultSlot = Slot::MakeObject(namesObj);
      GcUnref(reinterpret_cast<GcHeader *>(namesObj));
      break;
    }
    case intrinsic::IntrinsicType_vars: {
      if (argsSize != 1) {
        TypeError ex("vars() requires exactly 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - 1];
      Object *dictObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(dictObj));
      GcCollector::TempRootGuard dictObjGuard(reinterpret_cast<GcHeader *>(dictObj));
      dictObj->className = "dict";
      dictObj->classCodeIndex = 0;
      Dict *dictData = GcNew<Dict>();
      dictObj->dictData = dictData;
      if (val.Type() == SlotObject) {
        Object *o = val.GetObject();
        if (o->classCodeIndex > 0 && o->classCodeIndex < codes_.size()) {
          LazyPopulateAttrs(o, codes_[o->classCodeIndex]);
        }
        // SPEC sec.12.1.10: private member names are stripped from the
        // enumeration for external callers (same ownership rule as getattr).
        const bool hidePrivate = !IsInternalObjectAccess(o);
        auto it = o->attrs.begin();
        auto itEnd = o->attrs.end();
        for (; it != itEnd; ++it) {
          if (it.Value().Type() == SlotInvalid) {
            continue;
          }
          const std::string &name = NameFromId(it.Key());
          if (hidePrivate && !name.empty() && name[0] == '_') {
            continue;
          }
          dictData->entries.Insert(Slot::InternedString(stringPool_.Intern(name)), it.Value());
        }
      }
      resultSlot = Slot::MakeObject(dictObj);
      GcUnref(reinterpret_cast<GcHeader *>(dictObj));
      break;
    }
    case intrinsic::IntrinsicType_open: {
      // Bare open() is no longer a builtin (SPEC sec.12.3: file access lives
      // exclusively in the fs module); guide the caller instead of
      // dispatching a legacy alias.
      NameError ex("open() is not a builtin; import fs and use fs.open(...)", GetCurrentFileName(), GetCurrentLineno(),
                   GetCurrentColStart(), GetCurrentColLen());
      throw ex;
    }
    case intrinsic::IntrinsicType_format: {
      if (argsSize < 1 || argsSize > 2) {
        TypeError ex("format() requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
        throw ex;
      }
      const auto &val = CurrentStack()[CurrentStack().Size() - argsSize];
      if (argsSize == 2) {
        const auto &spec = CurrentStack()[CurrentStack().Size() - 1];
        if (spec.Type() != SlotString) {
          TypeError ex("format() spec must be a string", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
          throw ex;
        }
        const char *fmt = spec.GetString()->c_str();
        if (val.Type() == SlotInt) {
          int64_t n = val.GetInt();
          if (strcmp(fmt, "x") == 0 || strcmp(fmt, "X") == 0) {
            char buf[32];
            // LLP64 (Windows) has 32-bit unsigned long; widen to unsigned long
            // long so negative int64 renders as 64-bit two's complement.
            snprintf(buf, sizeof(buf), fmt[0] == 'X' ? "%llX" : "%llx", static_cast<unsigned long long>(n));
            resultSlot = Slot::InternedString(stringPool_.Intern(std::string(buf)));
            break;
          } else if (strcmp(fmt, "o") == 0) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%llo", static_cast<unsigned long long>(n));
            resultSlot = Slot::InternedString(stringPool_.Intern(std::string(buf)));
            break;
          } else if (strcmp(fmt, "b") == 0) {
            if (n == 0) {
              resultSlot = Slot::InternedString(stringPool_.Intern(std::string("0")));
            } else {
              std::string s;
              uint64_t un = static_cast<uint64_t>(n);
              int highest = 63;
              while (highest > 0 && !(un & (1ULL << highest))) {
                --highest;
              }
              for (int i = highest; i >= 0; --i) {
                s += (un & (1ULL << i)) ? '1' : '0';
              }
              resultSlot = Slot::InternedString(stringPool_.Intern(s));
            }
            break;
          }
        }
        // Float formatting: "%[.<precision>]f" e.g. ".2f" -> 3.14
        if (val.Type() == SlotFloat) {
          double d = val.GetFloat();
          const char *dot = strchr(fmt, '.');
          const char *f = strchr(fmt, 'f');
          if (f != nullptr) {
            int precision = 6;
            if (dot != nullptr && dot < f && isdigit(static_cast<unsigned char>(dot[1]))) {
              precision = atoi(dot + 1);
            }
            char buf[64];
            snprintf(buf, sizeof(buf), "%.*f", precision, d);
            resultSlot = Slot::InternedString(stringPool_.Intern(std::string(buf)));
            break;
          }
        }
      }
      resultSlot = Slot::String(MakeDataString(ToString(val)));
      break;
    }
    default:
      throw RuntimeError("invalid intrinsic", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
  }
  LOG_D << "Call intrisic. argsSize: " << argsSize;

  // Intrinsic CoroBlock: coroutine entered CORO_WAITING for stdin I/O
  // Rewind PC so the intrinsic instruction re-dispatches on resume
  // parkTeardown keeps this true if a concurrent CoroUnblock already flipped
  // the state to READY (see the CallNative yield check above).
  if (E().currentCoro_ != nullptr &&
      (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
    E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
    E().frame_->pc = E().ip_ - E().frame_->instsBase;
    E().coroYieldRequested_ = true;
    return;
  }

  if (argsSize > 0) {  // Has arguments.
    // Erase all arguments.
    auto argStartIndex = CurrentStack().Size() - argsSize;
    CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());
  }
  // Erase the intrinsic self.
  CurrentStack().PopBack();

  // Push intrinsic result as new slot.
  CurrentStack().EmplaceBack(std::move(resultSlot));
}

// Call an ops.xxx.
void VM::InstCallOps(ssize_t offset) {
  if (CurrentStack().Size() < 1) {
    throw RuntimeError("invalid ops call. stack size: " + std::to_string(CurrentStack().Size()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const auto argsSize = static_cast<size_t>(offset);
  const auto &opsNameSlot = *(CurrentStack().crbegin() + argsSize);

  std::vector<tensor::ALTensor *> inputs;
  if (argsSize > 0) {  // Has arguments.
    // Move all arguments from caller stack into tensor inputs.
    auto argStartIndex = CurrentStack().Size() - argsSize;
    for (size_t i = 0; i < argsSize; ++i) {
      const auto &arg = CurrentStack()[argStartIndex + i];
      LOG_D << "Add input " << ToString(arg);
      inputs.emplace_back((tensor::ALTensor *)arg.GetPtr());
    }

    // Erase all arguments.
    CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());
  }
  // Erase the op self.
  CurrentStack().PopBack();

  // Call an op.
  LOG_D << "Call ops." << ops::ToStr(opsNameSlot.GetOp());
  auto tensor = graphExecutor().AddTensor(opsNameSlot.GetOp(), inputs);
  Slot tensorSlot;
  tensorSlot = Slot::Tensor(tensor);
  CurrentStack().EmplaceBack(std::move(tensorSlot));
}

// Return the top slot to previous frame.
//   offset (0): explicit return set by user.
//   offset (not 0): the compiler append it for every function implicitly, if
//   no return set by user.
void VM::InstReturnVal(ssize_t offset) {
  if (E().frameStack_.size() < 1) {
    throw RuntimeError("no frame left, can not return anymore.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  // Trace hook: "return" event - fires at every return point
  if (traceActive_) {
    Slot retVal;
    if (offset == 0 && !CurrentStack().Empty()) {
      retVal = CurrentStack().Back();
    } else {
      retVal = Slot::Void();
    }
    CallTraceHook("return", retVal);
  }

  // Module-level return (E().frameDepth_ == 1): no parent frame to pass value to.
  // The dispatch loop's module_check handler will break out of the inner loop
  // when pc >= instsCount. Set pc to instsCount so that a return in the middle
  // of the bytecode (e.g. inside a try/catch body) correctly stops execution.
  if (E().frameDepth_ == 1) {
    E().frame_->pc = E().frame_->instsCount;
    E().moduleReturnedFlag_ = true;
    return;
  }

  // Self-recursive return: unwind return stack instead of frame teardown
  if (E().frame_->returnStack && !E().frame_->returnStack->empty()) {
    if (offset != 0) {
      // Implicit void return - push void slot for InstPopTop
      Slot voidSlot;
      voidSlot = Slot::Void();
      CurrentStack().EmplaceBack(std::move(voidSlot));
    }
    // Decode returnStack entry: bit 63 = saved flag, lower bits = PC
    size_t retEntry = E().frame_->returnStack->back();
    E().frame_->returnStack->pop_back();
    if (retEntry >> 63) {
      for (size_t i = 0; i < E().frame_->numVars; ++i) {
        E().frame_->vars[E().frame_->numVars - 1 - i] = std::move(E().frame_->savedVars->back());
        E().frame_->savedVars->pop_back();
      }
    }
    E().frame_->pc = retEntry & ((1ULL << 63) - 1);
    E().AnchorIP();
    return;
  }

  const auto &returnCode = codes_[E().frame_->code];
  if (offset == 0 && returnCode.type == CodeFunction && returnCode.returnType.empty() && !CurrentStack().Empty()) {
    Slot slot = std::move(CurrentStack().Back());
    // All function returns can take the fast path - no reference conversion needed with upvalues
    auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
    prevFrame.slots.EmplaceBack(std::move(slot));
    if (E().openUpvalues_ != nullptr) {
      CloseUpvaluesForFrame(E().frame_);
    }
    PopFrame();
    E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
    E().AnchorIP();
    return;
  }
  LOG_D << "offset: " << offset << ", return from function, name: " << code().name << ", id: " << (E().frameDepth_ - 1)
        << ", value: " << (CurrentStack().Empty() ? "<null>" : ToString(CurrentStack().Back()))
        << ", stack size: " << CurrentStack().Size();

  if (offset == 0) {
    // If explicit return value, move the value into previous frame stack.
    // Guard against an empty operand stack: Back() would read one Slot below
    // the buffer (heap corruption - release builds crash later with "double
    // free or corruption", ASAN flags a heap-buffer-overflow).
    if (CurrentStack().Empty()) {
      throw RuntimeError("return with no value on stack", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    Slot slot = std::move(CurrentStack().Back());

    // Check return type if function has type annotation
    if (!code().returnType.empty()) {
      SlotType expectedType = GetSlotTypeFromName(code().returnType);
      // void type annotation means "no type constraint" (like Any)
      if (expectedType != SlotInvalid && expectedType != SlotVoid && slot.Type() != expectedType) {
        throw TypeError("return type mismatch, function '" + code().name + "' expects '" + code().returnType +
                          "' but got '" + GetSlotTypeStr(slot) + "'.",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
    auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
    prevFrame.slots.EmplaceBack(std::move(slot));
  } else {
    // Implicit return (compiler appended).
    // Check that void return is allowed if function has type annotation
    if (!code().returnType.empty()) {
      SlotType expectedType = GetSlotTypeFromName(code().returnType);
      if (expectedType != SlotVoid && expectedType != SlotInvalid) {
        throw TypeError(
          "function '" + code().name + "' with return type '" + code().returnType + "' must return a value.",
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
    // Set a void slot for later pop top instruction.
    Slot voidSlot;
    voidSlot = Slot::Void();
    auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
    prevFrame.slots.EmplaceBack(std::move(voidSlot));
  }

  // If call a graph.
  FinishGraph(E().frameStack_[E().frameDepth_ - 1]);

  const bool returningFromModule = E().frame_->type == CodeModule;

  // Pop the current frame.
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(E().frame_);
  }
  PopFrame();

  // Only module returns need the dispatch loop's module-exit path.
  // Regular function returns already re-anchor E().ip_ to the caller.
  E().moduleReturnedFlag_ = returningFromModule;

  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
  E().AnchorIP();
}

// Make a function object slot and push into the stack.
// Usually, a StoreName instruction is followed, to bind a function name.
void VM::InstDefineFunc(ssize_t offset) {
  const auto &func = codes()[offset];
  LOG_D << "offset: " << offset << ", function: " << func.name;
  Slot funcSlot;

  // Fast path: methods/functions with no free variables and no upvalues can be
  // shared across all calls. Cache the CallableExt on the method Code so class
  // instantiation does not re-allocate one per instance (hot path: class_instantiate
  // creates Init/GetX/GetY closures for every object otherwise).
  const bool cacheable = func.freeVarNames.empty();
  if (cacheable) {
    Code &funcCodeMut = const_cast<Code &>(func);
    auto *cached = static_cast<CallableExt *>(funcCodeMut.cachedPlainMethodClosure);
    if (cached != nullptr && cached->module == E().frame_->moduleObject) {
      cached->retain();
      funcSlot = Slot::Function(cached);
      CurrentStack().EmplaceBack(std::move(funcSlot));
      return;
    }
    auto *callable = new CallableExt();
    callable->codeIndex = offset;
    callable->module = E().frame_->moduleObject;
    callable->upvalues = nullptr;
    // Release the previous cache entry if it was set for a different module
    // (cachedPlainMethodClosure holds one retain). Single-module reuse never
    // reaches this branch; multi-module instantiation (e.g., a module imported
    // with different initializers) does, and overwriting without release leaks.
    if (cached != nullptr) {
      cached->release();
    }
    funcCodeMut.cachedPlainMethodClosure = callable;
    callable->retain();  // one ref for the cache, one for the pushed slot
    funcSlot = Slot::Function(callable);
    CurrentStack().EmplaceBack(std::move(funcSlot));
    return;
  }

  funcSlot = Slot::Function(new CallableExt());
  funcSlot.GetCallable()->codeIndex = offset;
  funcSlot.GetCallable()->module = E().frame_->moduleObject;
  funcSlot.GetCallable()->upvalues = nullptr;

  if (!func.freeVarNames.empty() && E().frame_->type != CodeModule) {
    size_t numUpvalues = func.freeVarNames.size();
    Upvalue **upvaluePtrs = upvaluePool_.NewUpvaluePtrArray(numUpvalues);

    for (size_t i = 0; i < numUpvalues; ++i) {
      const auto &freeVarName = func.freeVarNames[i];
      bool resolved = false;

      // 1. Try current frame's vars (allow SlotInvalid for forward-referenced sibling symbols)
      ssize_t localSlotIdx = -1;
      auto symIdxIter = codes_[E().frame_->code].symbolIndex.find(freeVarName);
      if (symIdxIter != codes_[E().frame_->code].symbolIndex.end()) {
        localSlotIdx = symIdxIter->second;
      } else {
        // A for-loop element that shadows an imported module namespace is
        // erased from symbolIndex after the loop (compile-time restore of the
        // module binding), but its slot stays alive in `symbols`. A closure
        // created inside that loop must still capture the element slot, so
        // scan the pool for names missing from the map.
        const auto &poolSymbols = codes_[E().frame_->code].symbols;
        for (size_t si = 0; si < poolSymbols.size(); ++si) {
          if (poolSymbols[si] == freeVarName) {
            localSlotIdx = static_cast<ssize_t>(si);
            break;
          }
        }
      }
      if (localSlotIdx >= 0 && static_cast<size_t>(localSlotIdx) < LocalVars().size()) {
        Upvalue *uv = FindOrCreateOpenUpvalue(&LocalVars()[localSlotIdx]);
        upvaluePtrs[i] = uv;
        // Closure retains its own reference on the (possibly shared) upvalue.
        // Balanced by ~CallableExt's release() when the closure is freed.
        uv->retain();
        resolved = true;
      }

      // 2. Check current frame's own upvalues (transitive free var - share parent's Upvalue)
      if (!resolved && E().frame_->upvalues != nullptr) {
        const auto &frameFreeVars = codes_[E().frame_->code].freeVarNames;
        for (size_t j = 0; j < frameFreeVars.size(); ++j) {
          if (frameFreeVars[j] == freeVarName) {
            upvaluePtrs[i] = E().frame_->upvalues[j];
            // Shared with parent closure - retain for this closure too.
            E().frame_->upvalues[j]->retain();
            resolved = true;
            break;
          }
        }
      }

      // 3. Search parent frames via FindLoadedName
      if (!resolved) {
        bool foundInFrameVars = false;
        Slot *foundSlot = FindLoadedName(freeVarName, &foundInFrameVars);
        if (foundSlot != nullptr) {
          Upvalue *uv = nullptr;
          if (foundInFrameVars) {
            // Frame var slot: stable while the frame is alive, closed on pop
            // by CloseUpvaluesForFrame - the live-alias open upvalue path.
            uv = FindOrCreateOpenUpvalue(foundSlot);
          } else {
            // Non-frame storage (module/object attrs bucket slot, names-map
            // entry): Rehash/Erase/frame-pop invalidates the pointer, so the
            // capture snapshots into a shared cell upvalue instead of holding
            // a bucket-internal pointer (use-after-free on later access).
            uv = FindOrCreateCellUpvalue(FindNameId(freeVarName), *foundSlot);
          }
          upvaluePtrs[i] = uv;
          uv->retain();
          resolved = true;
        }
      }

      if (!resolved) {
        // Free the partially-filled array and release upvalues already
        // retained to avoid a leak on the error path.
        for (size_t k = 0; k < i; ++k) {
          if (upvaluePtrs[k] != nullptr) {
            upvaluePtrs[k]->release();
          }
        }
        delete[] upvaluePtrs;
        throw NameError("free variable '" + freeVarName + "' not found", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
    }
    funcSlot.GetCallable()->upvalues = upvaluePtrs;
    funcSlot.GetCallable()->upvalueCount = static_cast<int>(numUpvalues);
  }
  CurrentStack().EmplaceBack(std::move(funcSlot));
}

// Make a graph object slot and push into the stack.
// Usually, a StoreName instruction is followed, to bind a graph name.
void VM::InstDefineGraph(ssize_t offset) {
  const auto &graph = codes()[offset];
  LOG_D << "offset: " << offset << ", graph: " << graph.name;
  Slot graphSlot;
  graphSlot = Slot::Graph(new CallableExt());
  graphSlot.GetCallable()->codeIndex = offset;
  graphSlot.GetCallable()->module = E().frame_->moduleObject;
  CurrentStack().EmplaceBack(std::move(graphSlot));
}

// Import and initialize module: offset packs (constIdx << 20) | pairCount
// Fused LoadModule + ImportModule into one instruction.
// 1. Load module by name from constant pool (dynamic load or registry lookup)
// 2. Pop initializer pairs from stack (pairCount * 2 slots)
// 3. Initialize module, push namespace object result onto stack
void VM::InstImportModule(ssize_t offset) {
  const auto packed = static_cast<uint64_t>(offset);
  size_t constIdx = static_cast<size_t>(packed >> 20);
  size_t pairCount = static_cast<size_t>(packed & 0xFFFFFULL);
  size_t argsSize = pairCount * 2;

  // Step 1: Load module by name from constant pool
  const auto &constVal = consts()[static_cast<size_t>(constIdx)];
  if (constVal.type != ConstType_str || constVal.value.str == nullptr) {
    throw RuntimeError("ImportModule expects string constant for module name", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  const std::string moduleName(constVal.value.str);

  // Check if module is already loaded in registry
  size_t moduleCodeIndex = 0;
  auto it = moduleRegistry_.find(moduleName);
  if (it != moduleRegistry_.end()) {
    moduleCodeIndex = it->second;
    LOG_D << "Module '" << moduleName << "' already loaded at index " << moduleCodeIndex;
  } else {
    // Module not yet loaded - compile/load dynamically
    std::string currentSourcePath = codes_[E().frame_->code].name;
    if (currentSourcePath.empty() || codes_[E().frame_->code].type != CodeModule) {
      currentSourcePath = filename_;
    }
    std::string entryDir = nativeModuleLoader_.GetEntryDirectory();
    std::string moduleFile;
    // Entry-escaped modules carry a "__alc_parent_dir__" canonical id that the
    // name-based search cannot resolve; anchor them at the run's entry dir.
    if (compiler::IsEntryEscapedModule(moduleName)) {
      moduleFile = compiler::ResolveEntryModuleFile(moduleName, entryDir);
    }
    if (moduleFile.empty()) {
      moduleFile = nativeModuleLoader_.FindModuleFile(moduleName, currentSourcePath);
    }
    // A native shared library must never reach the lexer below: bytecode from
    // a mismatched compiler (e.g. a stale .alc with shifted opcode values)
    // would feed the ELF/Mach-O bytes into the lexer and fail with a cryptic
    // "unrecognized character". The compiler only emits ImportModule for .al
    // sources, so reaching a native lib here means stale or drifted bytecode.
    if (!moduleFile.empty()) {
      static constexpr const char *kNativeLibExts[] = {".so", ".dylib", ".dll"};
      for (const char *ext : kNativeLibExts) {
        const size_t extLen = std::char_traits<char>::length(ext);
        if (moduleFile.size() >= extLen && moduleFile.compare(moduleFile.size() - extLen, extLen, ext) == 0) {
          throw ImportError("module '" + moduleName + "' resolved to native library '" + moduleFile +
                              "' but was imported as bytecode module; stale .alc cache? Rebuild to regenerate it",
                            GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
      }
    }
    // Check if FindModuleFile returned a .alc file - load bytecode directly
    if (!moduleFile.empty() && moduleFile.size() >= 4 && moduleFile.substr(moduleFile.size() - 4) == ".alc") {
      moduleCodeIndex = LoadAlcBytecode(moduleFile, moduleName);
      if (moduleCodeIndex != 0) {
        LOG_D << "Module '" << moduleName << "' loaded from pre-compiled .alc: " << moduleFile;
        InitImportedModule(moduleCodeIndex, moduleName, pairCount, argsSize);
        return;
      }
      throw ImportError("failed to load pre-compiled .alc module '" + moduleName + "'", GetCurrentFileName(),
                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (moduleFile.empty()) {
      // No .al source found - try standalone .alc search (for bundle/cache-only execution)
      std::string alcFile = nativeModuleLoader_.FindAlcModuleFile(moduleName, currentSourcePath);
      if (alcFile.empty()) {
        // Also try standard .alc/ cache structure (GetCachePath-style, basename)
        compiler::BytecodeCache pathCache;
        alcFile = pathCache.GetCachePath(moduleName, currentSourcePath, nativeModuleLoader_.GetEntryDirectory());
        if (!std::filesystem::exists(alcFile)) {
          alcFile.clear();
        }
      }
      if (!alcFile.empty()) {
        moduleCodeIndex = LoadAlcBytecode(alcFile, moduleName);
        if (moduleCodeIndex != 0) {
          LOG_D << "Module '" << moduleName << "' loaded from standalone .alc: " << alcFile;
          InitImportedModule(moduleCodeIndex, moduleName, pairCount, argsSize);
          return;
        }
      }
      throw ImportError("module '" + moduleName + "' not found", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
    }

    // Dedup by canonical file path: check if same .al file was already loaded under a different name
    {
      std::string canonicalPath = std::filesystem::weakly_canonical(moduleFile).string();
      auto pathIter = moduleSourcePathToIndex_.find(canonicalPath);
      if (pathIter != moduleSourcePathToIndex_.end()) {
        moduleCodeIndex = pathIter->second;
        moduleRegistry_[moduleName] = moduleCodeIndex;
        LOG_D << "Module '" << moduleName << "' reuses already-loaded file '" << canonicalPath << "' at index "
              << moduleCodeIndex;
      }
    }
    if (moduleCodeIndex != 0) {
      InitImportedModule(moduleCodeIndex, moduleName, pairCount, argsSize);
      return;
    }

    // Try loading from .alc cache first
    compiler::BytecodeCache pathCache;
    std::string cachePath = pathCache.GetCachePath(moduleName, moduleFile, nativeModuleLoader_.GetEntryDirectory());
    moduleCodeIndex = LoadAlcBytecode(cachePath, moduleName, moduleFile);
    if (moduleCodeIndex != 0) {
      LOG_D << "Loaded module '" << moduleName << "' from .alc cache: " << cachePath;
    }

    if (moduleCodeIndex == 0) {
      // Cache miss - compile from source
      // The Compiler must stay alive until LoadModuleCodes completes, because
      // StabilizeConstants reads const char* pointers from the Compiler's importedStringPool_.
      lexer::Lexer moduleLexer(moduleFile);
      parser::Parser moduleParser(&moduleLexer);
      moduleParser.ParseCode();
      compiler::Compiler moduleCompiler(&moduleParser, false, false, true, true);
      std::string vmEntryDir = nativeModuleLoader_.GetEntryDirectory();
      if (!vmEntryDir.empty()) {
        // Anchor canonical module ids at the run's entry dir so the ids emitted
        // here match those produced by the top-level compile of the program.
        moduleCompiler.SetEntryDirectory(vmEntryDir);
        moduleCompiler.AddModuleImportPath(vmEntryDir);
      }
      moduleCompiler.Compile();

      // Save to cache before loading (uses Compiler's codes directly, still valid)
      if (!moduleCompiler.codes().empty()) {
        compiler::BytecodeCache saveCache;
        std::string savePath = saveCache.GetCachePath(moduleName, moduleFile, nativeModuleLoader_.GetEntryDirectory());
        saveCache.Save(savePath, moduleCompiler.codes(), moduleName, moduleFile);
        LOG_D << "Saved module '" << moduleName << "' to .alc cache: " << savePath;
      }

      moduleCodeIndex = LoadModuleCodes(moduleCompiler.codes(), moduleName);
      LOG_D << "Module '" << moduleName << "' compiled from source at index " << moduleCodeIndex;
    }

    // Register file path for future dedup checks
    if (moduleCodeIndex != 0 && !moduleFile.empty()) {
      moduleSourcePathToIndex_[std::filesystem::weakly_canonical(moduleFile).string()] = moduleCodeIndex;
    }
  }

  InitImportedModule(moduleCodeIndex, moduleName, pairCount, argsSize);
}

void VM::InitImportedModule(size_t moduleCodeIndex, const std::string &moduleName, size_t pairCount, size_t argsSize) {
  // Pop initializer pairs from stack
  std::vector<Slot> initArgs(argsSize);
  if (argsSize > 0) {
    if (CurrentStack().Size() < argsSize) {
      throw RuntimeError("not enough slots for ImportModule initializer args", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    auto argStartIndex = CurrentStack().Size() - argsSize;
    for (size_t i = 0; i < argsSize; ++i) {
      initArgs[i] = CurrentStack()[argStartIndex + i];
    }
    CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());
  }

  // Initialize module and push namespace result
  if (pairCount == 0) {
    auto cachedIter = moduleCache_.find(moduleCodeIndex);
    if (cachedIter != moduleCache_.end()) {
      CurrentStack().EmplaceBack(cachedIter->second);
      LOG_D << "Reused module namespace: " << moduleName;
      return;
    }
  }

  Object *namespaceObj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(namespaceObj));
  namespaceObj->className = moduleName;
  namespaceObj->classCodeIndex = moduleCodeIndex;

  E().frame_ = PushFrame(moduleCodeIndex);
  E().frame_->type = CodeModule;
  E().frame_->moduleObject = namespaceObj;
  E().frame_->returnModuleToCaller = true;
  E().frame_->cacheModule = (pairCount == 0);

  for (size_t i = 0; i < pairCount; ++i) {
    const auto &nameSlot = initArgs[i * 2];
    const auto &valueSlot = initArgs[i * 2 + 1];
    if (nameSlot.Type() != SlotString) {
      throw TypeError("module initializer name must be string", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    E().frame_->InitializerOverrides()[nameSlot.GetString()->c_str()] = valueSlot;
  }

  E().AnchorIP();

  LOG_D << "Executing module namespace: " << moduleName << " with " << pairCount << " initializer overrides";
}

size_t VM::LoadModuleCodes(const std::vector<Code> &moduleCodes, const std::string &moduleName) {
  if (moduleCodes.empty()) {
    throw ImportError("module '" + moduleName + "' has no compiled codes", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }

  size_t baseIdx = codes_.size();

  // Append module codes to codes_ (deep copy with index remapping)
  size_t moduleSize = moduleCodes.size();
  for (size_t i = 0; i < moduleSize; ++i) {
    const auto &src = moduleCodes[i];
    Code dst;
    dst.type = src.type;
    // Normalize path fields to resolve ../ segments - ensures consistent
    // filename() across all VM consumers (error messages, breakpoint matching,
    // module resolution) regardless of how the path entered the system.
    // Only module codes carry a path in name; class/function codes have plain
    // names ("P", "P::Get") that must not be turned into cwd-relative paths.
    dst.name = src.type == CodeModule ? std::filesystem::weakly_canonical(src.name).string() : src.name;
    dst.symbols = src.symbols;
    dst.symbolIndex = src.symbolIndex;
    dst.baseClassNames = src.baseClassNames;

    // Remap methodTable (values are code indices, module-local → absolute)
    for (const auto &kv : src.methodTable) {
      dst.methodTable[kv.first] = kv.second + baseIdx;
    }

    // Remap parentClassCodeIndex
    dst.parentClassCodeIndex = src.parentClassCodeIndex + baseIdx;

    // Copy constants, stabilizing string pointers into VM's stringPool_
    dst.constants = src.constants;
    StabilizeConstants(dst.constants);

    // Copy instructions with remapping
    dst.insts = src.insts;
    for (auto &inst : dst.insts) {
      if (inst.inst == Inst_DefineFunc || inst.inst == Inst_DefineGraph || inst.inst == Inst_DefineClass ||
          inst.inst == Inst_EnterBlock) {
        inst.offset += baseIdx;
      } else if (inst.inst == Inst_CallDirect) {
        uint64_t packed = static_cast<uint64_t>(inst.offset);
        size_t codeIdx = static_cast<size_t>(packed >> 32);
        size_t argsSize = static_cast<size_t>(packed & 0xFFFFFFFFULL);
        inst.offset =
          static_cast<ssize_t>((static_cast<uint64_t>(codeIdx + baseIdx) << 32) | static_cast<uint64_t>(argsSize));
      } else if (inst.inst == Inst_CallDirectLocalConstSub) {
        uint64_t packed = static_cast<uint64_t>(inst.offset);
        size_t codeIdx = static_cast<size_t>(packed >> 32);
        size_t localIdx = static_cast<size_t>((packed >> 16) & 0xFFFFULL);
        size_t constIdx = static_cast<size_t>(packed & 0xFFFFULL);
        inst.offset = static_cast<ssize_t>((static_cast<uint64_t>(codeIdx + baseIdx) << 32) |
                                           (static_cast<uint64_t>(localIdx) << 16) | static_cast<uint64_t>(constIdx));
      }
    }

    dst.argNames = src.argNames;
    dst.argIndexes = src.argIndexes;
    dst.argTypes = src.argTypes;
    dst.varTypes = src.varTypes;
    dst.varAnnotations = src.varAnnotations;
    dst.argDefaults = src.argDefaults;
    StabilizeConstants(dst.argDefaults);
    dst.sourceFile = std::filesystem::weakly_canonical(src.sourceFile).string();
    dst.returnType = src.returnType;
    dst.freeVarNames = src.freeVarNames;
    dst.symbolPrivate = src.symbolPrivate;
    dst.privateMethods = src.privateMethods;
    // Generator flag: without it, generator methods in imported modules are
    // called as plain functions and return void at the first yield.
    dst.isGenerator = src.isGenerator;
    // Class member name sets and flat-attribute mappings: keep imported class
    // codes behaviorally identical to in-memory ones (method/attr
    // classification, LoadAttrImm flat-index resolution).
    dst.classMethodNames = src.classMethodNames;
    dst.classAttrNames = src.classAttrNames;
    dst.attrNameToFlatIndex = src.attrNameToFlatIndex;
    dst.symIdxToFlatAttrIndex = src.symIdxToFlatAttrIndex;
    dst.classInitCacheable = src.classInitCacheable;

    codes_.push_back(std::move(dst));
  }

  // Register module in registry
  moduleRegistry_[moduleName] = baseIdx;

  LOG_D << "Loaded module '" << moduleName << "' codes (" << moduleSize << " entries) at base index " << baseIdx;
  InternCodeSymbols(baseIdx);
  for (size_t ci = baseIdx; ci < codes_.size(); ci++) {
    PreInternCodeStringConstants(codes_[ci]);
  }
  return baseIdx;
}

void VM::StabilizeConstants(std::vector<Constant> &constants) {
  for (auto &cons : constants) {
    if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
      if (cons.value.str != nullptr) {
        cons.value.str = stringPool_.Intern(ConstantString(cons))->c_str();
      }
    }
  }
}

void VM::PreInternCodeStringConstants(Code &code) {
  code.constInternedGcStrings.clear();
  code.constInternedGcStrings.reserve(code.constants.size());
  for (auto &cons : code.constants) {
    if ((cons.type == ConstType_str || cons.type == ConstType_fstr) && cons.value.str != nullptr) {
      code.constInternedGcStrings.push_back(stringPool_.Intern(ConstantString(cons)));
    } else {
      code.constInternedGcStrings.push_back(nullptr);
    }
  }
}

GcString *VM::CachedTypeName(const char *name) {
  auto it = typeNameCache_.find(name);
  if (it != typeNameCache_.end()) {
    return it->second;
  }
  GcString *gs = stringPool_.Intern(name);
  typeNameCache_[name] = gs;
  return gs;
}

GcString *VM::SlotTypeName(SlotType t) {
  if (slotTypeNameCache_[t] == nullptr) {
    static const char *const names[] = {
      "invalid", "function", "graph",       "class",     "module",       "object",   "bool", "int",
      "float",   "str",      "bytes",       "ptr",       "tensor",       "void",     "ops",  "intrinsic",
      "type",    "coro",     "native_func", "exception", "native_class", "iterator",
    };
    slotTypeNameCache_[t] = stringPool_.Intern(names[t]);
  }
  return slotTypeNameCache_[t];
}

void VM::InitNameInternIds() {
  lenNameId_ = nameIntern_.Intern("len");
  byteLenNameId_ = nameIntern_.Intern("byteLen");
  nameAttrId_ = nameIntern_.Intern("name");
  resultAttrId_ = nameIntern_.Intern("result");
  doneAttrId_ = nameIntern_.Intern("done");
  stateAttrId_ = nameIntern_.Intern("state");
  messageAttrId_ = nameIntern_.Intern("message");
  filenameAttrId_ = nameIntern_.Intern("filename");
  linenoAttrId_ = nameIntern_.Intern("lineno");
  colStartAttrId_ = nameIntern_.Intern("colStart");
  colLenAttrId_ = nameIntern_.Intern("colLen");
  InternCodeSymbols(0);
}

void VM::InternCodeSymbols(size_t fromIdx) {
  for (size_t ci = fromIdx; ci < codes_.size(); ci++) {
    auto &code = codes_[ci];
    code.symInternIds.clear();
    code.symInternIds.reserve(code.symbols.size());
    for (const auto &sym : code.symbols) {
      uint32_t id = nameIntern_.Intern(sym);
      code.symInternIds.push_back(id);
    }
    code.symbolIndexFlat.Clear();
    for (const auto &kv : code.symbolIndex) {
      uint32_t id = nameIntern_.Intern(kv.first);
      code.symbolIndexFlat.Insert(id, kv.second);
    }
    code.methodTableFlat.Clear();
    for (const auto &kv : code.methodTable) {
      uint32_t id = nameIntern_.Intern(kv.first);
      code.methodTableFlat.Insert(id, kv.second);
    }
    // Rebuild attrNameToFlatIndex for class codes: not serialized in .alc cache,
    // so cache-loaded / bundle codes would otherwise miss the flat-index remap
    // used by inherited methods (multiple inheritance). Runtime remap caches are
    // also cleared here so they can never go stale if symbol pools are rebuilt.
    if (code.type == CodeClass) {
      code.attrNameToFlatIndex.clear();
      for (size_t si = 0; si < code.symbols.size(); ++si) {
        code.attrNameToFlatIndex[code.symbols[si]] = si;
      }
    }
    code.attrRemapCache.Clear();
  }
}

void VM::PreLoadModules(const std::unordered_map<std::string, std::vector<Code>> &moduleCodesMap) {
  for (const auto &[moduleName, moduleCodes] : moduleCodesMap) {
    if (moduleRegistry_.count(moduleName)) {
      continue;  // Already loaded
    }
    size_t baseIdx = LoadModuleCodes(moduleCodes, moduleName);
    // Try to resolve file path and register for dedup checks
    std::string modFilePath = nativeModuleLoader_.FindAlModuleFile(moduleName, filename_);
    if (!modFilePath.empty()) {
      moduleSourcePathToIndex_[std::filesystem::weakly_canonical(modFilePath).string()] = baseIdx;
    }
  }
}

// Push a new frame for block.
// The code of block can be accessed by offset.
void VM::InstEnterBlock(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < codes().size());
  const auto &block = codes()[offset];
  LOG_D << "offset: " << offset << ", block: " << block.name;
}

void VM::InstCompare(ssize_t offset) {
  LOG_D << "offset: " << offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for compare", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot lhs = std::move(CurrentStack().Back());

  bool res;
  try {
    switch (offset) {
      case OpId_Equal: {
        res = lhs == rhs;
        break;
      }
      case OpId_NotEqual: {
        res = lhs != rhs;
        break;
      }
      case OpId_GreaterThan: {
        res = lhs > rhs;
        break;
      }
      case OpId_LessThan: {
        res = lhs < rhs;
        break;
      }
      case OpId_GreaterEqual: {
        res = lhs >= rhs;
        break;
      }
      case OpId_LessEqual: {
        res = lhs <= rhs;
        break;
      }
      default: {
        throw TypeError(std::string("not support to do [") + lexer::ToStr((OpId)offset) + "] compare between '" +
                          GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) + "'. {" + ToString(lhs) + ", " +
                          ToString(rhs) + "}.",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
  } catch (std::runtime_error &ex) {
    throw TypeError(std::string("not support to do [") + lexer::ToStr((OpId)offset) + "] compare between '" +
                      GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) + "'. {" + ToString(lhs) + ", " +
                      ToString(rhs) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  Slot slot;
  slot = Slot::Bool(res);
  LOG_D << "condition: " << res;
  CurrentStack().Back() = std::move(slot);
}

// Change the pc to offset if the condition is true.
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

void VM::InstCallDirect(ssize_t offset) {
  const auto codeIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 32);
  const auto argsSize = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFFFFFULL);
  const auto &callCode = codes_[codeIndex];
  if (callCode.type == CodeFunction && argsSize == callCode.argNames.size() && callCode.returnType.empty()) {
    auto &callerStack = CurrentStack();
    const auto argStartIndex = callerStack.Size() - argsSize;

    // Self-recursive fast path: reuse current frame, save/restore vars
    if (codeIndex == E().frame_->code) {
      // AL_RECURSION_LIMIT guard: E().frameDepth_ counts outer frames,
      // ReturnStack() counts levels of self-recursion reusing this frame.
      // Checked before the push so a caught RuntimeError unwinds intact.
      if (E().frameDepth_ + E().frame_->ReturnStack().size() >= maxFrameDepth_) {
        throw RuntimeError("maximum recursion depth exceeded (limit " + std::to_string(maxFrameDepth_) + ")",
                           GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      // Self-recursive call - fire "call" trace event before resetting frame
      if (traceActive_) {
        E().lastTraceLineno_ = 0;
        CallTraceHook("call", Slot::String(InternString(callCode.name.c_str())));
      }
      // Bit 63: 1 = vars saved, 0 = tail call (no save needed)
      bool isTailCall =
        (E().ip_ < E().ipEnd_ && (E().ip_->inst == Inst_ReturnVal || E().ip_->inst == Inst_LoadLocalReturn ||
                                  E().ip_->inst == Inst_BinaryAddReturn));
      if (isTailCall) {
        E().frame_->ReturnStack().push_back(E().frame_->pc);
      } else {
        E().frame_->ReturnStack().push_back(E().frame_->pc | (1ULL << 63));
        for (size_t i = 0; i < E().frame_->numVars; ++i) {
          E().frame_->SavedVars().emplace_back(std::move(E().frame_->vars[i]));
        }
        for (size_t i = E().frame_->numArgs; i < E().frame_->numVars; ++i) {
          E().frame_->vars[i] = Slot();
        }
      }
      for (size_t i = 0; i < argsSize; ++i) {
        E().frame_->vars[i] = std::move(callerStack[argStartIndex + i]);
      }
      callerStack.Resize(argStartIndex);
      E().frame_->pc = 0;
      E().AnchorIP();
      return;
    }

    Object *callerModuleObject = E().frame_->moduleObject;
    E().frame_ = PushFrame(codeIndex);
    E().frame_->moduleObject = callerModuleObject;
    // Trace hook: "call" event for direct function call
    if (traceActive_) {
      E().lastTraceLineno_ = 0;  // Reset so first line in callee triggers "line" event
      CallTraceHook("call", Slot::String(InternString(callCode.name.c_str())));
    }
    for (size_t i = 0; i < argsSize; ++i) {
      E().frame_->vars[i] = std::move(callerStack[argStartIndex + i]);
    }
    callerStack.Resize(argStartIndex);
    E().AnchorIP();
    return;
  }
  CallCode(codeIndex, argsSize, E().frame_->moduleObject, nullptr);
}

void VM::InstCallDirectLocalConstSub(ssize_t offset) {
  const auto packed = static_cast<uint64_t>(offset);
  const auto codeIndex = static_cast<size_t>(packed >> 32);
  const auto localIndex = static_cast<size_t>((packed >> 16) & 0xFFFFULL);
  const auto constIndex = static_cast<size_t>(packed & 0xFFFFULL);
  const auto &local = LocalVars()[localIndex];
  if (local.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[constIndex];
  Slot arg;
  if (local.Type() == SlotInt && cons.type == ConstType_int) {
    arg = Slot::Int(SubWrap64(local.GetInt(), cons.value.int_));
  } else if (local.Type() == SlotFloat && cons.type == ConstType_float) {
    arg = Slot::Float(local.GetFloat() - cons.value.float_);
  } else if (local.Type() == SlotInt && cons.type == ConstType_float) {
    arg = Slot::Float(static_cast<double>(local.GetInt()) - cons.value.float_);
  } else if (local.Type() == SlotFloat && cons.type == ConstType_int) {
    arg = Slot::Float(local.GetFloat() - static_cast<double>(cons.value.int_));
  } else {
    throw TypeError("only support int or float direct call subtraction argument, but got {" +
                      std::string(GetSlotTypeStr(local)) + ", " + lexer::ToStr(static_cast<LtId>(cons.type)) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Self-recursive fast path: reuse frame, save/restore vars
  if (codeIndex == E().frame_->code) {
    // AL_RECURSION_LIMIT guard: E().frameDepth_ counts outer frames,
    // ReturnStack() counts levels of self-recursion reusing this frame.
    // Checked before the push so a caught RuntimeError unwinds intact.
    if (E().frameDepth_ + E().frame_->ReturnStack().size() >= maxFrameDepth_) {
      throw RuntimeError("maximum recursion depth exceeded (limit " + std::to_string(maxFrameDepth_) + ")",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    if (traceActive_) {
      E().lastTraceLineno_ = 0;
      CallTraceHook("call", Slot::String(InternString(codes_[codeIndex].name.c_str())));
    }
    // Bit 63: 1 = vars saved, 0 = tail call (no save needed)
    bool isTailCall =
      (E().ip_ < E().ipEnd_ && (E().ip_->inst == Inst_ReturnVal || E().ip_->inst == Inst_LoadLocalReturn ||
                                E().ip_->inst == Inst_BinaryAddReturn));
    if (isTailCall) {
      E().frame_->ReturnStack().push_back(E().frame_->pc);
    } else {
      E().frame_->ReturnStack().push_back(E().frame_->pc | (1ULL << 63));
      for (size_t i = 0; i < E().frame_->numVars; ++i) {
        E().frame_->SavedVars().emplace_back(std::move(E().frame_->vars[i]));
      }
      for (size_t i = 1; i < E().frame_->numVars; ++i) {
        E().frame_->vars[i] = Slot();
      }
    }
    E().frame_->vars[0] = std::move(arg);
    E().frame_->pc = 0;
    E().AnchorIP();
    return;
  }

  Object *callerModuleObject = E().frame_->moduleObject;
  E().frame_ = PushFrame(codeIndex);
  E().frame_->moduleObject = callerModuleObject;
  E().frame_->vars[0] = arg;
  E().AnchorIP();
}

// Length of the line terminator starting at `pos`: 1 for a bare \n or \r,
// 2 for a CR/LF pair (\r\n or \n\r -- a pair always stays together on one
// line), 0 when line[pos] is not a terminator. Single source of truth for
// the queue path (ConsumeInputQueueLine) and the synchronous reader
// (SyncReadLineKeepTerminator) so every path splits lines identically.
static size_t LineTerminatorLen(const std::string &line, size_t pos) {
  if (pos >= line.size()) {
    return 0;
  }
  char c = line[pos];
  if (c != '\n' && c != '\r') {
    return 0;
  }
  if (pos + 1 < line.size() && line[pos + 1] != c && (line[pos + 1] == '\n' || line[pos + 1] == '\r')) {
    return 2;
  }
  return 1;
}

// Consume a line from the input queue. Console input arrives as one queue
// entry per key record (single character, no terminator), so single-character
// entries are accumulated until a CR/LF appears; multi-character entries are
// complete lines (feedInput(), pipe chunks) and stop the accumulation so
// separate feedInput() calls stay separate lines. An empty entry is the EOF
// sentinel: report the partial line so far but leave the sentinel in the queue
// so a subsequent read still sees EOF.
//
// Returns kBlock when no complete line is available: either nothing is queued
// (caller reads stdin directly / blocks), or only terminator-less single-
// character keystroke fragments were accumulated and the queue ran dry - those
// fragments are restored (in order) so the next readLine() after more input
// resumes the same line instead of returning an unterminated fragment.
QueueLineResult VM::ConsumeInputQueueLine(std::string &out) {
  // inputQueue_ is guarded by stdinMutex_: feedInput may run on any worker
  // thread while StdinReadyCallback (main) and reader coros (any worker)
  // consume concurrently.
  std::lock_guard<std::mutex> stdinLock(stdinMutex_);
  return ConsumeInputQueueLineLocked(out);
}

// Core of ConsumeInputQueueLine with stdinMutex_ already held by the caller.
// The stdin parking sites use this form to make the drain decision and their
// waiter registration one atomic step against a concurrent push - performing
// them in separate critical sections leaves a window where bytes are queued
// after the drain but before the registration, and the pusher's waiter take
// (which ran in between) finds nobody to wake: the reader parks forever with
// data already queued.
QueueLineResult VM::ConsumeInputQueueLineLocked(std::string &out) {
  out.clear();
  std::string line;
  std::vector<std::string> consumed;
  bool hasTerminator = false;
  bool onlySingleChar = true;
  while (!inputQueue_.empty()) {
    if (inputQueue_.front().empty()) {
      // An empty entry is either the EOF sentinel (last entry, keep it for
      // the next read) or a feedInput("") marker (followed by more data -
      // consume it and continue to the next entry).
      bool onlyEmpty = true;
      for (auto it = inputQueue_.begin(); it != inputQueue_.end(); ++it) {
        if (!it->empty()) {
          onlyEmpty = false;
          break;
        }
      }
      if (onlyEmpty) {
        break;
      }
      inputQueue_.pop_front();
      continue;
    }
    std::string entry = std::move(inputQueue_.front());
    inputQueue_.pop_front();
    if (entry.size() > 1) {
      onlySingleChar = false;
    }
    if (entry.find('\n') != std::string::npos || entry.find('\r') != std::string::npos) {
      hasTerminator = true;
    }
    consumed.push_back(entry);
    line += entry;
    if (entry.size() > 1 || hasTerminator) {
      break;
    }
  }
  if (!line.empty() && !hasTerminator && onlySingleChar && inputQueue_.empty()) {
    // Only single-character key fragments without a terminator were consumed
    // and nothing else is pending: the line is not complete yet. Restore the
    // fragments (in order) and let the caller block until more input or the
    // EOF sentinel arrives.
    for (auto it = consumed.rbegin(); it != consumed.rend(); ++it) {
      inputQueue_.push_front(std::move(*it));
    }
    return QueueLineResult::kBlock;
  }
  bool eofPending = (inputClosed_ && inputQueue_.empty()) || (!inputQueue_.empty() && inputQueue_.front().empty());
  if (!hasTerminator && line.empty() && (eofPending || inputClosed_)) {
    // Input stream closed and drained (feedInput(void) sets inputClosed_;
    // the readRaw/StdinReadyCallback EOF paths push the "" sentinel and
    // mark the close too). Callers map kEof to their EOF contract:
    // readLine/input -> void, typed >:x slots -> EOFError.
    return QueueLineResult::kEof;
  }
  if (!hasTerminator && line.empty()) {
    // Nothing queued at all: the caller should block (coroutine) or read
    // stdin directly (non-coroutine context).
    return QueueLineResult::kBlock;
  }
  size_t term = line.find_first_of("\r\n");
  if (term != std::string::npos) {
    size_t after = term + LineTerminatorLen(line, term);
    if (after < line.size()) {
      inputQueue_.push_front(line.substr(after));
    }
    line.erase(after);
  }
  if (line.empty() && eofPending) {
    // The queue held only the "" EOF sentinel: surface EOF to the caller
    // (readLine maps this to void) instead of an empty kLine line.
    return QueueLineResult::kEof;
  }
  out = std::move(line);
  return QueueLineResult::kLine;
}

// Atomically drain up to n bytes from inputQueue_ (parallel runtime: reader
// coros and feedInput live on different threads). Stops at the EOF sentinel
// (kept queued) and reports whether it was reached.
std::pair<std::string, bool> VM::DrainInputQueueBytes(size_t n) {
  std::lock_guard<std::mutex> stdinLock(stdinMutex_);
  return DrainInputQueueBytesLocked(n);
}

// Core of DrainInputQueueBytes with stdinMutex_ already held by the caller
// (see ConsumeInputQueueLineLocked for why the parking sites need this form).
std::pair<std::string, bool> VM::DrainInputQueueBytesLocked(size_t n) {
  std::string out;
  bool eofSeen = false;
  while (out.size() < n && !inputQueue_.empty()) {
    if (inputQueue_.front().empty()) {
      eofSeen = true;
      break;
    }
    std::string &line = inputQueue_.front();
    size_t take = std::min(n - out.size(), line.size());
    out.append(line, 0, take);
    if (take < line.size()) {
      line.erase(0, take);
    } else {
      inputQueue_.pop_front();
    }
  }
  if (eofSeen) {
    // Only surface EOF when the sentinel is the LAST entry (drained).
    for (const auto &e : inputQueue_) {
      if (!e.empty()) {
        eofSeen = false;
        break;
      }
    }
  }
  return {out, eofSeen};
}

// Read a line from input queue or stdin. The returned line KEEPS its
// terminator (readLine's contract); typed/consumers strip it themselves.
std::string VM::ReadInputLine() {
  std::string line;
  QueueLineResult qResult = ConsumeInputQueueLine(line);
  if (qResult == QueueLineResult::kLine) {
    return line;
  }
  if (qResult == QueueLineResult::kEof) {
    // Stream closed and drained: callers map the empty result to their EOF
    // contract (input() -> void, typed >:x slots -> EOFError).
    return std::string();
  }
  // kBlock fallback: blocking read for the non-coroutine caller (an
  // embedder without the mainCoro wrapper -- coroutine callers park in
  // their own intrinsic before reaching here; a coroutine with queued
  // single-character keystroke fragments also lands here and the reader
  // drains those fragments first). Do NOT replace this with std::getline:
  // its streambuf pre-reads PAST the line, and a following readRaw reads
  // the fd directly -- the buffered bytes would be lost (see
  // tests/io/test_stdin_mixing.al). Keep-terminator form; input() strips
  // the terminator itself.
  return SyncReadLineKeepTerminator();
}

// Byte read for the synchronous stdin line reader (VM::
// SyncReadLineKeepTerminator). POSIX: raw read() on fd 0 via ReadByte.
// Windows: VM::ReadByte is _getch() -- console-only -- and cannot read
// redirected pipes or files, so fd 0 is read through ReadFile instead: a
// console handle in line-input mode returns on Enter (canonical bytes, CRLF
// included), a pipe blocks until data arrives and reports a closed peer via
// a failed read (ERROR_BROKEN_PIPE), and a regular file never blocks and
// reports EOF via ok && n == 0.
static int SyncReadByte() {
  int pushed = TakeStdinSyncPushback();
  if (pushed >= 0) {
    return pushed;
  }
#if defined(_WIN32)
  HANDLE hStdin = (HANDLE)_get_osfhandle(STDIN_FILENO);
  if (hStdin == INVALID_HANDLE_VALUE) {
    return -1;
  }
  char byte = 0;
  DWORD n = 0;
  if (!ReadFile(hStdin, &byte, 1, &n, nullptr) || n == 0) {
    return -1;
  }
  return static_cast<unsigned char>(byte);
#else
  return ReadByte();
#endif
}

// Synchronous stdin line read for contexts where event-driven waiting is
// unavailable or wrong: sync-safe stdin on every POSIX platform
// (StdinReadsSync -- kqueue accepts regular files and EOF-less char devices
// but never delivers their EOF edge on macOS) and the non-coroutine fallback
// on every platform (no scheduler to park into). The returned line KEEPS its
// terminator (\n, \r,
// or a \r\n / \n\r pair -- the same rule the queue path applies via
// LineTerminatorLen); "" means EOF with no bytes. Callers map emptiness to
// their own EOF contract (readLine/input -> void, typed >:x slots ->
// EOFError).
//
// FIFO: bytes already queued (feedInput) are consumed BEFORE stream bytes,
// so injected data is never overtaken by the file -- readRaw's sync branch
// follows the same rule. Empty queue entries are invisible wake tokens,
// never data (a single-character feedInput fragment drained here would
// otherwise strand in the queue forever while every read went straight to
// the file).
//
// BOM: only the stream-sourced bytes are BOM-stripped. A UTF-8 BOM belongs
// to the start of the stream -- exactly where the stream-sourced bytes
// begin -- and queue-sourced feedInput data is never stripped (the queue
// path never strips either). The event-loop callback strips at the same
// stream head across chunk boundaries (VM::StripStdinBomCrossChunk), so the
// semantics match this assembled-line strip.
std::string VM::SyncReadLineKeepTerminator() {
  std::string line;
  // Phase A: queued bytes first (feedInput data precedes stream bytes).
  // stdinMutex_-guarded: feedInput (any worker) and StdinReadyCallback (main)
  // push concurrently. Phase B must NOT hold the lock - it blocks on stream
  // reads and would stall every pusher.
  {
    std::lock_guard<std::mutex> stdinLock(stdinMutex_);
    while (!inputQueue_.empty()) {
      std::string entry = std::move(inputQueue_.front());
      inputQueue_.pop_front();
      if (entry.empty()) {
        continue;  // wake token / legacy EOF sentinel: reader-invisible
      }
      line += entry;
      size_t term = line.find_first_of("\r\n");
      if (term != std::string::npos) {
        size_t after = term + LineTerminatorLen(line, term);
        if (after < line.size()) {
          inputQueue_.push_front(line.substr(after));  // later lines stay queued
        }
        line.erase(after);
        return line;
      }
    }
  }
  // Phase B: top up from the stream byte-by-byte until a terminator or EOF.
  // A byte seen after a terminator that is not the CR/LF pair partner is
  // pushed back: it is the first byte of the NEXT line and must stay
  // unread for it (SyncReadByte consumes the pushback before any new read).
  std::string streamPart;
  while (true) {
    int c = SyncReadByte();
    if (c == -1) {
      break;
    }
    streamPart += static_cast<char>(c);
    if (c == '\n' || c == '\r') {
      int next = SyncReadByte();
      if (next == -1) {
        break;  // stream ended right after the terminator: nothing to push back
      }
      if (next != c && (next == '\n' || next == '\r')) {
        streamPart += static_cast<char>(next);  // CRLF / LFCR pair stays together
      } else {
        SetStdinSyncPushback(next);
      }
      break;
    }
  }
  StripStdinBom(streamPart);
  return line + streamPart;
}

// Input from standard input stream.
void VM::InstStdCin(ssize_t offset) {
  auto *slot = &LocalVars()[offset];

  // Get input. In coroutine context a complete line must be queued - consume
  // one via the shared helper, which restores terminator-less keystroke
  // fragments and reports kBlock so this coroutine blocks until more input
  // (or EOF) arrives instead of parsing an unterminated fragment.
  std::string str;
  if (E().currentCoro_ != nullptr) {
    if (ConsumeInputQueueLine(str) == QueueLineResult::kBlock) {
      // Coroutine context: no data available - CoroBlock regardless of epoll support
      bool inputClosed = false;
      {
        std::lock_guard<std::mutex> stdinLock(stdinMutex_);
        inputClosed = inputClosed_;
      }
      if (inputClosed) {
        // Stream closed (feedInput(void) / real stdin EOF): the typed slot
        // read fails explicitly with the reserved EOFError -- the same
        // exception Python's int(input()) surfaces at EOF. Empty input is
        // NOT silently coerced into the slot.
        throw EOFError("end of input while reading a typed value", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
      }
#if !defined(_WIN32)
      // Sync-safe stdin: read synchronously BEFORE any event
      // registration (see StdinReadsSync -- the event path never
      // delivers EOF for vnodes / EOF-less char devices on macOS).
      // Hoisted out of the event-loop
      // guard below so the sync read does not depend on an event loop
      // existing -- readLine/input/readRaw check StdinReadsSync
      // outside their guards too.
      if (StdinReadsSync()) {
        std::string line = ReadInputLine();
        // input() strips the line terminator on every other path (the
        // intrinsic strips explicitly; the queue path hands typed-parse
        // a terminator-kept line) -- strip here too or ParseInt64Literal
        // / std::stod would reject "42\n" on redirected Linux stdin.
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
          line.pop_back();
        }
        if (line.empty()) {
          // EOF with no bytes on the redirected file.
          throw EOFError("end of input while reading a typed value", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
        }
        if ((line.front() == '\'' && line.back() == '\'') || (line.front() == '\"' && line.back() == '\"')) {
          *slot = Slot::String(MakeDataString(line.substr(1, line.size() - 2)));
        } else if (line.find('.') != std::string::npos) {
          try {
            *slot = Slot::Float(std::stod(line));
          } catch (std::invalid_argument &ex) {
            throw ValueError("invalid input for float type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                             GetCurrentColStart(), GetCurrentColLen());
          } catch (std::out_of_range &ex) {
            throw ValueError("out of range as float type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                             GetCurrentColStart(), GetCurrentColLen());
          }
        } else {
          try {
            *slot = Slot::Int(ParseInt64Literal(line));
          } catch (std::invalid_argument &ex) {
            throw ValueError("invalid input for int type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                             GetCurrentColStart(), GetCurrentColLen());
          } catch (std::out_of_range &ex) {
            throw ValueError("out of range as int type: " + line, GetCurrentFileName(), GetCurrentLineno(),
                             GetCurrentColStart(), GetCurrentColLen());
          }
        }
        return;
      }
#endif
      // Register the stdin watcher for real stdin events (tty / pipe /
      // socket; regular files were handled above). Posted to the main loop:
      // parks run on worker threads in the parallel runtime.
      EnsureStdinWatcher();
      // Arm the teardown flush before the coro becomes CAS-wakeable (see
      // the readLine park above for the ordering contract).
      E().currentCoro_->parkTeardown.store(true, std::memory_order_seq_cst);
      bool park = false;
      bool reClosed = false;
      {
        // Decide and register in ONE stdinMutex_ critical section (the same
        // lost-wakeup window as the readLine/readRaw/input parks): re-run
        // the line consume under the registration lock so a push landing
        // after the kBlock above is consumed here instead of stranding this
        // reader on a park with data already queued.
        std::lock_guard<std::mutex> stdinLock(stdinMutex_);
        std::string reLine;
        QueueLineResult reResult = ConsumeInputQueueLineLocked(reLine);
        if (reResult == QueueLineResult::kBlock) {
          if (inputClosed_) {
            // Closed with only keystroke fragments pending: EOF contract.
            reClosed = true;
          } else {
            // WAITING mark inside the lock BEFORE registration (same
            // no-rejected-wake contract as the other stdin parks).
            E().currentCoro_->ForceState(CORO_WAITING);
            stdinBlockedCoros_.push_back(E().currentCoro_);
            park = true;
          }
        } else {
          // kLine: parse below; kEof: reLine is empty -> EOFError below.
          str = std::move(reLine);
        }
      }
      if (reClosed) {
        throw EOFError("end of input while reading a typed value", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
      }
      if (park) {
        E().currentCoro_->retryPc = E().frame_->pc - 1;
        E().coroYieldRequested_ = true;
        E().frame_->pc--;  // Rewind PC so this instruction re-dispatches on resume
        E().ip_ = E().frame_->instsBase + E().frame_->pc;
        return;
      }
      // kLine/kEof from the re-check: fall through to the shared parse /
      // EOF mapping below.
    }
  } else {
    str = ReadInputLine();
  }
  CHECK_IF_NULL(slot);
  if (str.empty()) {
    // Empty input at EOF (stream closed, queue drained): the typed slot
    // read fails explicitly with the reserved EOFError instead of touching
    // str.front() on an empty string (UB).
    throw EOFError("end of input while reading a typed value", GetCurrentFileName(), GetCurrentLineno(),
                   GetCurrentColStart(), GetCurrentColLen());
  }
  if ((str.front() == '\'' && str.back() == '\'') || (str.front() == '\"' && str.back() == '\"')) {
    *slot = Slot::String(MakeDataString(str.substr(1, str.size() - 2)));
  } else if (str.find('.') != std::string::npos) {
    try {
      *slot = Slot::Float(std::stod(str));
    } catch (std::invalid_argument &ex) {
      throw ValueError("invalid input for float type: " + str, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    } catch (std::out_of_range &ex) {
      throw ValueError("out of range as float type: " + str, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
  } else {
    try {
      *slot = Slot::Int(ParseInt64Literal(str));
    } catch (std::invalid_argument &ex) {
      throw ValueError("invalid input for int type: " + str, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    } catch (std::out_of_range &ex) {
      throw ValueError("out of range as int type: " + str, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
  }
}

bool VM::StdoutOwnershipWait() {
  HeapFrame *me = E().currentCoro_;
  if (me == nullptr || eventLoop_ == nullptr) {
    return false;
  }
  // Ownership acquire is a compare-exchange on stdoutWriteOwner_ (atomic):
  // a plain check-then-store here let two workers both observe a free stream
  // and both take ownership (same-millisecond "owner take prev=0" twice),
  // producing two concurrent writers and corrupted output.
  HeapFrame *cur = stdoutWriteOwner_.load(std::memory_order_acquire);
  if (cur == me) {
    // Resumed park: ownership is retained across an EAGAIN park.
    return false;
  }
  if (cur == nullptr && stdoutWriteOwner_.compare_exchange_strong(cur, me, std::memory_order_acq_rel)) {
    return false;
  }
  if (mnParallel_ && E().nestedNativeDepth_ == 0 && me != mainCoro_) {
    // Worker coroutine waiting for stdout ownership: FIFO lock waiter + park.
    // Register as a waiter FIRST and re-try the acquire before parking - the
    // add-then-retry closes the lost-wakeup window where the owner releases
    // between the ownership check and the waiter registration (the release
    // would wake an empty FIFO and this coroutine would strand forever).
    AddStdoutLockWaiter(me);
    cur = nullptr;
    if (stdoutWriteOwner_.compare_exchange_strong(cur, me, std::memory_order_acq_rel)) {
      EraseStdoutLockWaiter(me);
      return false;
    }
    LOG_D << "stdout lockwait hf=" << (void *)me << " owner=" << (void *)cur;
    CoroBlock(me);
    // Parked waiting for ownership: rewind PC so the instruction re-dispatches
    // on wake (stdout-owning parks take their slot fresh from the stack).
    E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
    E().frame_->pc = E().ip_ - E().frame_->instsBase;
    return true;
  }
  if (E().nestedNativeDepth_ > 0) {
    // Nested context (a callback running inside a native call): parking here
    // would overwrite the outer native call's pending wait slot, so this wait
    // cannot yield to the scheduler. The owner still has to make progress,
    // and when it is parked on a full output buffer its wakeup is an fd event
    // that only an event-loop pass delivers. That pass must run on this very
    // thread, so the wait pumps the loop itself. The stdout-writable callback
    // then drains the parked write synchronously (no coroutine bytecode runs,
    // so no nested-context rule can be violated) and unblocks the owner,
    // which releases ownership once the scheduler reaches it again - or as
    // soon as the acquire below observes the release, because the drain
    // already finished the write that was holding it.
    while (true) {
      cur = stdoutWriteOwner_.load(std::memory_order_acquire);
      if (cur == me) {
        break;
      }
      if (cur == nullptr && stdoutWriteOwner_.compare_exchange_strong(cur, me, std::memory_order_acq_rel)) {
        break;
      }
      if (!CopyStdoutBlockedCoros().empty()) {
        lang::RunEventLoop(eventLoop_);
        LangEventLoopProcessPosts(eventLoop_);
        LangEventLoopFireExpiredTimers(eventLoop_);
      } else {
        // Owner holds the stream but is not parked on the buffer; it can
        // only be mid-write on this same thread's call stack, which means
        // the ownership check cannot change until that returns - a defensive
        // pause keeps this from spinning hot in that impossible-by-construction
        // state, and the watchdog still bounds the wait.
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
    return false;
  }
  // Single-thread fallback (main coroutine without parallel workers): park as
  // a FIFO waiter like the worker path - ReleaseStdoutOwnership wakes us.
  AddStdoutLockWaiter(me);
  cur = nullptr;
  if (stdoutWriteOwner_.compare_exchange_strong(cur, me, std::memory_order_acq_rel)) {
    EraseStdoutLockWaiter(me);
    return false;
  }
  CoroBlock(me);
  // Parked waiting for ownership: rewind PC so the instruction re-dispatches
  // on wake (stdout-owning parks take their slot fresh from the stack).
  E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
  E().frame_->pc = E().ip_ - E().frame_->instsBase;
  return true;
}

// Output to standard output stream.
void VM::InstStdCout(ssize_t offset) {
  (void)offset;
  // Serialize cooperative stdout writes: another coroutine may own an
  // in-flight write (possibly parked mid-string on a full output buffer).
  // Park until it releases ownership; the instruction re-executes on wake
  // and the value slot is taken fresh from the stack. The legacy path
  // (no coroutine scheduling / no event loop) never parks and needs no
  // ownership, so gate the check on the same condition the cooperative
  // writer uses.
  if (StdoutOwnershipWait()) {
    return;
  }
  StdoutWriteState *st = TakeStdoutResumeState();
  if (st == nullptr) {
    if (CurrentStack().Size() < 1) {
      throw RuntimeError("no slot left, can not output by stdout.", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    const auto &slot = CurrentStack().Back();
    st = new StdoutWriteState();
    st->data = ToString(slot);
    CurrentStack().PopBack();
  }
  LOG_D << "std out value: " << (st->off > 0 ? "<resumed>" : st->data) << ", remaining=" << (st->data.size() - st->off);
  if (WriteStdoutCooperative(st)) {
    delete st;
  } else {
    // Parked on a full buffer: rewind PC so the StdCout instruction
    // re-dispatches on resume (mirroring the intrinsic and native-call
    // CoroBlock rewinds). Without the rewind the resume anchors at
    // E().frame_->pc, which the dispatch loop already advanced past this
    // instruction - the parked instruction is skipped, the write's
    // remainder (stashed in coroNativeContext) is never written, and
    // the stdout ownership is never released. The dispatch loop's
    // E().coroYieldRequested_ check exits it before E().ip_ advances further,
    // so the anchor is the only correction needed here.
    E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
    E().frame_->pc = E().ip_ - E().frame_->instsBase;
  }
  // Else: the coroutine parked on a full buffer; st is owned by its
  // coroNativeContext until the write completes after a writability wake.
}

StdoutWriteState *VM::TakeStdoutResumeState() {
  if (E().currentCoro_ == nullptr || E().currentCoro_->coroNativeContext == nullptr) {
    return nullptr;
  }
  auto *st = static_cast<StdoutWriteState *>(E().currentCoro_->coroNativeContext);
  E().currentCoro_->coroNativeContext = nullptr;
  // Set by RunCoroSlice when resuming a WAITING coroutine; a stdout park
  // resumes into THIS instruction, which consumed the context itself, so
  // the flag must not leak into a later native call's resumeContext.
  E().currentCoro_->coroResumingNative = false;
  // The coro is no longer parked on the buffer: drop its registry entry.
  // The writability watch dismisses only when the registry empties, and a
  // resumed writer that completes via its own re-dispatch never runs the
  // drain callback's erase - without this, a cancelled/faulted writer that
  // resumed and never re-parked would leave a stale entry behind and keep
  // the (level-triggered, always-writable pty) watch spinning forever.
  // Re-parks re-add under the same lock.
  EraseStdoutBlockedCoro(E().currentCoro_);
  return st;
}

bool VM::WriteStdoutCooperative(StdoutWriteState *st) {
  // Parallel runtime uses the SAME cooperative park machinery as legacy:
  // worker coroutines take ownership, park on EAGAIN (CoroBlock is
  // thread-agnostic) and are woken by StdoutWritableCallback on the main
  // thread's event loop. Cross-thread safety comes from stdoutStateMutex_
  // guarding the owner/blocked/waiter bookkeeping; the actual byte writes
  // stay serialized by the ownership protocol (single in-flight writer).
#if defined(_WIN32)
  std::cout << st->data.substr(st->off) << std::flush;
  st->off = st->data.size();
  // Mirrors the POSIX completion paths: the fast write never parks, so the
  // ownership taken in StdoutOwnershipWait must be released here or the next
  // coroutine's print parks forever on a dead owner (exit-handler deadlock).
  ReleaseStdoutOwnership(E().currentCoro_);
  return true;
#else
  if (E().currentCoro_ == nullptr || eventLoop_ == nullptr || E().nestedNativeDepth_ > 0) {
    // Legacy context (no coroutine scheduling / no event loop): block like
    // the old implementation, but retry on EAGAIN with a sleep instead of
    // busy-spinning (fd 1 may already be non-blocking from an earlier park).
    // Also used in a nested native invocation: parking here would overwrite
    // the outer native call's pending wait slot, so the write blocks (the
    // terminal drains the buffer and the write completes) instead of parking.
    while (st->off < st->data.size()) {
      ssize_t n = ::write(1, st->data.data() + st->off, st->data.size() - st->off);
      if (n > 0) {
        st->off += static_cast<size_t>(n);
        continue;
      }
      if (n < 0 && errno == EINTR) {
        continue;
      }
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        continue;
      }
      std::cout.setstate(std::ios_base::badbit);
      break;
    }
    // A coroutine resumed from a cooperative park re-enters here while it
    // still owns the stream (ownership is held across the park). Whatever
    // happens above, that ownership must not outlive this write: the
    // cooperative completion paths release it below, so this path must too.
    ReleaseStdoutOwnership(E().currentCoro_);
    return true;
  }

  if (!stdoutNonblocking_) {
    int flags = fcntl(1, F_GETFL);
    if (flags != -1) {
      fcntl(1, F_SETFL, flags | O_NONBLOCK);
    }
    // Mark done even on failure: retrying fcntl on every print is waste and
    // the blocking fallback above handles a refused flip correctly.
    stdoutNonblocking_ = true;
  }

  // Ownership was already acquired by StdoutOwnershipWait (compare-exchange
  // on stdoutWriteOwner_) before this call: a resumed park re-enters with its
  // retained ownership, a fresh writer with a freshly claimed one. Held across
  // EAGAIN parks so the resumed remainder cannot be preceded by another
  // coroutine's write at a moved cursor; released on every completion path
  // below.

  while (st->off < st->data.size()) {
    ssize_t n = ::write(1, st->data.data() + st->off, st->data.size() - st->off);
    if (n > 0) {
      st->off += static_cast<size_t>(n);
      continue;
    }
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      // Full output buffer (paused terminal / slow pty reader). Park the
      // coroutine instead of freezing the VM thread: store the remaining
      // bytes in the coroutine's native context (shutdown-safe wrapper, as
      // with native-module I/O), watch fd 1 for writability and yield to
      // the scheduler. The instruction re-executes on wake and continues
      // from st->off without duplicating output. Ownership is retained
      // across the park; no other coroutine's write can interleave.
      auto *entry = new CoroNativeContextEntry();
      entry->ctx = st;
      entry->cleanup = [](void *ctx) { delete static_cast<StdoutWriteState *>(ctx); };
      E().currentCoro_->coroNativeContext = entry;
      E().currentCoro_->coroNativeContextWrapped = true;
      LOG_D << "stdout park hf=" << (void *)E().currentCoro_ << " off=" << st->off << " size=" << st->data.size();
      // Register + watch-need decision must be atomic against the drain
      // callback's dismiss (StdoutWatchDismissIfIdle, same mutex): the park
      // either sees the watch alive (the dismiss then observes this writer
      // and keeps it) or claims the registration itself - never both skipped.
      bool ensureWatch = false;
      {
        std::lock_guard<std::mutex> lock(stdoutStateMutex_);
        stdoutBlockedCoros_.push_back(E().currentCoro_);
        ensureWatch = eventLoop_ != nullptr && !IsStdoutWatching();
      }
      if (ensureWatch) {
        EnsureStdoutWatcher();
      }
      CoroBlock(E().currentCoro_);
      return false;
    }
    // Genuine write error (e.g. EPIPE): drop the remainder and surface it
    // the way the old std::cout error state did.
    std::cout.setstate(std::ios_base::badbit);
    ReleaseStdoutOwnership(E().currentCoro_);
    return true;
  }
  ReleaseStdoutOwnership(E().currentCoro_);
  return true;
#endif  // _WIN32
}

void VM::EraseStdoutBlockedCoro(HeapFrame *hf) {
  std::lock_guard<std::mutex> lock(stdoutStateMutex_);
  for (size_t i = 0; i < stdoutBlockedCoros_.size(); ++i) {
    if (stdoutBlockedCoros_[i] == hf) {
      stdoutBlockedCoros_.erase(stdoutBlockedCoros_.begin() + static_cast<long>(i));
      return;
    }
  }
}

// Drain the parked stdout writers synchronously. The stdout-writable event
// fired, so the buffer has room: pushing the remaining bytes here keeps the
// write cooperative (no other coroutine's output can interleave - the owner
// keeps ownership across the park) without having to run any coroutine
// bytecode. Bytecode inside this callback would re-enter the scheduler's
// nested-context rules (any CoroBlock from a resumed writer would trip the
// nested-native guard), which is exactly what this drain avoids.
void VM::CompleteParkedStdoutWrites(std::vector<HeapFrame *> *drained) {
  // Non-destructive snapshot under the state lock: writers that park while
  // this drain runs stay in the live list for the next writability event, and
  // a writer whose remainder does not fully fit (EAGAIN mid-drain) KEEPS its
  // registry entry so the next callback re-drains it. (A swap-out snapshot
  // silently dropped both classes and stranded the writers forever.)
  auto blockedSnapshot = CopyStdoutBlockedCoros();
  LOG_D << "stdout drain begin snapshot=" << blockedSnapshot.size();
  for (auto *hf : blockedSnapshot) {
    void *ctx = hf->coroNativeContext;
    if (hf->coroNativeContextWrapped && ctx != nullptr) {
      ctx = static_cast<CoroNativeContextEntry *>(ctx)->ctx;
    }
    auto *st = static_cast<StdoutWriteState *>(ctx);
    if (st == nullptr) {
      continue;
    }
    LOG_D << "stdout drain hf=" << (void *)hf << " off=" << st->off << " size=" << st->data.size();
    while (st->off < st->data.size()) {
#ifdef _WIN32
      // MSVC has no POSIX write/STDOUT_FILENO; _write on the stdout handle
      // keeps the parked-writer drain functional on the Windows backend too.
      ssize_t n = _write(_fileno(stdout), st->data.data() + st->off, static_cast<unsigned>(st->data.size() - st->off));
#else
      ssize_t n = ::write(STDOUT_FILENO, st->data.data() + st->off, st->data.size() - st->off);
#endif
      if (n > 0) {
        st->off += static_cast<size_t>(n);
        continue;
      }
      if (n < 0 && errno == EINTR) {
        continue;
      }
      break;  // EAGAIN: still no room; the watcher re-fires when there is
    }
    LOG_D << "stdout drain hf=" << (void *)hf << " endOff=" << st->off << " complete=" << (st->off >= st->data.size());
    if (st->off >= st->data.size()) {
      // The parked writer always owns the stream (ownership is held across
      // the park). Its write is now complete and the scheduler will not
      // reach it while a nested waiter is pumping the loop, so release the
      // ownership here: FIFO lock waiters are unblocked and the waiting
      // nested writer observes the free stream on its next check.
      ReleaseStdoutOwnership(hf);
      EraseStdoutBlockedCoro(hf);
      drained->push_back(hf);
    }
  }
}

// Shutdown flush for the cooperative stdout writer (see vm.h). Every exit
// shape goes through here: ~VM covers normal completion, EmergencyReleaseAll
// covers exit()/unhandled faults. The blocking restore must happen before
// the process ends - after it, the kernel discards the un-transferred tail.
void VM::RestoreStdoutAtExit() {
  std::vector<HeapFrame *> blocked;
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    blocked = stdoutBlockedCoros_;
  }
  if (blocked.empty() && !stdoutNonblocking_) {
    return;
  }
#if defined(_WIN32)
  // Cooperative stdout parking and the O_NONBLOCK flip live in the POSIX arm
  // of the writer only, so on Windows fd 1 stays blocking for the whole
  // process lifetime: blocked is empty and the flag is false. Nothing to
  // drain or restore here.
  stdoutNonblocking_ = false;
  ClearStdoutBlockedCoros();
#else
  // Flip fd 1 back to blocking BEFORE the final drain: the flush below then
  // behaves like the legacy blocking writer (moves what the reader accepts,
  // waits otherwise), and the flag restore itself is what makes the kernel
  // transfer a just-completed nonblocking write's outq remainder - without
  // it, an immediate process exit drops those bytes (pty case).
  if (stdoutNonblocking_) {
    int flags = fcntl(STDOUT_FILENO, F_GETFL);
    if (flags != -1) {
      fcntl(STDOUT_FILENO, F_SETFL, flags & ~O_NONBLOCK);
    }
    stdoutNonblocking_ = false;
  }
  for (auto *hf : blocked) {
    void *ctx = hf->coroNativeContext;
    if (hf->coroNativeContextWrapped && ctx != nullptr) {
      ctx = static_cast<CoroNativeContextEntry *>(ctx)->ctx;
    }
    auto *st = static_cast<StdoutWriteState *>(ctx);
    if (st == nullptr) {
      continue;
    }
    while (st->off < st->data.size()) {
      ssize_t n = ::write(STDOUT_FILENO, st->data.data() + st->off, st->data.size() - st->off);
      if (n > 0) {
        st->off += static_cast<size_t>(n);
        continue;
      }
      if (n < 0 && errno == EINTR) {
        continue;
      }
      break;  // reader gone (EIO/EPIPE) or permanent failure: drop the rest
    }
    ReleaseStdoutOwnership(hf);
  }
  ClearStdoutBlockedCoros();
#endif
}

// Hand stdout write ownership to the next waiter (FIFO). Called when the
// owner's write fully completes (or aborts on a write error) - never on an
// EAGAIN park, where the owner keeps the stream across the park. The woken
// waiter re-executes its print instruction, which now passes the ownership
// check and writes uncontended.
void VM::WakeNextStdoutWaiter() {
  std::lock_guard<std::mutex> lock(stdoutStateMutex_);
  if (stdoutLockWaiters_.empty()) {
    return;
  }
  HeapFrame *waiter = stdoutLockWaiters_.front();
  stdoutLockWaiters_.erase(stdoutLockWaiters_.begin());
  // Wake with the waiter's OWN pending context: a waiter may still carry its
  // (already fully drained) stdout write state in coroNativeContext - the
  // drain completed its write and it re-parked as an ownership waiter before
  // the re-executed instruction could consume the context. A nullptr wake
  // would be rejected as a foreign wait (pending != nullptr) and strand the
  // coroutine in WAITING forever.
  void *pending = waiter->coroNativeContext;
  if (pending != nullptr && waiter->coroNativeContextWrapped) {
    pending = static_cast<CoroNativeContextEntry *>(pending)->ctx;
  }
  CoroUnblock(waiter, pending);
}

// Release stdout write ownership iff hf currently owns it (compare-exchange).
// The conditional release is load-bearing: a resumed writer whose remainder
// was already drained by the writability callback runs its cleanup AFTER the
// callback released ownership and a waiter took the stream - an unconditional
// store would clear the NEW owner's claim and let a third coroutine interleave.
bool VM::ReleaseStdoutOwnership(HeapFrame *hf) {
  if (hf == nullptr) {
    return false;
  }
  HeapFrame *expected = hf;
  if (!stdoutWriteOwner_.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel)) {
    return false;
  }
  LOG_D << "stdout owner release prev=" << (void *)hf << " waiters=" << stdoutLockWaiters_.size();
  WakeNextStdoutWaiter();
  return true;
}

// Remove self from the FIFO waiter queue when a late acquire succeeded after
// registering (the add-then-retry window in StdoutOwnershipWait).
void VM::EraseStdoutLockWaiter(HeapFrame *hf) {
  std::lock_guard<std::mutex> lock(stdoutStateMutex_);
  for (size_t i = 0; i < stdoutLockWaiters_.size(); ++i) {
    if (stdoutLockWaiters_[i] == hf) {
      stdoutLockWaiters_.erase(stdoutLockWaiters_.begin() + static_cast<long>(i));
      return;
    }
  }
}

// Define a class - similar to DefineFunc but for class definitions
void VM::InstDefineClass(ssize_t offset) {
  LOG_D << "offset: " << offset;
  Slot classSlot;
  classSlot = Slot::Class(new CallableExt());
  classSlot.GetCallable()->codeIndex = offset;
  classSlot.GetCallable()->module = E().frame_->moduleObject;
  // Classes can be defined inside functions, so parallel workers insert the
  // same class code index concurrently; the map rehash must not tear.
  {
    ContainerGuard containerGuard(*this);
    classDefiningModule_.Insert(offset, E().frame_->moduleObject);
  }
  codes_[offset].definingModulePtr_ = reinterpret_cast<uintptr_t>(E().frame_->moduleObject);
  LinkClassMethods(offset);
  CurrentStack().EmplaceBack(std::move(classSlot));
}

// One-time method-table link for a class with base classes (called from
// InstDefineClass). Same-module bases are already merged into the class's
// methodTable at compile time; this pass adds methods inherited from
// cross-module bases, which the compiler cannot express as module-local code
// indexes. Walks the base chain (MRO: DFS left-to-right, first wins) through
// the defining module's namespace attrs, where import statements bound the
// base class slots, and inserts missing entries. Values in an ancestor's
// methodTable are already absolute (its module was loaded and remapped first,
// guaranteed by import order). All later dispatch goes through the regular
// methodTable fast path; nothing here runs per call.
void VM::LinkClassMethods(size_t classCodeIndex) {
  // Mutates per-Code methodTableFlat / baseClassCodeIndexes / methodsLinked.
  // Classes can be defined inside functions, so InstDefineClass runs on
  // parallel workers and the per-Code state must not tear.
  ContainerGuard containerGuard(*this);
  Code &code = codes_[classCodeIndex];
  if (code.methodsLinked || code.baseClassNames.empty()) {
    return;
  }
  code.methodsLinked = true;

  std::vector<size_t> toSearch;
  std::set<size_t> visited;
  toSearch.push_back(classCodeIndex);
  while (!toSearch.empty()) {
    size_t cur = toSearch.front();
    toSearch.erase(toSearch.begin());
    if (visited.count(cur) > 0) {
      continue;
    }
    visited.insert(cur);
    const Code &curCode = codes_[cur];

    // Merge this ancestor's methods (skip the class itself; own and
    // same-module-inherited entries are already present and win).
    if (cur != classCodeIndex) {
      for (const auto &kv : curCode.methodTable) {
        if (code.methodTable.find(kv.first) == code.methodTable.end()) {
          code.methodTable[kv.first] = kv.second;
          uint32_t id = InternName(kv.first);
          code.methodTableFlat.Insert(id, kv.second);
        }
      }
    }

    // Resolve base classes and continue the walk.
    for (const auto &baseName : curCode.baseClassNames) {
      size_t baseCodeIdx = FindBaseClassCodeIndex(cur, baseName);
      if (baseCodeIdx != SIZE_MAX) {
        // Cache for other walkers (attr hierarchy search).
        bool known = false;
        for (size_t existing : code.baseClassCodeIndexes) {
          if (existing == baseCodeIdx) {
            known = true;
            break;
          }
        }
        if (!known) {
          code.baseClassCodeIndexes.push_back(baseCodeIdx);
        }
        toSearch.push_back(baseCodeIdx);
      }
    }
  }
}

// Resolve a base class binding to its class code index (SIZE_MAX when the
// binding is missing or not a class). Cross-module aware: base bindings live
// in the defining module's namespace attrs (import statements / class
// definitions); the entry-globals scan remains as a fallback for classes
// whose defining module was not recorded.
size_t VM::FindBaseClassCodeIndex(size_t classCodeIndex, const std::string &baseName) {
  const Code &code = codes_[classCodeIndex];
  Object *defModule = nullptr;
  if (code.definingModulePtr_ != 0) {
    defModule = reinterpret_cast<Object *>(code.definingModulePtr_);
  } else {
    {
      ContainerGuard containerGuard(*this);
      auto *modPtr = classDefiningModule_.Find(classCodeIndex);
      if (modPtr != nullptr) {
        defModule = *modPtr;
      }
    }
  }
  if (defModule != nullptr) {
    auto *found = defModule->attrs.Find(InternName(baseName));
    if (found != nullptr && found->Type() == SlotClass && found->GetCallable() != nullptr) {
      size_t idx = static_cast<size_t>(found->GetCallable()->codeIndex);
      if (idx < codes_.size() && codes_[idx].type == CodeClass) {
        return idx;
      }
    }
  }
  // Fall back to the entry-module globals scan (legacy path).
  auto globalVarIter = GlobalVars().begin();
  for (size_t gi = 0; gi < GlobalSyms().size() && globalVarIter != GlobalVars().end(); ++gi, ++globalVarIter) {
    if (GlobalSyms()[gi] == baseName && globalVarIter->IsClass()) {
      size_t idx = static_cast<size_t>(globalVarIter->GetCallable()->codeIndex);
      if (idx < codes_.size() && codes_[idx].type == CodeClass) {
        return idx;
      }
      break;
    }
  }
  return SIZE_MAX;
}

// Typed catch filter for SlotObject values (SPEC sec.18.1.5 rule 2). The
// resolution mirrors the type() intrinsic exactly so the filter matches the
// names users see from type(e).name: container subtypes first, then module /
// class code kinds, with the "declared class or subclass" contract honored by
// walking the base-class chain.
bool VM::ObjectTypeMatchesCatchFilter(Object *obj, const std::string &expectedType) {
  if (obj == nullptr) {
    return false;
  }
  if (obj->listData) {
    return expectedType == "list";
  }
  if (obj->setData) {
    return expectedType == "set";
  }
  if (obj->dictData) {
    return expectedType == "dict";
  }
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() &&
      codes_[obj->classCodeIndex].type == CodeModule) {
    return expectedType == "module";
  }
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && codes_[obj->classCodeIndex].type == CodeClass) {
    // Walk the chain: the instance's own class or any ancestor matches.
    std::vector<size_t> toVisit{obj->classCodeIndex};
    std::set<size_t> visited;
    while (!toVisit.empty()) {
      size_t cur = toVisit.back();
      toVisit.pop_back();
      if (cur == 0 || cur >= codes_.size() || visited.count(cur) > 0) {
        continue;
      }
      visited.insert(cur);
      const Code &code = codes_[cur];
      if (code.name == expectedType) {
        return true;
      }
      for (const auto &baseName : code.baseClassNames) {
        size_t baseIdx = FindBaseClassCodeIndex(cur, baseName);
        if (baseIdx != SIZE_MAX) {
          toVisit.push_back(baseIdx);
        }
      }
    }
    return false;
  }
  // Remaining SlotObject kinds report "object" from type() as well.
  return expectedType == "object";
}

// Create a new object instance from class (new design: directly bind attrs, no constructor frame needed)
void VM::InstNewObject(ssize_t offset) {
  LOG_D << "offset: " << offset;
  size_t argsSize = static_cast<size_t>(offset);

  if (CurrentStack().Size() < argsSize + 1) {
    throw RuntimeError("not enough slots for NewObject. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // 1. Read initialization parameters from stack (analogous to DoCall reading args)
  Slot initArgsBuf[8];
  Slot *initArgs = initArgsBuf;
  if (argsSize > 8) {
    initArgs = new Slot[argsSize];
  }
  auto argStartIndex = CurrentStack().Size() - argsSize;
  for (size_t i = 0; i < argsSize; ++i) {
    initArgs[i] = std::move(CurrentStack()[argStartIndex + i]);
  }
  // Erase args
  CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());

  // 2. Pop class slot (analogous to DoCall pop function slot)
  // Must copy before pop_back - pop_back destroys the element and releases
  // its callable, which may free it if refcount drops to zero (e.g., class
  // slots created on-the-fly by the hierarchy search).
  Slot classSlot = CurrentStack().Back();
  CurrentStack().PopBack();

  if (classSlot.Type() == SlotNativeClass) {
    // Native class instantiation - call registered factory directly.
    size_t ncIndex = static_cast<size_t>(classSlot.GetNativeClassIndex());
    if (ncIndex >= nativeClasses_.size()) {
      throw RuntimeError("invalid native class index", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    auto &entry = nativeClasses_[ncIndex];
    std::vector<Slot> initArgsVec(initArgs, initArgs + argsSize);
    Slot result =
      entry.factory(this, initArgsVec, filename_, GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    if (argsSize > 8) {
      delete[] initArgs;
    }
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  if (classSlot.Type() != SlotClass) {
    throw TypeError("expected class slot for NewObject, got: " + std::string(GetSlotTypeStr(classSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  size_t classCodeIndex = classSlot.GetCallable()->codeIndex;
  const Code &classCode = codes_[classCodeIndex];
  const std::string &className = classCode.name;

  // 3. Push a frame for class initialization
  E().frame_ = PushFrame(classCodeIndex);
  E().frame_->type = CodeClass;
  E().frame_->moduleObject = static_cast<Object *>(classSlot.GetCallable()->module);

  // Initialize vars with initArgs (bind by attribute order)
  // Use classCode.constants for default values if not provided
  for (size_t i = 0; i < classCode.symbols.size(); ++i) {
    Slot varSlot;
    if (i < argsSize) {
      varSlot = initArgs[i];
    } else if (i < classCode.constants.size() && classCode.constants[i].type != End) {
      // Use default value from constants (pre-converted)
      varSlot = ConvertConstType(classCode.constants[i]);
    } else {
      // No value - use default (void)
      varSlot = Slot::Void();
    }
    E().frame_->vars[i] = varSlot;
  }

  // 4. Execute class initialization instructions
  LOG_D << "Executing class " << className << " initialization instructions, vars: " << E().frame_->vars.size();

  // Execute all instructions in class bytecode
  RunClassInit();

  // 5. Restore initArgs that were user-provided (non-void)
  // RunClassInit may have overwritten them with non-literal default expressions
  for (size_t i = 0; i < argsSize && i < E().frame_->vars.size(); ++i) {
    if (initArgs[i].Type() != SlotVoid) {
      E().frame_->vars[i] = initArgs[i];
    }
  }

  // 6. Get vars from the frame (before popping) and create object
  Object *obj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(obj));
  obj->className = className;
  obj->classCodeIndex = classCodeIndex;

  // Populate flat attr array directly from frame vars (fast path for class methods)
  // Note: attrs hash map is lazily populated on first use in InstLoadAttr/InstStoreAttr
  // to avoid O(N) hash table inserts per object when flatAttrs + cache is sufficient.
  obj->flatAttrs.resize(classCode.symbols.size());
  for (size_t i = 0; i < E().frame_->vars.size() && i < classCode.symbols.size(); ++i) {
    obj->flatAttrs[i] = std::move(E().frame_->vars[i]);
  }

  // Pop init frame
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(E().frame_);
  }
  PopFrame();
  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];

  Slot objSlot = Slot::MakeObject(obj);
  GcUnref(reinterpret_cast<GcHeader *>(obj));

  // 7. Push object to caller stack
  CurrentStack().EmplaceBack(std::move(objSlot));
  if (argsSize > 8) {
    delete[] initArgs;
  }
}

// Lazy-populate attrs hash map from flatAttrs when first accessed by name lookup.
// This avoids O(N) hash table inserts per object when all attr access goes through
// InstLoadAttrImm (which uses flatAttrs directly) or the inline method cache.
static void LazyPopulateAttrs(struct Object *obj, const struct Code &classCode) {
  for (size_t i = 0; i < obj->flatAttrs.size() && i < classCode.symInternIds.size(); ++i) {
    if (obj->attrs.Find(classCode.symInternIds[i]) == nullptr) {
      obj->attrs.Insert(classCode.symInternIds[i], obj->flatAttrs[i]);
    }
  }
}

// Load attribute from object (obj.attr)
void VM::InstLoadAttr(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalSyms().size());
  uint32_t attrId = SymInternId(offset);
  const std::string &attrName = LocalSyms()[offset];
  LOG_D << "offset: " << offset << ", attrName: " << attrName;

  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for LoadAttr", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }

  const auto &objSlot = CurrentStack().Back();

  // Fast path: .len attribute - handle immediately for all supported types
  if (ALANG_LIKELY(attrId == lenNameId_)) {
    if (objSlot.IsString()) {
      // s.len returns codepoint count.
      // For byte length use s.byteLen.
      Slot lenSlot = Slot::Int(objSlot.GetString() ? static_cast<ssize_t>(objSlot.GetString()->CodepointCount()) : 0);
      CurrentStack().Back() = lenSlot;
      return;
    }
    if (objSlot.IsBytes()) {
      Slot lenSlot = Slot::Int(objSlot.GetBytes() ? static_cast<ssize_t>(objSlot.GetBytes()->ByteLen()) : 0);
      CurrentStack().Back() = lenSlot;
      return;
    }
    if (objSlot.IsObject() && objSlot.GetPtr() != nullptr) {
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (obj->listData != nullptr) {
        Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->listData->Len()));
        CurrentStack().Back() = lenSlot;
        return;
      }
      if (obj->dictData != nullptr) {
        Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->dictData->entries.Size()));
        CurrentStack().Back() = lenSlot;
        return;
      }
      if (obj->setData != nullptr) {
        Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->setData->members.Size()));
        CurrentStack().Back() = lenSlot;
        return;
      }
    }
  }
  if (ALANG_LIKELY(attrId == byteLenNameId_)) {
    if (objSlot.IsBytes()) {
      Slot lenSlot = Slot::Int(objSlot.GetBytes() ? static_cast<ssize_t>(objSlot.GetBytes()->ByteLen()) : 0);
      CurrentStack().Back() = lenSlot;
      return;
    }
    if (objSlot.IsString()) {
      // s.byteLen returns the raw byte length of the UTF-8 encoding.
      Slot lenSlot = Slot::Int(objSlot.GetString() ? static_cast<ssize_t>(objSlot.GetString()->ByteLen()) : 0);
      CurrentStack().Back() = lenSlot;
      return;
    }
  }
  if (objSlot.IsTypeType()) {
    if (attrId == nameAttrId_) {
      Slot nameSlot = Slot::String(objSlot.GetString());
      CurrentStack().Back() = std::move(nameSlot);
      return;
    }
    throw AttributeError("type descriptor has no attribute '" + attrName + "'", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (objSlot.IsException()) {
    auto *ex = static_cast<ExceptionInfo *>(objSlot.GetPtr());
    if (ex == nullptr) {
      throw RuntimeError("invalid exception info", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    Slot result;
    if (attrId == messageAttrId_) {
      result = Slot::InternedString(stringPool_.Intern(ex->message));
    } else if (attrId == filenameAttrId_) {
      result = Slot::InternedString(stringPool_.Intern(ex->filename));
    } else if (attrId == linenoAttrId_) {
      result = Slot::Int(ex->lineno);
    } else if (attrId == colStartAttrId_) {
      result = Slot::Int(ex->colStart);
    } else if (attrId == colLenAttrId_) {
      result = Slot::Int(ex->colLen);
    } else if (attrId == ClassNameAttrId()) {
      std::string cn = ex->className.empty() ? std::string("exception") : ex->className;
      result = Slot::InternedString(stringPool_.Intern(cn));
    } else {
      // Extension attributes set by typed throws (.path, .errno, .position, ...)
      auto it = ex->extAttrs.find(attrName);
      if (it != ex->extAttrs.end()) {
        const ExceptionAttrValue &v = it->second;
        switch (v.kind) {
          case ExceptionAttrValue::INT: {
            result = Slot::Int(v.intVal);
            break;
          }
          case ExceptionAttrValue::FLOAT: {
            result = Slot::Float(v.floatVal);
            break;
          }
          case ExceptionAttrValue::STR: {
            result = Slot::InternedString(stringPool_.Intern(v.strVal));
            break;
          }
        }
      } else {
        throw AttributeError("exception info has no attribute '" + attrName + "'", GetCurrentFileName(),
                             GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
    CurrentStack().Back() = std::move(result);
    return;
  }
  if (objSlot.IsString() && attrId == lenNameId_) {
    // s.len returns codepoint count.
    Slot lenSlot = Slot::Int(objSlot.GetString() ? static_cast<ssize_t>(objSlot.GetString()->CodepointCount()) : 0);
    CurrentStack().Back() = lenSlot;
    return;
  }
  if (objSlot.IsClass()) {
    const Code &classCode = codes_[objSlot.GetCallable()->codeIndex];
    auto symIter = std::find(classCode.symbols.cbegin(), classCode.symbols.cend(), attrName);
    if (symIter != classCode.symbols.cend()) {
      auto attrIndex = static_cast<ssize_t>(std::distance(classCode.symbols.cbegin(), symIter));
      const auto &insts = classCode.insts;
      for (size_t i = 1; i < insts.size(); ++i) {
        if (insts[i].inst == Inst_StoreLocal && insts[i].offset == attrIndex && insts[i - 1].inst == Inst_LoadConst) {
          CurrentStack().Back() = ConvertConstType(classCode.constants[insts[i - 1].offset]);
          return;
        }
      }
    }
    throw AttributeError("class has no attribute '" + attrName + "'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  }
  if (objSlot.Tag() == Slot::kTagCoro) {
    HeapFrame *coroHf = static_cast<HeapFrame *>(objSlot.GetPtr());
    if (coroHf == nullptr) {
      throw RuntimeError("invalid coroutine handle", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    if (attrId == resultAttrId_) {
      Slot result;
      if (coroHf->state != CORO_DONE) {
        result = RunCoroUntilDone(coroHf);
      } else {
        // Acquire-side fence: order the worker's result writes before the
        // read (see MnIsDone).
        while (!MnIsDone(coroHf)) {
          std::this_thread::yield();
        }
        // Parallel runtime: the observer resumes mid-slice with no other
        // sync point - refresh its module-root vars from the namespace
        // attrs (workers may have stored globals while this coroutine ran).
        if (mnParallel_ && E().currentCoro_ != nullptr) {
          SyncModuleRootFromAttrs(E().currentCoro_, "attr-result", true);
        }
        if (coroHf->faulted) {
          // Idempotent rethrow: every observation of a faulted coroutine
          // throws the same catchable RuntimeError, never the raw value.
          ThrowCoroFault(coroHf);
        } else {
          result = coroHf->result;
        }
      }
      CurrentStack().Back() = std::move(result);
      return;
    }
    if (attrId == doneAttrId_) {
      Slot doneSlot;
      doneSlot = Slot::Bool((coroHf->state == CORO_DONE));
      CurrentStack().Back() = doneSlot;
      return;
    }
    if (attrId == stateAttrId_) {
      const char *stateStr = "";
      switch (coroHf->state) {
        case CORO_READY:
          stateStr = "ready";
          break;
        case CORO_RUNNING:
          stateStr = "running";
          break;
        case CORO_SUSPENDED:
          stateStr = "suspended";
          break;
        case CORO_WAITING:
          stateStr = "waiting";
          break;
        case CORO_DONE:
          stateStr = "done";
          break;
        default:
          stateStr = "unknown";
          break;
      }
      if (CoroTraceEnabled()) {
        std::fprintf(stderr, "[COROTRACE] state-read hf=%p id=%llu -> %s (reader=%p)\n", (void *)coroHf,
                     (unsigned long long)coroHf->logCoroId, stateStr, (void *)E().currentCoro_);
      }
      Slot stateSlot = Slot::InternedString(stringPool_.Intern(stateStr));
      CurrentStack().Back() = stateSlot;
      return;
    }
    throw AttributeError("coroutine has no attribute '" + attrName + "'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  }

  if (!objSlot.IsObject()) {
    throw TypeError("expected object slot for LoadAttr, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.GetPtr() != nullptr) {
    Object *attrObj = static_cast<Object *>(objSlot.GetPtr());
    if (attrObj->chanData != nullptr) {
      // Channel attributes: ch.len / ch.closed (read-only views). Under the
      // channel mutex: parallel workers mutate buffer/closed under it
      // (SPEC 13.14 serialization contract); an unlocked read races torn
      // deque updates.
      if (attrId == nameIntern_.Intern("len")) {
        size_t len = 0;
        {
          std::lock_guard<std::mutex> lock(attrObj->chanData->mu);
          len = attrObj->chanData->buffer.size();
        }
        CurrentStack().Back() = Slot::Int(static_cast<int64_t>(len));
        return;
      }
      if (attrId == nameIntern_.Intern("closed")) {
        bool closed = false;
        {
          std::lock_guard<std::mutex> lock(attrObj->chanData->mu);
          closed = attrObj->chanData->closed;
        }
        CurrentStack().Back() = Slot::Bool(closed);
        return;
      }
      throw AttributeError("channel has no attribute '" + attrName + "'", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
    }
  }

  if (objSlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in LoadAttr", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }

  Object *obj = static_cast<Object *>(objSlot.GetPtr());

  // Private access check: _-prefix members blocked from outside
  // Inline private access check: skip function call for public members
  if (!attrName.empty() && attrName[0] == '_') {
    CheckPrivateAccess(obj, attrName);
  }

  // Handle list.len specially (list elements stored in listData)
  if (attrId == lenNameId_ && obj->listData != nullptr) {
    ContainerGuard containerGuard(*this);
    Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->listData->Len()));
    CurrentStack().Back() = lenSlot;
    LOG_D << "Loaded list len: " << lenSlot.GetInt();
    return;
  }

  // Handle dict.len specially (dict entries stored in dictData)
  if (attrId == lenNameId_ && obj->dictData != nullptr) {
    ContainerGuard containerGuard(*this);
    Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->dictData->entries.Size()));
    CurrentStack().Back() = lenSlot;
    LOG_D << "Loaded dict len: " << lenSlot.GetInt();
    return;
  }

  // Handle set.len specially (set members stored in setData)
  if (attrId == lenNameId_ && obj->setData != nullptr) {
    ContainerGuard containerGuard(*this);
    Slot lenSlot = Slot::Int(static_cast<ssize_t>(obj->setData->members.Size()));
    CurrentStack().Back() = lenSlot;
    LOG_D << "Loaded set len: " << lenSlot.GetInt();
    return;
  }

  // Flat attr array fast path (compile-time-known index, works across objects)
  if (!obj->flatAttrs.empty()) {
    auto *flatVal = codes_[E().frame_->code].symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
    if (flatVal != nullptr) {
      size_t flatIdx = *flatVal;
      if (flatIdx < obj->flatAttrs.size()) {
        CurrentStack().Back() = obj->flatAttrs[flatIdx];
        return;
      }
    }
  }

  // Runtime inline cache: check if we've cached a flat index for this attr+class pair.
  // The cache is shared per-Code across parallel workers; copy the packed value
  // out under the guard because another worker may rehash the map on unlock.
  if (!obj->flatAttrs.empty()) {
    uint64_t packedIc = 0;
    bool icHit = false;
    {
      ContainerGuard containerGuard(*this);
      auto *cached = codes_[E().frame_->code].attrIcCache.Find(static_cast<uint32_t>(offset));
      if (cached != nullptr) {
        packedIc = *cached;
        icHit = true;
      }
    }
    if (icHit) {
      uint32_t classGuard = static_cast<uint32_t>(packedIc >> 32);
      size_t flatIdx = static_cast<size_t>(packedIc & 0xFFFFFFFF);
      if (obj->classCodeIndex == classGuard && flatIdx < obj->flatAttrs.size()) {
        CurrentStack().Back() = obj->flatAttrs[flatIdx];
        return;
      }
    }
  }

  // attrId already computed at function entry
  // Search flatAttrs by scanning class symInternIds (always current, O(N) on IC miss).
  // This is faster than LazyPopulateAttrs (N hash inserts) and avoids stale attrs
  // when a prior StoreAttr IC wrote to flatAttrs without updating the attrs hash.
  if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size() && !obj->flatAttrs.empty()) {
    auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size() && fi < obj->flatAttrs.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        Slot &flatVal = obj->flatAttrs[fi];
        if (flatVal.Type() != SlotInvalid && flatVal.Type() != SlotVoid) {
          uint64_t packed = (static_cast<uint64_t>(obj->classCodeIndex) << 32) | fi;
          {
            ContainerGuard containerGuard(*this);
            codes_[E().frame_->code].attrIcCache.Insert(static_cast<uint32_t>(offset), packed);
          }
          CurrentStack().Back() = flatVal;
          LOG_D << "Loaded attr (flat): " << attrName << " = " << ToString(flatVal);
          return;
        }
        break;
      }
    }
  }
  // Fall back to attrs hash map (for void attrs and dynamic attrs not in flatAttrs)
  auto *attrSlot = obj->attrs.Find(attrId);
  if (attrSlot == nullptr && !obj->flatAttrs.empty() && obj->classCodeIndex > 0 &&
      obj->classCodeIndex < codes_.size()) {
    LazyPopulateAttrs(obj, codes_[obj->classCodeIndex]);
    attrSlot = obj->attrs.Find(attrId);
  }
  if (attrSlot != nullptr && attrSlot->Type() != SlotInvalid) {
    if (attrSlot->Type() != SlotVoid) {
      CurrentStack().Back() = *attrSlot;
      LOG_D << "Loaded attr: " << attrName << " = " << ToString(*attrSlot);
      return;
    }
  }

  // Attribute not found or void - search class hierarchy (inherited nested classes)
  std::set<size_t> visited;
  std::vector<size_t> toSearch;
  toSearch.push_back(obj->classCodeIndex);
  while (!toSearch.empty()) {
    size_t searchCodeIdx = toSearch.back();
    toSearch.pop_back();
    if (visited.count(searchCodeIdx) > 0) {
      continue;
    }
    visited.insert(searchCodeIdx);
    const Code &searchCode = codes_[searchCodeIdx];
    // Search this class's symbols for the attribute
    auto symIter = std::find(searchCode.symbols.cbegin(), searchCode.symbols.cend(), attrName);
    if (symIter != searchCode.symbols.cend()) {
      // Found in a base class's symbols - look for it as a class slot (nested class)
      // or as a constant default value
      auto symIndex = static_cast<ssize_t>(std::distance(searchCode.symbols.cbegin(), symIter));
      // Check the init instructions: if DefineClass + StoreLocal for this symbol, it's a nested class
      for (size_t i = 1; i < searchCode.insts.size(); ++i) {
        if (searchCode.insts[i].inst == Inst_StoreLocal && searchCode.insts[i].offset == symIndex) {
          if (searchCode.insts[i - 1].inst == Inst_DefineClass) {
            // Nested class - create a class slot from the DefineClass offset
            size_t nestedCodeIdx = static_cast<size_t>(searchCode.insts[i - 1].offset);
            Slot classSlot;
            classSlot = Slot::Class(new CallableExt());
            classSlot.GetCallable()->codeIndex = nestedCodeIdx;
            classSlot.GetCallable()->module = E().frame_->moduleObject;
            CurrentStack().Back() = classSlot;
            return;
          }
        }
      }
    }
    // Add base classes to search (using cached code indexes if available).
    // baseClassCodeIndexes is lazily populated per-Code and read here; workers
    // share the Code, so populate and read must not interleave with push_back.
    {
      ContainerGuard containerGuard(*this);
      if (searchCode.baseClassCodeIndexes.empty()) {
        // First access - lazily populate from baseClassNames
        for (const auto &baseName : searchCode.baseClassNames) {
          auto globalVarIter = GlobalVars().begin();
          for (size_t gi = 0; gi < GlobalSyms().size() && globalVarIter != GlobalVars().end(); ++gi, ++globalVarIter) {
            if (GlobalSyms()[gi] == baseName && globalVarIter->IsClass()) {
              const_cast<Code &>(searchCode).baseClassCodeIndexes.push_back(globalVarIter->GetCallable()->codeIndex);
              break;
            }
          }
        }
      }
      for (size_t baseIdx : searchCode.baseClassCodeIndexes) {
        toSearch.push_back(baseIdx);
      }
    }
  }

  // Inherited method accessed as a value (e.g. `m = c.F`): cross-module
  // inherited methods have no slot in the instance attrs (no clone), so
  // resolve through the (link-extended) method table and hand out a closure
  // bound to the method's defining class module. Slow path only: the fast
  // path returns earlier whenever the attr slot holds a real value.
  {
    uint32_t methodId2 = InternName(attrName);
    const auto &ownerClassCode = codes_[obj->classCodeIndex];
    auto *mv = ownerClassCode.methodTableFlat.Find(methodId2);
    if (mv != nullptr && *mv < codes_.size() && (codes_[*mv].type == CodeFunction || codes_[*mv].type == CodeGraph)) {
      size_t methodOwner = codes_[*mv].parentClassCodeIndex;
      Object *mModule = nullptr;
      if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass &&
          codes_[methodOwner].definingModulePtr_ != 0) {
        mModule = reinterpret_cast<Object *>(codes_[methodOwner].definingModulePtr_);
      } else {
        mModule = E().frame_->moduleObject;
      }
      auto *callable = new CallableExt();
      callable->codeIndex = *mv;
      callable->module = mModule;
      callable->upvalues = nullptr;
      Slot mSlot = Slot::Function(callable);
      CurrentStack().Back() = mSlot;
      LOG_D << "Loaded inherited method as value: " << attrName;
      return;
    }
  }

  // If attr was explicitly stored as void (e.g. `cache = void` default), return void
  if (attrSlot != nullptr && attrSlot->Type() == SlotVoid) {
    CurrentStack().Back() = *attrSlot;
    LOG_D << "Loaded void attr: " << attrName;
    return;
  }

  // Dict convenience: d.key sugar for d["key"] (SPEC JSON examples such as
  // restored.name / data.a rely on attribute-style access on parsed dicts).
  if (obj->dictData != nullptr) {
    Slot keySlot = Slot::InternedString(stringPool_.Intern(attrName));
    Slot *found = obj->dictData->entries.Find(keySlot);
    if (found != nullptr) {
      CurrentStack().Back() = *found;
      return;
    }
  }

  throw AttributeError("object has no attribute '" + attrName + "'", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
}

// Store attribute to object (obj.attr = val)
// Stack order: [value, object] with object on top
void VM::InstStoreAttr(ssize_t offset) {
  // Symbol pool bounds check removed - compiler guarantees valid offset
  const std::string &attrName = LocalSyms()[offset];
  LOG_D << "offset: " << offset << ", attrName: " << attrName;

  if (CurrentStack().Size() < 2) {
    throw RuntimeError("need value and object for StoreAttr. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Object is on top (loaded after value), value is below
  const auto &objSlot = CurrentStack().Back();
  const auto &valueSlot = *(CurrentStack().rbegin() + 1);

  if (!objSlot.IsObject()) {
    throw TypeError("expected object slot for StoreAttr, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in StoreAttr", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }

  Object *obj = static_cast<Object *>(objSlot.GetPtr());

  // Inline private access check: skip function call for public members
  if (!attrName.empty() && attrName[0] == '_') {
    CheckPrivateAccess(obj, attrName);
  }

  // If the attribute has a compile-time-known flat index, store to flatAttrs only.
  // flatAttrs is the canonical store for class attributes (verified in InstLoadAttr).
  bool stored = false;
  if (!obj->flatAttrs.empty()) {
    auto *flatVal = codes_[E().frame_->code].symIdxToFlatAttrIndex.Find(static_cast<uint32_t>(offset));
    if (flatVal != nullptr) {
      size_t flatIdx = *flatVal;
      if (flatIdx < obj->flatAttrs.size()) {
        obj->flatAttrs[flatIdx] = valueSlot;
        stored = true;
      }
    }
  }

  // Runtime inline cache: check if we've cached a flat index for this attr+class pair.
  // Shared per-Code across parallel workers; copy out under the guard.
  if (!stored && !obj->flatAttrs.empty()) {
    uint64_t packedIc = 0;
    bool icHit = false;
    {
      ContainerGuard containerGuard(*this);
      auto *cached = codes_[E().frame_->code].attrIcCache.Find(static_cast<uint32_t>(offset));
      if (cached != nullptr) {
        packedIc = *cached;
        icHit = true;
      }
    }
    if (icHit) {
      uint32_t classGuard = static_cast<uint32_t>(packedIc >> 32);
      size_t flatIdx = static_cast<size_t>(packedIc & 0xFFFFFFFF);
      if (obj->classCodeIndex == classGuard && flatIdx < obj->flatAttrs.size()) {
        obj->flatAttrs[flatIdx] = valueSlot;
        stored = true;
      }
    }
  }

  if (!stored) {
    uint32_t attrId = SymInternId(offset);
    obj->attrs.Insert(attrId, valueSlot);
    // Try to populate runtime IC for future accesses.
    // When populating IC from a store, also update flatAttrs to stay in sync
    // (the IC redirects reads to flatAttrs, so they must be current).
    if (obj->classCodeIndex > 0 && obj->classCodeIndex < codes_.size()) {
      auto &classCode = codes_[obj->classCodeIndex];
      for (size_t fi = 0; fi < classCode.symInternIds.size(); ++fi) {
        if (classCode.symInternIds[fi] == attrId) {
          if (fi < obj->flatAttrs.size()) {
            obj->flatAttrs[fi] = valueSlot;
          }
          uint64_t packed = (static_cast<uint64_t>(obj->classCodeIndex) << 32) | fi;
          {
            ContainerGuard containerGuard(*this);
            codes_[E().frame_->code].attrIcCache.Insert(static_cast<uint32_t>(offset), packed);
          }
          break;
        }
      }
    }
  }

  // Pop both value and object
  CurrentStack().PopBack();  // pop object
  CurrentStack().PopBack();  // pop value
  LOG_D << "Stored attr: " << attrName << " = " << ToString(valueSlot);
}

// Load attribute from object using flat index directly (compile-time-known)
// Stack: [object] → [value]
size_t VM::RemapAttrFlatIdx(size_t flatIdx, const Object *obj, size_t methodCodeIndex) {
  if (methodCodeIndex >= codes_.size()) {
    return flatIdx;
  }
  const size_t parentCCI = codes_[methodCodeIndex].parentClassCodeIndex;
  const size_t objCCI = obj->classCodeIndex;
  // Common cases: free function (no parent class) or method on its own class.
  if (parentCCI == 0 || parentCCI == objCCI) {
    return flatIdx;
  }
  if (parentCCI >= codes_.size() || objCCI >= codes_.size()) {
    return flatIdx;
  }
  const auto &parentCode = codes_[parentCCI];
  const auto &childCode = codes_[objCCI];
  // Fast path: the attribute name matches at the same flat index (single
  // inheritance appends attrs, so parent and child layouts agree here).
  if (flatIdx < parentCode.symInternIds.size() && flatIdx < childCode.symInternIds.size() &&
      parentCode.symInternIds[flatIdx] == childCode.symInternIds[flatIdx]) {
    return flatIdx;
  }
  // Layout differs (e.g. multiple inheritance): remap by name, cached per
  // (method, object class, flatIdx) so repeated accesses avoid the string hash.
  // The cache is shared per-Code across parallel workers; guard both accesses.
  const uint64_t key = (static_cast<uint64_t>(objCCI) << 32) | static_cast<uint64_t>(flatIdx);
  {
    ContainerGuard containerGuard(*this);
    size_t *cached = codes_[methodCodeIndex].attrRemapCache.Find(key);
    if (cached != nullptr) {
      return *cached;
    }
  }
  size_t remapped = flatIdx;
  if (flatIdx < parentCode.symbols.size()) {
    const auto it = childCode.attrNameToFlatIndex.find(parentCode.symbols[flatIdx]);
    if (it != childCode.attrNameToFlatIndex.end()) {
      remapped = it->second;
      ContainerGuard containerGuard(*this);
      codes_[methodCodeIndex].attrRemapCache.Insert(key, remapped);
    }
  }
  return remapped;
}

// Load attribute from object using flat index directly (compile-time-known)
// Stack: [object] → [value]
void VM::InstLoadAttrImm(ssize_t offset) {
  size_t flatIdx = static_cast<size_t>(offset);
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for LoadAttrImm", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }
  Slot &objSlot = CurrentStack().Back();
  if (!objSlot.IsObject()) {
    throw TypeError("expected object slot for LoadAttrImm, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  Object *obj = static_cast<Object *>(objSlot.GetPtr());
  // When method is inherited, flatIdx refers to parent's symbol pool;
  // remap to child's flat index if layouts differ (e.g. multiple inheritance).
  flatIdx = RemapAttrFlatIdx(flatIdx, obj, E().frame_->code);
  if (flatIdx < obj->flatAttrs.size()) {
    Slot loaded = obj->flatAttrs[flatIdx];
    CurrentStack().PopBack();
    CurrentStack().EmplaceBack(loaded);
    return;
  }
  throw RuntimeError("flat attribute index out of range", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
}

// Store attribute to object using flat index directly (compile-time-known)
// Stack: [value, object] → []
void VM::InstStoreAttrImm(ssize_t offset) {
  size_t flatIdx = static_cast<size_t>(offset);
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("need value and object for StoreAttrImm. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &objSlot = CurrentStack().Back();
  const auto &valueSlot = *(CurrentStack().rbegin() + 1);
  if (!objSlot.IsObject()) {
    throw TypeError("expected object slot for StoreAttrImm, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  Object *obj = static_cast<Object *>(objSlot.GetPtr());
  // Remap flat index for inherited methods (see RemapAttrFlatIdx)
  flatIdx = RemapAttrFlatIdx(flatIdx, obj, E().frame_->code);
  if (flatIdx < obj->flatAttrs.size()) {
    obj->flatAttrs[flatIdx] = valueSlot;
  }
  CurrentStack().PopBack();  // pop object
  CurrentStack().PopBack();  // pop value
}

// Load element from list (arr[index])
// Stack order: [list, index] with index on top
void VM::InstLoadSubscript(ssize_t offset) {
  LOG_D << "offset: " << offset;

  if (CurrentStack().Size() < 2) {
    throw RuntimeError("need list and index for LoadSubscript. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Index is on top, entity is below
  const auto &indexSlot = CurrentStack().Back();
  const auto &entitySlot = *(CurrentStack().rbegin() + 1);

  if (entitySlot.IsString()) {
    // String character access: s[i] returns the COMPLETE
    // UTF-8 character at codepoint index i. For byte-level access use
    // s.byte(i).
    if (!indexSlot.IsInt()) {
      throw TypeError("expected integer index for string subscript, got: " + std::string(GetSlotTypeStr(indexSlot)),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    GcString *gs = entitySlot.GetString();
    if (gs == nullptr || gs->data.empty()) {
      throw IndexError("string index out of bounds: " + std::to_string(indexSlot.GetInt()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    // Operate on the GcStrData directly so substr returns GcStrData
    // (StoreUnique accepts GcStrData via its constructor overload).
    std::string_view strView(gs->data.data(), gs->data.size());
    ssize_t strLen = static_cast<ssize_t>(gs->CodepointCount());
    ssize_t index = indexSlot.GetInt();
    if (index < 0) {
      index += strLen;
    }
    if (index < 0 || index >= strLen) {
      throw IndexError("string index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    size_t uindex = static_cast<size_t>(index);
    // Sequential-subscript anchor: resume the codepoint scan from the last
    // lookup position when the index moves forward. Character loops like
    // `while i < s.len { ... s[i] ... }` then cost O(n) in total instead of
    // O(n^2); random backward access still falls back to a full rescan.
    size_t bytePos;
    size_t anchorIdx = gs->subCacheIdx;
    size_t anchorOff = gs->subCacheOff;
    if (anchorIdx > 0 && anchorIdx <= uindex && anchorOff <= strView.size()) {
      bytePos = CodepointToByteIndex(strView.substr(anchorOff), uindex - anchorIdx) + anchorOff;
    } else {
      bytePos = CodepointToByteIndex(strView, uindex);
    }
    gs->subCacheIdx = uindex;
    gs->subCacheOff = bytePos;
    size_t charByteLen = ValidSeqLenAt(strView, bytePos);
    if (charByteLen == 0) {
      charByteLen = 1;
    }
    if (bytePos + charByteLen > gs->data.size()) {
      charByteLen = gs->data.size() - bytePos;
    }
    Slot result = Slot::String(stringPool_.StoreUnique(gs->data.substr(bytePos, charByteLen)));
    CurrentStack().PopBack();  // pop index
    CurrentStack().PopBack();  // pop string
    LOG_D << "Loaded string subscript: str[" << index << "] = " << result.GetString()->c_str();
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  if (entitySlot.IsBytes()) {
    // Bytes subscript access: b[i] returns the i-th byte as an int (0-255).
    if (!indexSlot.IsInt()) {
      throw TypeError("expected integer index for bytes subscript, got: " + std::string(GetSlotTypeStr(indexSlot)),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    GcBytes *gb = entitySlot.GetBytes();
    if (gb == nullptr || gb->data.empty()) {
      throw IndexError("bytes index out of bounds: " + std::to_string(indexSlot.GetInt()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    ssize_t byteLen = static_cast<ssize_t>(gb->ByteLen());
    ssize_t index = indexSlot.GetInt();
    if (index < 0) {
      index += byteLen;
    }
    if (index < 0 || index >= byteLen) {
      throw IndexError("bytes index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    uint8_t byteVal = static_cast<uint8_t>(static_cast<unsigned char>(gb->data[static_cast<size_t>(index)]));
    Slot result = Slot::Int(static_cast<int64_t>(byteVal));
    CurrentStack().PopBack();  // pop index
    CurrentStack().PopBack();  // pop bytes
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  // Dict subscript access: d[key] where key can be any hashable type
  if (entitySlot.IsObject() && entitySlot.GetPtr() != nullptr) {
    Object *obj = static_cast<Object *>(entitySlot.GetPtr());
    if (obj->dictData != nullptr) {
      ContainerGuard containerGuard(*this);
      Dict *dict = obj->dictData;
      Slot *found = dict->entries.Find(indexSlot);
      if (found == nullptr) {
        throw KeyError("dict key not found: " + ToString(indexSlot), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
      }
      CurrentStack().PopBack();  // pop index
      CurrentStack().PopBack();  // pop entity
      CurrentStack().EmplaceBack(*found);
      LOG_D << "Loaded dict subscript: d[" << ToString(indexSlot) << "] = " << ToString(*found);
      return;
    }
  }

  if (!entitySlot.IsObject()) {
    throw TypeError("expected object or string slot for subscript, got: " + std::string(GetSlotTypeStr(entitySlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (entitySlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in list subscript", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
  }

  if (!indexSlot.IsInt()) {
    throw TypeError("expected integer index for subscript, got: " + std::string(GetSlotTypeStr(indexSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  Object *listObj = static_cast<Object *>(entitySlot.GetPtr());
  ssize_t index = indexSlot.GetInt();

  // Use optimized List storage if available
  if (listObj->listData != nullptr) {
    ContainerGuard containerGuard(*this);
    List *arr = listObj->listData;
    ssize_t listLen = static_cast<ssize_t>(arr->Len());
    if (index < 0) {
      index += listLen;
    }
    if (index < 0 || index >= listLen) {
      throw IndexError("list index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    CurrentStack().PopBack();  // pop index
    CurrentStack().PopBack();  // pop entity
    if (arr->intMode) {
      CurrentStack().EmplaceBack(Slot::Int(arr->intElements[static_cast<size_t>(index)]));
    } else {
      CurrentStack().EmplaceBack(arr->elements[static_cast<size_t>(index)]);
    }
    LOG_D << "Loaded subscript: arr[" << index << "]";
  } else {
    // Legacy: use attrs hash table for non-list objects
    std::string indexStr = std::to_string(index);
    uint32_t indexId = InternName(indexStr);
    auto *elemFound = listObj->attrs.Find(indexId);
    if (elemFound == nullptr) {
      throw IndexError("list index out of bounds: " + indexStr, GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    CurrentStack().PopBack();
    CurrentStack().PopBack();
    CurrentStack().EmplaceBack(*elemFound);
    LOG_D << "Loaded subscript: arr[" << index << "] = " << ToString(*elemFound);
  }
}

// For-in loop head (SPEC iterator protocol + legacy container shapes).
// Stack order: [iter, idx] with idx on top. Produces [elem, newIdx] when a
// value is available, or jumps to offset (the loop exit) when exhausted.
// - SlotIterator: AdvanceIterator drives the iterator (native generators via
//   MakeNativeIterator, map/filter/enumerate/zip chains, range iterators);
//   the cursor lives inside the Iterator object, so idx is passed through.
// - List / String / Bytes: index-based element access identical to
//   LoadSubscript semantics, with the cursor read from idx.
// Dict gains direct support (spec 10.4): the cursor indexes the dense
// insertion-ordered entry storage and yields keys - no iterator object is
// allocated and the live entry count is re-read every iteration, matching
// the list path. Set direct iteration stays rejected (spec 5.2.2 closed
// form list - iterate .members() or iter(s) explicitly).
void VM::InstForInAdvance(ssize_t jumpTarget) {
  LOG_D << "ForInAdvance jumpTarget=" << jumpTarget;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack underflow for ForInAdvance", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot idxSlot = CurrentStack().Back();
  CurrentStack().PopBack();
  Slot iterSlot = CurrentStack().Back();
  CurrentStack().PopBack();

  // --- List (hottest for-in target: check first) ---
  // The length is re-read every iteration: body mutations through aliases
  // stay visible, matching the legacy per-iteration condition semantics.
  if (iterSlot.IsObject() && iterSlot.GetPtr() != nullptr) {
    Object *obj = static_cast<Object *>(iterSlot.GetPtr());
    if (obj->listData != nullptr) {
      ContainerGuard containerGuard(*this);
      obj->listData->FlushIntElements();
      const ssize_t idx = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
      const size_t len = obj->listData->Len();
      if (idx < 0 || static_cast<size_t>(idx) >= len) {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      CurrentStack().EmplaceBack(obj->listData->elements[static_cast<size_t>(idx)]);
      CurrentStack().EmplaceBack(Slot::Int(idx + 1));
      return;
    }
    // --- Dict (spec 10.4: `for k : d` yields keys in first-insertion order) ---
    // The hidden idx local is the cursor: entry `cursor` of the dense
    // insertion-ordered storage (dead entries skipped, live length re-read
    // every iteration - same live-view semantics as the list path). No
    // iterator object is created, so re-loading a dict-typed loop source
    // each iteration cannot restart the walk.
    if (obj->dictData != nullptr) {
      ContainerGuard containerGuard(*this);
      Dict *dict = obj->dictData;
      const ssize_t cursor = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
      if (cursor < 0 || static_cast<size_t>(cursor) >= dict->entries.Size()) {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      auto entry = dict->entries.begin();
      for (ssize_t i = 0; i < cursor; ++i) {
        ++entry;
      }
      CurrentStack().EmplaceBack(entry.Key());
      CurrentStack().EmplaceBack(Slot::Int(cursor + 1));
      return;
    }
  }

  // --- Generator object protocol ---
  // for-in pushes the raw source expression, so a generator object arrives
  // here unwrapped. Step it; StopIteration exits the loop.
  if (IsGeneratorObject(iterSlot)) {
    Slot out;
    try {
      out = DriveGeneratorStep(static_cast<Object *>(iterSlot.GetPtr())->generatorHf);
    } catch (Exception &ex) {
      if (ex.className() == "StopIteration") {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      throw;
    }
    CurrentStack().EmplaceBack(std::move(out));
    CurrentStack().EmplaceBack(idxSlot);
    return;
  }

  // --- SlotIterator protocol ---
  if (iterSlot.Type() == SlotIterator) {
    Iterator *it = iterSlot.GetIterator();
    if (it == nullptr) {
      throw RuntimeError("invalid iterator in for-in loop", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    Slot out;
    try {
      AdvanceIterator(it, out);
    } catch (Exception &ex) {
      if (ex.className() == "StopIteration") {
        E().frame_->pc = jumpTarget;
        E().AnchorIP();
        return;
      }
      throw;
    }
    CurrentStack().EmplaceBack(std::move(out));
    CurrentStack().EmplaceBack(idxSlot);  // cursor lives inside the iterator
    return;
  }

  // --- String (codepoint-based, same as str[index]) ---
  if (iterSlot.IsString()) {
    GcString *gs = iterSlot.GetString();
    if (gs == nullptr) {
      E().frame_->pc = jumpTarget;
      E().AnchorIP();
      return;
    }
    std::string_view strView(gs->data.data(), gs->data.size());
    const ssize_t strLen = static_cast<ssize_t>(gs->CodepointCount());
    const ssize_t index = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
    if (index < 0 || index >= strLen) {
      E().frame_->pc = jumpTarget;
      E().AnchorIP();
      return;
    }
    const size_t bytePos = CodepointToByteIndex(strView, static_cast<size_t>(index));
    size_t charByteLen = ValidSeqLenAt(strView, bytePos);
    if (charByteLen == 0) {
      charByteLen = 1;
    }
    if (bytePos + charByteLen > gs->data.size()) {
      charByteLen = gs->data.size() - bytePos;
    }
    Slot result = Slot::String(stringPool_.StoreUnique(gs->data.substr(bytePos, charByteLen)));
    CurrentStack().EmplaceBack(std::move(result));
    CurrentStack().EmplaceBack(Slot::Int(index + 1));
    return;
  }

  // --- Bytes (byte-based, same as bytes[index]) ---
  if (iterSlot.IsBytes()) {
    GcBytes *gb = iterSlot.GetBytes();
    if (gb == nullptr || gb->data.empty() || idxSlot.GetInt() >= static_cast<ssize_t>(gb->data.size())) {
      E().frame_->pc = jumpTarget;
      E().AnchorIP();
      return;
    }
    const ssize_t index = idxSlot.IsInt() ? idxSlot.GetInt() : 0;
    if (index < 0 || index >= static_cast<ssize_t>(gb->data.size())) {
      E().frame_->pc = jumpTarget;
      E().AnchorIP();
      return;
    }
    const uint8_t byteVal = static_cast<uint8_t>(static_cast<unsigned char>(gb->data[static_cast<size_t>(index)]));
    CurrentStack().EmplaceBack(Slot::Int(static_cast<int64_t>(byteVal)));
    CurrentStack().EmplaceBack(Slot::Int(index + 1));
    return;
  }

  throw TypeError(
    "for-in requires a list, string, bytes, dict, or iterator, got: " + std::string(GetSlotTypeStr(iterSlot)),
    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
}

// Store element to list: arr[index] = value
// Stack order: [value, list, index] with index on top
void VM::InstStoreSubscript(ssize_t offset) {
  LOG_D << "offset: " << offset;

  if (CurrentStack().Size() < 3) {
    throw RuntimeError(
      "need value, list and index for StoreSubscript. stack size: " + std::to_string(CurrentStack().Size()),
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Stack: [value, list, index] with index on top
  const auto &indexSlot = CurrentStack().Back();
  const auto &entitySlot = *(CurrentStack().rbegin() + 1);
  const auto &valueSlot = *(CurrentStack().rbegin() + 2);

  if (entitySlot.IsString()) {
    // String target: the store path cannot mutate a string (immutability,
    // SPEC 9); naming the string keeps the diagnostic from pointing users
    // at the list path.
    throw TypeError("string does not support subscript assignment (strings are immutable); build a new string instead",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (!entitySlot.IsObject()) {
    throw TypeError("expected object slot for list subscript, got: " + std::string(GetSlotTypeStr(entitySlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (entitySlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in list subscript store", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  Object *obj = static_cast<Object *>(entitySlot.GetPtr());

  // Dict subscript store: d[key] = value
  if (obj->dictData != nullptr) {
    ContainerGuard containerGuard(*this);
    Dict *dict = obj->dictData;
    if (!IsLegalContainerKey(indexSlot)) {
      throw TypeError(
        "dict key must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a container, "
        "got: " +
          std::string(GetSlotTypeStr(indexSlot)),
        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    dict->entries[indexSlot] = valueSlot;
    CurrentStack().PopBack();  // pop index/key
    CurrentStack().PopBack();  // pop list/dict entity
    CurrentStack().PopBack();  // pop value
    LOG_D << "Stored dict subscript: d[" << ToString(indexSlot) << "] = " << ToString(valueSlot);
    return;
  }

  if (!indexSlot.IsInt()) {
    throw TypeError("expected integer index for subscript, got: " + std::string(GetSlotTypeStr(indexSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  Object *listObj = static_cast<Object *>(entitySlot.GetPtr());
  ssize_t index = indexSlot.GetInt();

  // Use optimized List storage if available
  if (listObj->listData != nullptr) {
    ContainerGuard containerGuard(*this);
    List *arr = listObj->listData;
    ssize_t listLen = static_cast<ssize_t>(arr->Len());
    if (index < 0) {
      index += listLen;
    }
    if (index < 0) {
      // Negative out-of-range store raises, matching the load path (spec
      // 8.2 negative indexing): clamping to slot 0 silently corrupted
      // element 0 while the same index on read threw IndexError.
      throw IndexError("list index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
    }
    if (static_cast<size_t>(index) >= arr->Len()) {
      // Gap-fill auto-extend (spec 8.4): gaps become int 0 so no
      // <invalid>/void slot can leak into user data (int-mode resize
      // already fills 0), and a hard ceiling keeps a garbage index from
      // turning a single store into an unbounded allocation.
      if (index >= kListMaxElements) {
        throw IndexError("list index out of bounds: " + std::to_string(index), GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
      }
      if (arr->intMode) {
        arr->intElements.resize(static_cast<size_t>(index) + 1, 0);
      } else {
        arr->elements.resize(static_cast<size_t>(index) + 1, Slot::Int(0));
      }
    }
    if (arr->intMode && valueSlot.IsInt()) {
      arr->intElements[static_cast<size_t>(index)] = valueSlot.GetInt();
    } else {
      if (arr->intMode) {
        arr->FlushIntElements();
      }
      arr->elements[static_cast<size_t>(index)] = valueSlot;
    }
  } else {
    // Legacy: use attrs hash table for non-list objects
    std::string indexStr = std::to_string(index);
    uint32_t indexId = InternName(indexStr);
    listObj->attrs.Insert(indexId, valueSlot);

    auto *lenFound = listObj->attrs.Find(LenNameId());
    if (lenFound != nullptr && lenFound->Type() == SlotInt) {
      ssize_t currentLen = lenFound->GetInt();
      if (index >= currentLen) {
        *lenFound = Slot::Int(index + 1);
      }
    }
  }

  // Pop index, list, and value from stack
  CurrentStack().PopBack();  // pop index
  CurrentStack().PopBack();  // pop list
  CurrentStack().PopBack();  // pop value

  LOG_D << "Stored subscript: arr[" << index << "] = " << ToString(valueSlot);
}

// Load slice from list/string (entity[start:end])
// Stack: [entity, start, end] with end on top
void VM::InstLoadSlice(ssize_t offset) {
  LOG_D << "offset: " << offset;

  if (CurrentStack().Size() < 4) {
    throw RuntimeError(
      "need entity, start, end and step for LoadSlice. stack size: " + std::to_string(CurrentStack().Size()),
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const auto &stepSlot = CurrentStack().Back();
  const auto &endSlot = *(CurrentStack().rbegin() + 1);
  const auto &startSlot = *(CurrentStack().rbegin() + 2);
  const auto &entitySlot = *(CurrentStack().rbegin() + 3);

  // Determine step (default 1)
  ssize_t step = 1;
  if (stepSlot.Type() == SlotInt) {
    step = stepSlot.GetInt();
  }
  if (step == 0) {
    throw ValueError("slice step cannot be zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
  }

  if (entitySlot.Type() == SlotString) {
    // String slicing with step: start/end are CODEPOINT
    // indices. The result is built from
    // complete UTF-8 characters; no auto-adjustment of `end` is needed
    // because codepoint boundaries always align with character boundaries.
    GcString *gs = entitySlot.GetString();
    std::string_view strVal(gs ? gs->data.data() : "", gs ? gs->data.size() : 0);
    ssize_t strLen = gs ? static_cast<ssize_t>(gs->CodepointCount()) : 0;

    // Compute start with Python semantics (codepoint index)
    ssize_t start;
    if (startSlot.Type() == SlotInt) {
      start = startSlot.GetInt();
      if (start < 0) {
        start += strLen;
      }
    } else {
      start = step > 0 ? 0 : strLen - 1;
    }
    // Clamp start
    if (step > 0) {
      if (start < 0) {
        start = 0;
      }
      if (start > strLen) {
        start = strLen;
      }
    } else {
      if (start < -1) {
        start = -1;
      }
      if (start >= strLen) {
        start = strLen - 1;
      }
    }

    // Compute end with Python semantics (codepoint index)
    ssize_t end;
    if (endSlot.Type() == SlotInt) {
      end = endSlot.GetInt();
      if (end < 0) {
        end += strLen;
      }
    } else {
      end = step > 0 ? strLen : -1;
    }
    // Clamp end
    if (step > 0) {
      if (end < 0) {
        end = 0;
      }
      if (end > strLen) {
        end = strLen;
      }
    } else {
      if (end < -1) {
        end = -1;
      }
      if (end > strLen) {
        end = strLen;
      }
    }

    // Build result string by stepping through CODEPOINTS (not bytes).
    GcStrData sliceStr;
    if (step > 0 && start < end) {
      // Forward iteration: walk codepoints [start, end).
      size_t bytePos = CodepointToByteIndex(strVal, static_cast<size_t>(start));
      size_t endByte = CodepointToByteIndex(strVal, static_cast<size_t>(end));
      sliceStr.reserve(endByte - bytePos);
      size_t cp = static_cast<size_t>(start);
      while (cp < static_cast<size_t>(end) && bytePos < strVal.size()) {
        size_t clen = ValidSeqLenAt(strVal, bytePos);
        if (clen == 0) {
          clen = 1;
        }
        if (bytePos + clen > strVal.size()) {
          clen = strVal.size() - bytePos;
        }
        sliceStr.append(strVal.data() + bytePos, clen);
        bytePos += clen;
        ++cp;
        // For step > 1, advance (step-1) more codepoints.
        for (ssize_t skip = step - 1; skip > 0 && cp < static_cast<size_t>(end) && bytePos < strVal.size(); --skip) {
          size_t skipLen = ValidSeqLenAt(strVal, bytePos);
          if (skipLen == 0) {
            skipLen = 1;
          }
          bytePos += skipLen;
          ++cp;
        }
      }
    } else if (step < 0 && start > end) {
      // Reverse iteration: walk codepoints from `start` down to `end+1`,
      // stepping by |step|. To avoid repeated O(n) CodepointToByteIndex
      // calls, we precompute byte positions for codepoints in [end+1, start]
      // by walking forward once, then iterate that list in reverse.
      size_t startCp = static_cast<size_t>(start);
      size_t endCp = static_cast<size_t>(end);
      // Collect (bytePos, charLen) for codepoints [endCp+1, startCp].
      // Walk forward from codepoint 0, but only record entries in range.
      struct CharSpan {
        size_t pos;
        size_t len;
      };
      // Lower bound of codepoints we care about (inclusive); the chars we
      // may include in the output are codepoint indices in (endCp, startCp].
      size_t lowerCp = endCp + 1;
      // Upper bound (inclusive).
      size_t upperCp = startCp;
      // Total chars to potentially include.
      size_t totalChars = (upperCp >= lowerCp && upperCp < static_cast<size_t>(strLen)) ? (upperCp - lowerCp + 1) : 0;
      if (totalChars > 0) {
        // Walk forward to find byte positions, collect CharSpan entries.
        CharSpan *spans = nullptr;
        try {
          spans = new CharSpan[totalChars];
        } catch (...) {
          spans = nullptr;
        }
        if (spans != nullptr) {
          size_t bytePos = 0;
          size_t cp = 0;
          size_t spanIdx = 0;
          while (cp <= upperCp && bytePos < strVal.size() && spanIdx < totalChars) {
            size_t clen = ValidSeqLenAt(strVal, bytePos);
            if (clen == 0) {
              clen = 1;
            }
            if (bytePos + clen > strVal.size()) {
              clen = strVal.size() - bytePos;
            }
            if (cp >= lowerCp) {
              spans[spanIdx].pos = bytePos;
              spans[spanIdx].len = clen;
              ++spanIdx;
            }
            bytePos += clen;
            ++cp;
          }
          // Iterate spans in reverse, stepping by |step|.
          // First index in spans: starts at (totalChars - 1) (which
          // corresponds to codepoint `upperCp` = `start`).
          // Each step decrements by |step|.
          ssize_t stepMag = -step;
          for (ssize_t i = static_cast<ssize_t>(totalChars) - 1; i >= 0; i -= stepMag) {
            const CharSpan &span = spans[static_cast<size_t>(i)];
            sliceStr.append(strVal.data() + span.pos, span.len);
          }
          delete[] spans;
        }
      }
    }

    Slot result;
    if (sliceStr.empty()) {
      result = Slot::InternedString(stringPool_.Intern(""));
    } else {
      result = Slot::String(stringPool_.StoreUnique(std::move(sliceStr)));
    }
    CurrentStack().PopBack();  // pop step
    CurrentStack().PopBack();  // pop end
    CurrentStack().PopBack();  // pop start
    CurrentStack().PopBack();  // pop entity
    CurrentStack().EmplaceBack(std::move(result));
    LOG_D << "String slice: [" << start << ":" << end << ":" << step << "]";
    return;
  }

  if (entitySlot.Type() == SlotBytes) {
    // Bytes slicing: indices are byte positions (same semantics as Python
    // bytes slicing). Result is a new bytes object.
    GcBytes *gb = entitySlot.GetBytes();
    ssize_t byteLen = gb ? static_cast<ssize_t>(gb->ByteLen()) : 0;

    ssize_t start;
    if (startSlot.Type() == SlotInt) {
      start = startSlot.GetInt();
      if (start < 0) {
        start += byteLen;
      }
    } else {
      start = step > 0 ? 0 : byteLen - 1;
    }
    if (step > 0) {
      if (start < 0) {
        start = 0;
      }
      if (start > byteLen) {
        start = byteLen;
      }
    } else {
      if (start < -1) {
        start = -1;
      }
      if (start >= byteLen) {
        start = byteLen - 1;
      }
    }

    ssize_t end;
    if (endSlot.Type() == SlotInt) {
      end = endSlot.GetInt();
      if (end < 0) {
        end += byteLen;
      }
    } else {
      end = step > 0 ? byteLen : -1;
    }
    if (step > 0) {
      if (end < 0) {
        end = 0;
      }
      if (end > byteLen) {
        end = byteLen;
      }
    } else {
      if (end < -1) {
        end = -1;
      }
      if (end > byteLen) {
        end = byteLen;
      }
    }

    GcStrData sliceData;
    if (step > 0 && start < end) {
      size_t bytePos = static_cast<size_t>(start);
      size_t endByte = static_cast<size_t>(end);
      sliceData.reserve(endByte - bytePos);
      while (bytePos < endByte && bytePos < static_cast<size_t>(byteLen)) {
        sliceData.append(gb->data.data() + bytePos, 1);
        bytePos += static_cast<size_t>(step);
      }
    } else if (step < 0 && start > end) {
      ssize_t pos = start;
      while (pos > end && pos >= 0) {
        sliceData.append(gb->data.data() + pos, 1);
        pos += step;
      }
    }
    auto *sliceGb = GcNew<GcBytes>(std::move(sliceData));
    Slot result = Slot::Bytes(sliceGb);
    CurrentStack().PopBack();  // pop step
    CurrentStack().PopBack();  // pop end
    CurrentStack().PopBack();  // pop start
    CurrentStack().PopBack();  // pop entity
    CurrentStack().EmplaceBack(std::move(result));
    LOG_D << "Bytes slice: [" << start << ":" << end << ":" << step << "]";
    return;
  }

  if (entitySlot.Type() == SlotObject) {
    // List slicing with step
    Object *listObj = static_cast<Object *>(entitySlot.GetPtr());
    ssize_t listLen = 0;
    if (listObj->listData != nullptr) {
      listLen = static_cast<ssize_t>(listObj->listData->Len());
    }

    // Compute start with Python semantics
    ssize_t start;
    if (startSlot.Type() == SlotInt) {
      start = startSlot.GetInt();
      if (start < 0) {
        start += listLen;
      }
    } else {
      start = step > 0 ? 0 : listLen - 1;
    }
    if (step > 0) {
      if (start < 0) {
        start = 0;
      }
      if (start > listLen) {
        start = listLen;
      }
    } else {
      if (start < -1) {
        start = -1;
      }
      if (start >= listLen) {
        start = listLen - 1;
      }
    }

    // Compute end with Python semantics
    ssize_t end;
    if (endSlot.Type() == SlotInt) {
      end = endSlot.GetInt();
      if (end < 0) {
        end += listLen;
      }
    } else {
      end = step > 0 ? listLen : -1;
    }
    if (step > 0) {
      if (end < 0) {
        end = 0;
      }
      if (end > listLen) {
        end = listLen;
      }
    } else {
      if (end < -1) {
        end = -1;
      }
      if (end > listLen) {
        end = listLen;
      }
    }

    // Create new list object for slice result
    Object *sliceObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(sliceObj));
    auto &gc = GcCollector::instance();
    gc.AddTempRoot(reinterpret_cast<GcHeader *>(sliceObj));
    sliceObj->className = "list";
    sliceObj->classCodeIndex = 0;
    List *sliceData = GcNew<List>();
    sliceObj->listData = sliceData;

    if (listObj->listData != nullptr) {
      if (listObj->listData->intMode) {
        auto &src = listObj->listData->intElements;
        if (step == 1 && start < end) {
          sliceData->intElements.assign(src.begin() + start, src.begin() + end);
        } else if (step > 0 && start < end) {
          sliceData->intElements.reserve(static_cast<size_t>((end - start + step - 1) / step));
          for (ssize_t i = start; i < end; i += step) {
            sliceData->intElements.push_back(src[static_cast<size_t>(i)]);
          }
        } else if (step < 0 && start > end) {
          sliceData->intElements.reserve(static_cast<size_t>((start - end + (-step) - 1) / (-step)));
          for (ssize_t i = start; i > end; i += step) {
            sliceData->intElements.push_back(src[static_cast<size_t>(i)]);
          }
        }
      } else {
        auto &src = listObj->listData->elements;
        sliceData->intMode = false;
        if (step == 1 && start < end) {
          sliceData->elements.assign(src.begin() + start, src.begin() + end);
        } else if (step > 0 && start < end) {
          sliceData->elements.reserve(static_cast<size_t>((end - start + step - 1) / step));
          for (ssize_t i = start; i < end; i += step) {
            sliceData->elements.emplace_back(src[static_cast<size_t>(i)]);
          }
        } else if (step < 0 && start > end) {
          sliceData->elements.reserve(static_cast<size_t>((start - end + (-step) - 1) / (-step)));
          for (ssize_t i = start; i > end; i += step) {
            sliceData->elements.emplace_back(src[static_cast<size_t>(i)]);
          }
        }
      }
    }

    Slot result = Slot::MakeObject(sliceObj);
    gc.RemoveTempRoot(reinterpret_cast<GcHeader *>(sliceObj));
    GcUnref(reinterpret_cast<GcHeader *>(sliceObj));

    CurrentStack().PopBack();  // pop step
    CurrentStack().PopBack();  // pop end
    CurrentStack().PopBack();  // pop start
    CurrentStack().PopBack();  // pop entity
    CurrentStack().EmplaceBack(std::move(result));
    LOG_D << "List slice: [" << start << ":" << end << ":" << step << "] = " << sliceData->Len() << " elements";
    return;
  }

  throw TypeError("expected string or list for LoadSlice, got: " + std::string(GetSlotTypeStr(entitySlot)),
                  GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
}

// Store slice to list (arr[start:end] = val)
void VM::InstStoreSlice(ssize_t offset) {
  LOG_D << "offset: " << offset;

  // Not yet implemented
  throw NotImplementedError("slice assignment not yet implemented", GetCurrentFileName(), GetCurrentLineno(),
                            GetCurrentColStart(), GetCurrentColLen());
}

// Resolve an attribute slot for method-style dispatch. Dynamic attributes
// (assigned at runtime to a name the class does not declare) live in
// obj->attrs; declared attributes live in obj->flatAttrs (InstStoreAttr
// writes declared names there without touching the attrs map, and InstNewObject
// seeds flatAttrs from the class initializer). Callers use this on the
// method-lookup-miss path, so the linear symbol scan only runs for names the
// class does not implement as methods.
const Slot *VM::FindAttrForCall(Object *obj, uint32_t attrId) {
  auto *foundAttr = obj->attrs.Find(attrId);
  if (foundAttr != nullptr) {
    return foundAttr;
  }
  if (obj->classCodeIndex != 0 && obj->classCodeIndex < codes_.size()) {
    const auto &classCode = codes_[obj->classCodeIndex];
    for (size_t fi = 0; fi < classCode.symInternIds.size(); ++fi) {
      if (classCode.symInternIds[fi] == attrId) {
        if (fi < obj->flatAttrs.size()) {
          return &obj->flatAttrs[fi];
        }
        break;
      }
    }
  }
  return nullptr;
}

// Resolve the per-instance method closure that carries captured upvalues.
// A method whose body references enclosing function locals (SPEC 6.7.1
// auto-upvalue) is compiled with freeVarNames and gets a fresh closure per
// instance at class-init time (BuildClassInitVarsCache refuses to snapshot
// free-var methods); the closure is stored in the instance's flatAttrs under
// the method's symbol slot. The method-table dispatch paths only carry the
// code index, so without binding this closure's upvalue array the callee
// frame runs with a null upvalue array and SIGSEGVs on the first
// Load/StoreUpvalue. Checks the dynamic attrs map too, so closures re-held
// there (LazyPopulateAttrs / attr overrides) resolve identically. Returns
// nullptr when no closure with upvalues is reachable for this receiver.
CallableExt *VM::FindMethodClosureWithUpvalues(Object *obj, uint32_t methodId) {
  if (obj == nullptr || obj->classCodeIndex == 0 || obj->classCodeIndex >= codes_.size()) {
    return nullptr;
  }
  const auto &classCode = codes_[obj->classCodeIndex];
  const Slot *attrSlot = nullptr;
  auto *symIdx = classCode.symbolIndexFlat.Find(methodId);
  if (symIdx != nullptr && static_cast<size_t>(*symIdx) < obj->flatAttrs.size()) {
    attrSlot = &obj->flatAttrs[static_cast<size_t>(*symIdx)];
  }
  if (attrSlot == nullptr || (attrSlot->Type() != SlotFunction && attrSlot->Type() != SlotGraph)) {
    auto *dynAttr = obj->attrs.Find(methodId);
    if (dynAttr != nullptr && (dynAttr->Type() == SlotFunction || dynAttr->Type() == SlotGraph)) {
      attrSlot = dynAttr;
    }
  }
  if (attrSlot == nullptr) {
    return nullptr;
  }
  CallableExt *callable = attrSlot->GetCallable();
  if (callable == nullptr || callable->upvalues == nullptr) {
    return nullptr;
  }
  return callable;
}

// Call method on object
// Stack order: [object, methodName, args...] with args on top
void VM::InstCallMethod(ssize_t offset) {
  LOG_D << "offset: " << offset;
  size_t argsSize = static_cast<size_t>(offset);

  if (CurrentStack().Size() < argsSize + 2) {
    throw RuntimeError("not enough slots for CallMethod. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Stack: [object, methodName, arg1, arg2, ...] with last arg on top
  // Find object and method name slots (below arguments)
  const auto &objSlot = *(CurrentStack().rbegin() + argsSize + 1);
  const auto &methodNameSlot = *(CurrentStack().rbegin() + argsSize);

  if (objSlot.Type() != SlotObject && objSlot.Type() != SlotClass && objSlot.Type() != SlotString &&
      objSlot.Type() != SlotBytes) {
    // Coroutine handle method dispatch (c.wait([timeoutMs])).
    if (objSlot.Tag() == Slot::kTagCoro) {
      HeapFrame *coroHf = static_cast<HeapFrame *>(objSlot.GetPtr());
      if (coroHf == nullptr) {
        throw RuntimeError("invalid coroutine handle", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
      }
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleCoroMethod(coroHf, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (objSlot.Type() == SlotException) {
      // Internal VM errors reach .al catch handlers as a raw SlotException
      // (the landing pad binds E().thrownValue_ unchanged). Attribute reads
      // (.message/.lineno/...) already handle this shape; method dispatch
      // must too, or the mandatory `e.toString()` inside a catch handler
      // throws a TypeError that REPLACES the original error - observed as
      // workers dying before their waitGroup.done() and a silent join hang.
      auto *ex = objSlot.GetException();
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      if (methodName != "toString") {
        throw TypeError("exception has no method '" + methodName + "' (use .message/.toString())", GetCurrentFileName(),
                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      std::string s;
      if (ex != nullptr) {
        s += ex->filename;
        s += ':';
        s += std::to_string(ex->lineno);
        s += ':';
        s += std::to_string(ex->colStart);
        s += ": ";
        if (ExceptionStrIncludesClassName(ex)) {
          s += ex->className;
          s += ": ";
        }
        s += ex->message;
      } else {
        s = "<null exception>";
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::InternedString(stringPool_.Intern(s)));
      return;
    }
    if (CoroTraceEnabled()) {
      std::fprintf(
        stderr, "[COROTRACE] callmethod-typeerr coro=%p id=%llu type=%s method=%.40s\n", (void *)E().currentCoro_,
        (unsigned long long)(E().currentCoro_ != nullptr ? E().currentCoro_->logCoroId : 0), GetSlotTypeStr(objSlot),
        methodNameSlot.Type() == SlotString && methodNameSlot.GetString() != nullptr
          ? methodNameSlot.GetString()->c_str()
          : "?");
    }
    throw TypeError("expected object or string slot for CallMethod, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // String method dispatch
  if (objSlot.Type() == SlotString) {
    const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";
    const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
    SlotArgsView argsView(argsBase, argsSize);
    Slot result = HandleStringMethod(objSlot.GetString(), methodName, argsView);
    for (size_t i = 0; i < argsSize + 2; ++i) {
      CurrentStack().PopBack();
    }
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  // Bytes method dispatch
  if (objSlot.Type() == SlotBytes) {
    const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";
    const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
    SlotArgsView argsView(argsBase, argsSize);
    Slot result = HandleBytesMethod(objSlot.GetBytes(), methodName, argsView);
    for (size_t i = 0; i < argsSize + 2; ++i) {
      CurrentStack().PopBack();
    }
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  // List method dispatch
  if (objSlot.Type() == SlotObject) {
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    if (obj->generatorHf != nullptr) {
      // Generator object: next()/iter() dispatch (before class method lookup,
      // generator objects carry no class).
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleGeneratorMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->mutexData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result = HandleMutexMethod(obj, methodName, argsView, &parked);
      if (parked) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->atomicData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleAtomicMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->scopeData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result = HandleScopeMethod(obj, methodName, argsView, &parked);
      if (parked) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->chanData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString() != nullptr ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result = HandleChannelMethod(obj, methodName, argsView, &parked);
      if (parked) {
        // CoroBlock parked the coroutine: rewind so the instruction
        // re-dispatches on resume (same pattern as the waitGroup wait).
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    if (obj->listData != nullptr) {
      ContainerGuard containerGuard(*this);
      const char *methodStr = methodNameSlot.GetString()->c_str();
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(0)) {
          if (obj->listData->intMode) {
            Slot &arg = CurrentStack()[CurrentStack().Size() - argsSize];
            if (arg.IsInt()) {
              obj->listData->intElements.push_back(arg.GetInt());
            } else {
              obj->listData->FlushIntElements();
              obj->listData->elements.push_back(arg);
            }
          } else {
            obj->listData->elements.push_back(CurrentStack()[CurrentStack().Size() - argsSize]);
          }
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(Slot::MakeObject(obj));
          return;
        }
        if (argsSize == 0 && methodStr == CachedMethodName(1)) {
          List *arr = obj->listData;
          if (arr->intMode) {
            if (arr->intElements.empty()) {
              throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
            }
            Slot result = Slot::Int(arr->intElements.back());
            arr->intElements.pop_back();
            for (size_t i = 0; i < argsSize + 2; ++i) {
              CurrentStack().PopBack();
            }
            CurrentStack().EmplaceBack(std::move(result));
            return;
          }
          auto &elements = obj->listData->elements;
          if (elements.empty()) {
            throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                             GetCurrentColLen());
          }
          Slot result = std::move(elements.back());
          elements.pop_back();
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleListMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Dict method dispatch
    if (obj->dictData != nullptr) {
      ContainerGuard containerGuard(*this);
      const char *methodStr = methodNameSlot.GetString()->c_str();
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(3)) {
          bool found = obj->dictData->entries.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          Slot result;
          result = Slot::Bool(found);
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
        if (argsSize >= 1 && methodStr == CachedMethodName(4)) {
          Slot *found = obj->dictData->entries.Find(CurrentStack()[CurrentStack().Size() - argsSize]);
          if (found == nullptr) {
            Slot result;
            if (argsSize >= 2) {
              result = CurrentStack().Back();
            } else {
              result = Slot::Void();
            }
            for (size_t i = 0; i < argsSize + 2; ++i) {
              CurrentStack().PopBack();
            }
            CurrentStack().EmplaceBack(std::move(result));
            return;
          }
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(*found);
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleDictMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Set method dispatch (pointer-comparison fast paths)
    if (obj->setData != nullptr) {
      ContainerGuard containerGuard(*this);
      const char *methodStr = methodNameSlot.GetString()->c_str();
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(2)) {
          if (!IsLegalContainerKey(CurrentStack()[CurrentStack().Size() - argsSize])) {
            throw TypeError(
              "set element must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
              "container, got: " +
                std::string(GetSlotTypeStr(CurrentStack()[CurrentStack().Size() - argsSize])),
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          obj->setData->members.Insert(CurrentStack()[CurrentStack().Size() - argsSize]);
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(Slot::MakeObject(obj));
          return;
        }
        if (argsSize >= 1 && methodStr == CachedMethodName(3)) {
          bool found = obj->setData->members.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
          for (size_t i = 0; i < argsSize + 2; ++i) {
            CurrentStack().PopBack();
          }
          Slot result;
          result = Slot::Bool(found);
          result = Slot::Bool(found);
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleSetMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // WaitGroup method dispatch
    if (obj->waitData != nullptr) {
      const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWaitGroupMethod(obj, methodName, argsView);
      // CoroBlock was called (wg.wait() with a pending counter): rewind PC so
      // the instruction re-dispatches on resume, and leave [obj, methodName,
      // args...] untouched so the resume sees the correct layout. Mirrors the
      // InstCallIntrin CoroBlock pattern.
      // parkTeardown keeps this true if a concurrent CoroUnblock already
      // flipped the state to READY (see the CallNative yield check).
      if (E().currentCoro_ != nullptr &&
          (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        E().coroYieldRequested_ = true;
        return;
      }
      for (size_t i = 0; i < argsSize + 2; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

  Object *obj = objSlot.Type() == SlotObject ? static_cast<Object *>(objSlot.GetPtr()) : nullptr;
  const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";

  // Inline private access check: skip function call for public methods
  if (obj != nullptr && !methodName.empty() && methodName[0] == '_') {
    CheckPrivateAccess(obj, methodName);
  }

  // Capture caller stack before PushFrame changes CurrentStack()
  auto &callerStack = CurrentStack();

  if (obj != nullptr) {
    GcString *methodGs = methodNameSlot.GetString();
    uint32_t methodId = 0;
    auto &gsCache = E().methodNameGsCache;
    auto *cachedId = gsCache.Find(reinterpret_cast<uint64_t>(methodGs));
    if (cachedId != nullptr) {
      methodId = *cachedId;
    } else {
      methodId = InternName(methodName);
      gsCache.Insert(reinterpret_cast<uint64_t>(methodGs), methodId);
    }
    auto *foundAttr = obj->attrs.Find(methodId);
    if (foundAttr != nullptr && (foundAttr->Type() == SlotClass || foundAttr->Type() == SlotNativeClass)) {
      Slot classSlot = *foundAttr;
      // Read args via rbegin (same pattern as other InstCallMethod paths),
      // then truncate + rebuild for InstNewObject.
      // argsSize is typically 0-3, so the vector allocation is negligible.
      std::vector<Slot> savedArgs(argsSize);
      for (size_t i = 0; i < argsSize; ++i) {
        savedArgs[i] = *(callerStack.rbegin() + argsSize - 1 - i);
      }
      callerStack.Resize(callerStack.Size() - argsSize - 2);
      callerStack.EmplaceBack(std::move(classSlot));
      for (auto &arg : savedArgs) {
        callerStack.EmplaceBack(std::move(arg));
      }
      InstNewObject(static_cast<ssize_t>(argsSize));
      return;
    }
    // Native function in module namespace
    if (foundAttr != nullptr && foundAttr->Type() == SlotNativeFunc) {
      auto nativeFunc = reinterpret_cast<LangNativeFunc>(foundAttr->GetNativeFunc()->func);
      auto *apiStruct = static_cast<LangModuleApi *>(foundAttr->GetNativeFunc()->api);
      // Parallel runtime: per-thread clone of the shared api struct (same
      // rationale as CallNative).
      apiStruct = CloneApiForThread(apiStruct);

      // Set namespaceObj to the receiver object so native methods can access it
      apiStruct->namespaceObj = obj;
      // Set heap_frame to current coroutine (nullptr if not in coroutine context)
      apiStruct->heapFrame = E().currentCoro_;
      // Set resume_context only when re-dispatching a yielded native instruction
      if (E().currentCoro_ != nullptr && E().currentCoro_->coroResumingNative) {
        apiStruct->resumeContext = E().currentCoro_->coroNativeContext;
        E().currentCoro_->coroResumingNative = false;
        E().currentCoro_->coroNativeContext = nullptr;
      } else {
        apiStruct->resumeContext = nullptr;
      }
      // Status-form error slot: per invocation (the thread's api clone is
      // reused across calls, so a stale pending error must never leak).
      apiStruct->pendingErrorTypeName = nullptr;
      apiStruct->pendingErrorMsg = nullptr;

      // Convert args to LangSlot array
      LangSlotScopeGuard lsg;
      std::vector<LangSlot> langArgs(argsSize);
      for (size_t i = 0; i < argsSize; ++i) {
        langArgs[i] = ConvertVmSlotToLangSlot(this, *(callerStack.rbegin() + argsSize - 1 - i));
      }

      // Call native method. GcGuard protects GC objects referenced only by
      // C++ locals inside the native function (and resultSlot while it is
      // still in a local) from being swept - SweepPhase only sees VM roots.
      GcGuard _g;
      LangSlot resultSlot;
      LOG_D << "NATIVE-CALL> CallMethod name=" << methodName << " native=" << (void *)nativeFunc << " argc=" << argsSize
            << CoroTag();
      try {
        resultSlot = nativeFunc(apiStruct, langArgs.data(), static_cast<int>(argsSize));
      } catch (...) {
        LOG_D << "NATIVE-CALL< CallMethod THREW name=" << methodName << CoroTag();
        // nativeFunc threw: langArgs' LangFuncRef / strdup'd strings and the
        // leftover s_langSlotOwnedStrings were never consumed (the cleanup
        // below is bypassed by unwinding). Free them now, while the tracking
        // sets are still intact and before ~LangSlotScopeGuard discards them -
        // otherwise they leak (e.g. streaming http.post whose chunkCb throws).
        CleanupUnconsumedArgs(langArgs.data(), argsSize);
        throw;
      }
      LOG_D << "NATIVE-CALL< CallMethod returned name=" << methodName << CoroTag();

      // If CoroBlock was called (yield), rewind PC so instruction is re-dispatched on resume
      // A concurrent off-thread CoroUnblock can win the WAITING->READY CAS between the
      // ApiCoroBlock publication and this check, so state alone can read READY even though
      // the native call yielded. parkTeardown is armed before that publication and cleared
      // only at the slice-end teardown - it keeps this check true in that window.
      if (E().currentCoro_ != nullptr &&
          (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
        if (resultSlot.type == LANG_SLOT_STRING) {
          FreeLangSlotString(resultSlot.value.strVal);
        }
        FreeLangSlotFunction(resultSlot);
        ConsumeLangSlotGCRef(resultSlot, langArgs.data(), argsSize);
        CleanupUnconsumedArgs(langArgs.data(), argsSize);
        // ~LangSlotScopeGuard calls PopLangSlotScope()
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;  // Must update pc too - E().AnchorIP() uses it on resume
        E().coroYieldRequested_ = true;                    // Exit dispatch loop so pump can be called
        return;
      }

      // Status-form error (SetPendingError): consume the slot and raise the
      // equivalent typed exception here, inside the VM's own frames (no C++
      // exception crossed the module boundary). Same cleanup as the throw
      // path, and the returned value is discarded.
      if (apiStruct->pendingErrorMsg != nullptr || apiStruct->pendingErrorTypeName != nullptr) {
        const char *pendingTypeName = apiStruct->pendingErrorTypeName;
        const char *pendingMsg = apiStruct->pendingErrorMsg;
        apiStruct->pendingErrorTypeName = nullptr;
        apiStruct->pendingErrorMsg = nullptr;
        if (resultSlot.type == LANG_SLOT_STRING) {
          FreeLangSlotString(resultSlot.value.strVal);
        }
        FreeLangSlotFunction(resultSlot);
        ConsumeLangSlotGCRef(resultSlot, langArgs.data(), argsSize);
        CleanupUnconsumedArgs(langArgs.data(), argsSize);
        RuntimeError err(pendingMsg != nullptr ? pendingMsg : "native method failed", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        if (pendingTypeName != nullptr) {
          err.setClassName(pendingTypeName);
        }
        throw err;
      }

      Slot vmResult = ConvertLangSlotToVmSlot(this, resultSlot);

      ConsumeLangSlotGCRef(resultSlot, langArgs.data(), argsSize);

      CleanupUnconsumedArgs(langArgs.data(), argsSize);
      // ~LangSlotScopeGuard calls PopLangSlotScope()

      // Pop obj + methodName + args from stack, push result
      for (size_t i = 0; i < argsSize + 2; ++i) {
        callerStack.PopBack();
      }
      callerStack.EmplaceBack(std::move(vmResult));
      LOG_D << "Call native method: " << obj->className << "." << methodName;
      return;
    }
  }

  // Look up method in class definition (with inheritance chain support)
  size_t classCodeIndex = objSlot.Type() == SlotObject ? obj->classCodeIndex : objSlot.GetCallable()->codeIndex;
  const std::string &className = objSlot.Type() == SlotObject ? obj->className : codes_[classCodeIndex].name;

  // Use pre-computed method table (O(1) lookup)
  size_t methodCodeIndex = 0;
  bool foundMethod = false;

  const auto &methodTableFlat = codes_[classCodeIndex].methodTableFlat;
  uint32_t methodId = InternName(methodName);
  auto *methodVal = methodTableFlat.Find(methodId);
  if (methodVal != nullptr) {
    methodCodeIndex = *methodVal;
    foundMethod = true;
  }

  if (!foundMethod) {
    // Method-not-found fallback (SPEC 7.5.9): an attribute holding a callable
    // value is invoked directly. User arguments map to vars[0..] - the
    // receiver is NOT injected for plain function values. Only callables
    // whose first parameter is named 'this' (bound method references on
    // class-like receivers) receive the object as vars[0].
    if (obj != nullptr) {
      auto *foundAttr = FindAttrForCall(obj, methodId);
      if (foundAttr != nullptr && (foundAttr->Type() == SlotFunction || foundAttr->Type() == SlotGraph)) {
        const auto callableCodeIdx = foundAttr->GetCallable()->codeIndex;
        bool injectThis = false;
        bool isGenerator = false;
        if (callableCodeIdx >= 0 && static_cast<size_t>(callableCodeIdx) < codes_.size() &&
            obj->classCodeIndex < codes_.size() && codes_[obj->classCodeIndex].type == CodeClass) {
          const auto &attrCode = codes_[static_cast<size_t>(callableCodeIdx)];
          injectThis = !attrCode.argNames.empty() && attrCode.argNames[0] == "this";
          isGenerator = foundAttr->Type() == SlotFunction && attrCode.isGenerator;
        }
        // Generator call: build the suspended generator frame instead of
        // running the body inline.
        if (isGenerator) {
          std::vector<Slot> callArgs(argsSize);
          for (size_t i = 0; i < argsSize; ++i) {
            callArgs[i] = *(callerStack.rbegin() + static_cast<ptrdiff_t>(argsSize - 1 - i));
          }
          callerStack.Resize(callerStack.Size() - argsSize - 2);  // pop args + name + obj
          Slot genSlot =
            MakeGeneratorFromCall(callableCodeIdx, static_cast<Object *>(foundAttr->GetCallable()->module),
                                  foundAttr->GetCallable()->upvalues, injectThis ? obj : nullptr, std::move(callArgs));
          callerStack.EmplaceBack(std::move(genSlot));
          return;
        }
        const Slot callable = *foundAttr;
        E().frame_ = PushFrame(callable.GetCallable()->codeIndex);
        E().frame_->moduleObject = static_cast<Object *>(callable.GetCallable()->module);
        E().frame_->upvalues = callable.GetCallable()->upvalues;

        if (traceActive_) {
          E().lastTraceLineno_ = 0;
          CallTraceHook("call", Slot::String(InternString(methodName.c_str())));
        }

        const size_t argBase = injectThis ? 1u : 0u;
        if (injectThis) {
          E().frame_->vars[0] = objSlot;
        }
        for (size_t i = 0; i < argsSize; ++i) {
          E().frame_->vars[i + argBase] = *(callerStack.rbegin() + argsSize - 1 - i);
        }
        // Fill default values for omitted arguments
        if (callableCodeIdx >= 0 && static_cast<size_t>(callableCodeIdx) < codes_.size()) {
          const auto &callableCode = codes_[static_cast<size_t>(callableCodeIdx)];
          size_t callableParamsSize = callableCode.argNames.size();
          for (size_t i = argsSize + argBase; i < callableParamsSize; ++i) {
            const auto &defaultVal = callableCode.argDefaults[i];
            if (!HasArgDefault(defaultVal)) {
              throw TypeError(
                "missing required argument '" + callableCode.argNames[i] + "' for " + callableCode.name + "'.",
                GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            E().frame_->vars[i] = ConvertConstType(defaultVal);
          }
        }

        for (size_t i = 0; i < argsSize + 2; ++i) {
          callerStack.PopBack();
        }

        E().AnchorIP();
        LOG_D << "Call object attr callable: " << obj->className << "." << methodName;
        return;
      }
    }
    throw AttributeError("class '" + className + "' has no method '" + methodName + "'", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Generator method call: build the suspended generator frame (vars[0] =
  // this) instead of running the body inline.
  if (codes_[methodCodeIndex].isGenerator) {
    std::vector<Slot> callArgs(argsSize);
    for (size_t i = 0; i < argsSize; ++i) {
      callArgs[i] = *(callerStack.rbegin() + static_cast<ptrdiff_t>(argsSize - 1 - i));
    }
    // Same module resolution as the inline method path below (defining
    // module, then the classDefiningModule_ map, then enclosing frames).
    Object *defModule = nullptr;
    size_t ccIdx = obj->classCodeIndex;
    if (ccIdx < codes_.size() && codes_[ccIdx].definingModulePtr_ != 0) {
      defModule = reinterpret_cast<Object *>(codes_[ccIdx].definingModulePtr_);
    } else {
      Object *foundModule = nullptr;
      {
        ContainerGuard containerGuard(*this);
        auto *modPtr = classDefiningModule_.Find(ccIdx);
        if (modPtr != nullptr) {
          foundModule = *modPtr;
        }
      }
      if (foundModule != nullptr) {
        defModule = foundModule;
      } else {
        for (int fi = static_cast<int>(E().frameDepth_) - 2; fi >= 0; --fi) {
          if (E().frameStack_[fi].moduleObject != nullptr) {
            defModule = E().frameStack_[fi].moduleObject;
            break;
          }
        }
      }
    }
    // Bind the generator method's captured upvalues from the per-instance
    // closure (same contract as the inline method path below); the generator
    // frame pins the receiver via vars[0] = this, which keeps the closure (and
    // its upvalue array) alive across suspensions.
    Upvalue **genMethodUpvalues = nullptr;
    if (!codes_[methodCodeIndex].freeVarNames.empty()) {
      CallableExt *methodClosure = FindMethodClosureWithUpvalues(obj, methodId);
      if (methodClosure == nullptr) {
        throw RuntimeError(
          "generator method '" + methodName + "' of '" + className +
            "' captures free variables but no instance "
            "closure is available (the instance must be created while the captured variable is still in scope)",
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      genMethodUpvalues = methodClosure->upvalues;
    }
    Slot genSlot = MakeGeneratorFromCall(methodCodeIndex, defModule, genMethodUpvalues, obj, std::move(callArgs));
    for (size_t i = 0; i < argsSize + 2; ++i) {
      callerStack.PopBack();
    }
    callerStack.EmplaceBack(std::move(genSlot));
    return;
  }

  // Create new frame for method call
  const auto &methodCode = codes_[methodCodeIndex];
  E().frame_ = PushFrame(methodCodeIndex);
  E().frame_->type = CodeFunction;
  // Bind the method's captured upvalues (SPEC 6.7.1 auto-upvalue): methods
  // referencing enclosing function locals get a fresh per-instance closure in
  // flatAttrs; the method-table fast path only carries the code index, so the
  // array must be resolved from the receiver here (the attr-callable fallback
  // below does the same for attribute-held callables). Without the binding the
  // first Load/StoreUpvalue in the body faults on a null array.
  if (!methodCode.freeVarNames.empty()) {
    CallableExt *methodClosure = FindMethodClosureWithUpvalues(obj, methodId);
    if (methodClosure == nullptr) {
      throw RuntimeError("method '" + methodName + "' of '" + className +
                           "' captures free variables but no instance closure is "
                           "available (the instance must be created while the captured variable is still in scope)",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    methodClosure->retain();
    E().frame_->upvalues = methodClosure->upvalues;
    // Anchor the closure for the call duration (same contract as InstDoCall's
    // retainedCallable): the frame borrows the array, the retained slot keeps
    // ~CallableExt away until the frame is reused.
    E().frame_->retainedCallable = Slot::Function(methodClosure);
  }

  // Set moduleObject - prefer the class's defining module (set at definition time)
  if (objSlot.Type() == SlotClass && objSlot.GetCallable()->module != nullptr) {
    E().frame_->moduleObject = static_cast<Object *>(objSlot.GetCallable()->module);
  } else if (objSlot.Type() == SlotObject) {
    // For instance method calls, use the defining module of the class that
    // OWNS the method (the class whose symbol pool the body was compiled
    // against). For own and same-module-inherited methods that is the
    // receiver's class; for cross-module inherited methods (resolved through
    // LinkClassMethods) it is the parent's class, so module-qualified
    // references in the body resolve through the defining module's imports.
    // InstLoadGlobal offsets are compiled relative to the defining module's
    // symbol pool, so using the caller's moduleObject would resolve to wrong
    // names (the bug).
    size_t ownerIdx = obj->classCodeIndex;
    size_t methodOwner = methodCode.parentClassCodeIndex;
    if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass) {
      ownerIdx = methodOwner;
    }
    if (ownerIdx < codes_.size() && codes_[ownerIdx].definingModulePtr_ != 0) {
      E().frame_->moduleObject = reinterpret_cast<Object *>(codes_[ownerIdx].definingModulePtr_);
    } else {
      Object *foundModule = nullptr;
      {
        ContainerGuard containerGuard(*this);
        auto *modPtr = classDefiningModule_.Find(ownerIdx);
        if (modPtr != nullptr) {
          foundModule = *modPtr;
        }
      }
      if (foundModule != nullptr) {
        E().frame_->moduleObject = foundModule;
      } else {
        for (int fi = static_cast<int>(E().frameDepth_) - 2; fi >= 0; --fi) {
          if (E().frameStack_[fi].moduleObject != nullptr) {
            E().frame_->moduleObject = E().frameStack_[fi].moduleObject;
            break;
          }
        }
      }
    }
  }

  // Push 'this' (the object) as first argument
  E().frame_->vars[0] = objSlot;

  // Copy other arguments (in order from bottom)
  for (size_t i = 0; i < argsSize; ++i) {
    E().frame_->vars[i + 1] = *(callerStack.rbegin() + argsSize - 1 - i);
  }
  // Fill default values for omitted arguments
  size_t paramsSize = methodCode.argNames.size();
  for (size_t i = argsSize + 1; i < paramsSize; ++i) {
    const auto &defaultVal = methodCode.argDefaults[i];
    if (!HasArgDefault(defaultVal)) {
      throw TypeError("missing required argument '" + methodCode.argNames[i] + "' for method '" + methodName + "'",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    E().frame_->vars[i] = ConvertConstType(defaultVal);
  }

  if (traceActive_) {
    E().lastTraceLineno_ = 0;
    CallTraceHook("call", Slot::String(InternString(methodName.c_str())));
  }

  // Restore closure for inherited methods
  // methodCode.parentClassCodeIndex tells which class this method belongs to
  size_t parentClassCodeIndex = methodCode.parentClassCodeIndex;
  if (parentClassCodeIndex != 0 && parentClassCodeIndex != classCodeIndex) {
    // Inherited method - populate frame.names from parent class symbols/constants
    // Use cached closure if available (built on first call, shared across calls)
    Code &methodCodeMut = const_cast<Code &>(methodCode);
    const Code &parentClassCode = codes_[parentClassCodeIndex];
    using ClosureMap = std::unordered_map<std::string, Slot>;
    auto *closureMap = static_cast<ClosureMap *>(methodCodeMut.cachedClosure);
    if (closureMap != nullptr) {
      // Fast path: copy cached closure directly to frame names
      for (const auto &[symName, cachedSlot] : *closureMap) {
        E().frame_->Names()[symName] = cachedSlot;
      }
      LOG_D << "Restored closure from cache for " << parentClassCode.name << " with " << closureMap->size()
            << " symbols";
    } else {
      // Slow path: build closure from parent class symbols/constants, then cache it
      closureMap = new ClosureMap();
      for (size_t i = 0; i < parentClassCode.symbols.size(); ++i) {
        const std::string &symName = parentClassCode.symbols[i];
        Slot slot;
        bool hasValidSlot = false;

        if (i < parentClassCode.constants.size() && parentClassCode.constants[i].type != End) {
          // Normal constant - convert to Slot (pre-converted)
          slot = ConvertConstType(parentClassCode.constants[i]);
          hasValidSlot = true;
        } else {
          // Invalid placeholder - check if it's a nested class
          // Nested classes have their own Code entry, find by name
          for (size_t c = parentClassCodeIndex + 1; c < codes_.size(); ++c) {
            if (codes_[c].type == CodeClass && codes_[c].name == symName) {
              // Found nested class - create SlotClass
              auto *callable = new CallableExt();
              callable->codeIndex = c;
              callable->module = nullptr;
              slot = Slot::Class(callable);
              hasValidSlot = true;
              LOG_D << "Found nested class " << symName << " at code index " << c;
              break;
            }
          }
        }

        if (hasValidSlot) {
          (*closureMap)[symName] = slot;
          E().frame_->Names()[symName] = slot;
          LOG_D << "Restored closure symbol: " << symName;
        }
      }
      methodCodeMut.cachedClosure = closureMap;
      LOG_D << "Built and cached closure from parent class " << parentClassCode.name << " with " << closureMap->size()
            << " symbols";
    }
  }

  // Pop object, method name, and arguments
  for (size_t i = 0; i < argsSize + 2; ++i) {
    callerStack.PopBack();
  }

  E().AnchorIP();

  LOG_D << "Call method: " << className << "." << methodName;
}

// Call method with method name from constant pool (fused: removes LoadConst dispatch + stack slot).
// Stack: [object, arg1, ..., argN] - no method name on stack. offset = (argCount << 24) | constIdx.
// Handles pointer-comparison fast paths inline to avoid vector insert overhead for hot methods.
// Falls through to InstCallMethod (with insert) for dynamic dispatch (class methods, native calls).
void VM::InstCallMethodImm(ssize_t offset) {
  LOG_D << "offset: " << offset;
  size_t argsSize = static_cast<size_t>(offset) >> 24;
  size_t methodNameIdx = static_cast<size_t>(offset) & 0xFFFFFF;

  if (CurrentStack().Size() < argsSize + 1) {
    throw RuntimeError("not enough slots for CallMethodImm. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  auto &objSlot = *(CurrentStack().rbegin() + argsSize);
  const char *methodStr = codes_[E().frame_->code].constants[methodNameIdx].value.str;

  // mutex/atomic/coScope method dispatch.
  if (objSlot.Type() == SlotObject) {
    Object *wObj = static_cast<Object *>(objSlot.GetPtr());
    if (wObj != nullptr && (wObj->mutexData != nullptr || wObj->atomicData != nullptr || wObj->scopeData != nullptr)) {
      const std::string &methodName = methodStr != nullptr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result;
      if (wObj->mutexData != nullptr) {
        result = HandleMutexMethod(wObj, methodName, argsView, &parked);
      } else if (wObj->atomicData != nullptr) {
        result = HandleAtomicMethod(wObj, methodName, argsView);
      } else {
        result = HandleScopeMethod(wObj, methodName, argsView, &parked);
      }
      if (parked) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

  // Channel method dispatch (chan.send/recv/...).
  if (objSlot.Type() == SlotObject) {
    Object *chanObj = static_cast<Object *>(objSlot.GetPtr());
    if (chanObj != nullptr && chanObj->chanData != nullptr) {
      const std::string &methodName = methodStr != nullptr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      bool parked = false;
      Slot result = HandleChannelMethod(chanObj, methodName, argsView, &parked);
      if (parked) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        return;
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

  // Coroutine handle method dispatch (c.wait([timeoutMs])).
  if (objSlot.Tag() == Slot::kTagCoro) {
    HeapFrame *coroHf = static_cast<HeapFrame *>(objSlot.GetPtr());
    if (coroHf == nullptr) {
      throw RuntimeError("invalid coroutine handle", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    const std::string &methodName = methodStr != nullptr ? methodStr : "";
    const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
    SlotArgsView argsView(argsBase, argsSize);
    Slot result = HandleCoroMethod(coroHf, methodName, argsView);
    for (size_t i = 0; i < argsSize + 1; ++i) {
      CurrentStack().PopBack();
    }
    CurrentStack().EmplaceBack(std::move(result));
    return;
  }

  // String method dispatch
  if (objSlot.Type() == SlotString) {
    goto callmethodimm_fallback;
  }

  // List method dispatch (pointer-comparison fast paths)
  if (objSlot.Type() == SlotObject) {
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    if (obj->listData != nullptr) {
      ContainerGuard containerGuard(*this);
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(0)) {
          Slot &arg = CurrentStack().Back();
          if (obj->listData->intMode) {
            if (arg.IsInt()) {
              obj->listData->intElements.push_back(arg.GetInt());
            } else {
              obj->listData->FlushIntElements();
              obj->listData->elements.push_back(arg);
            }
          } else {
            obj->listData->elements.push_back(arg);
          }
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(Slot::MakeObject(obj));
          return;
        }
        if (argsSize == 0 && methodStr == CachedMethodName(1)) {
          auto *arr = obj->listData;
          if (arr->intMode) {
            if (arr->intElements.empty()) {
              throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(),
                               GetCurrentColStart(), GetCurrentColLen());
            }
            int64_t val = arr->intElements.back();
            arr->intElements.pop_back();
            for (size_t i = 0; i < argsSize + 1; ++i) {
              CurrentStack().PopBack();
            }
            CurrentStack().EmplaceBack(Slot::Int(val));
            return;
          }
          if (arr->elements.empty()) {
            throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                             GetCurrentColLen());
          }
          Slot result = std::move(arr->elements.back());
          arr->elements.pop_back();
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleListMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Dict method dispatch (pointer-comparison fast paths)
    if (obj->dictData != nullptr) {
      ContainerGuard containerGuard(*this);
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(3)) {
          bool found = obj->dictData->entries.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          Slot result;
          result = Slot::Bool(found);
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
        if (argsSize >= 1 && methodStr == CachedMethodName(4)) {
          Slot *found = obj->dictData->entries.Find(CurrentStack()[CurrentStack().Size() - argsSize]);
          if (found == nullptr) {
            Slot result;
            if (argsSize >= 2) {
              result = CurrentStack().Back();
            } else {
              result = Slot::Void();
            }
            for (size_t i = 0; i < argsSize + 1; ++i) {
              CurrentStack().PopBack();
            }
            CurrentStack().EmplaceBack(std::move(result));
            return;
          }
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(*found);
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleDictMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Generator method dispatch (fused-name path: stack is [obj, args...]).
    if (obj->generatorHf != nullptr) {
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleGeneratorMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // Set method dispatch (pointer-comparison fast paths)
    if (obj->setData != nullptr) {
      ContainerGuard containerGuard(*this);
      if (methodStr) {
        if (argsSize >= 1 && methodStr == CachedMethodName(2)) {
          if (!IsLegalContainerKey(CurrentStack().Back())) {
            throw TypeError(
              "set element must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
              "container, got: " +
                std::string(GetSlotTypeStr(CurrentStack().Back())),
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          obj->setData->members.Insert(CurrentStack().Back());
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          CurrentStack().EmplaceBack(Slot::MakeObject(obj));
          return;
        }
        if (argsSize >= 1 && methodStr == CachedMethodName(3)) {
          bool found = obj->setData->members.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
          for (size_t i = 0; i < argsSize + 1; ++i) {
            CurrentStack().PopBack();
          }
          Slot result;
          result = Slot::Bool(found);
          result = Slot::Bool(found);
          CurrentStack().EmplaceBack(std::move(result));
          return;
        }
      }
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleSetMethod(obj, methodName, argsView);
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    // WaitGroup method dispatch (no pointer-cmp fast paths currently)
    if (obj->waitData != nullptr) {
      const std::string &methodName = methodStr ? methodStr : "";
      const Slot *argsBase = argsSize > 0 ? (CurrentStack().Data() + CurrentStack().Size() - argsSize) : nullptr;
      SlotArgsView argsView(argsBase, argsSize);
      Slot result = HandleWaitGroupMethod(obj, methodName, argsView);
      // CoroBlock was called (wg.wait() with a pending counter): rewind PC so
      // the instruction re-dispatches on resume, and leave [obj, args...]
      // untouched so the resume sees the correct layout (also keeps the fused
      // LoadLocalCallMethodImm erase of its inserted obj copy correct).
      // parkTeardown keeps this true if a concurrent CoroUnblock already
      // flipped the state to READY (see the CallNative yield check).
      if (E().currentCoro_ != nullptr &&
          (E().currentCoro_->state == CORO_WAITING || E().currentCoro_->parkTeardown.load(std::memory_order_seq_cst))) {
        E().ip_ = E().frame_->instsBase + E().frame_->pc - 1;
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        E().coroYieldRequested_ = true;
        return;
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
  }

callmethodimm_fallback:
  // Inline cache check for class method dispatch: avoid hash lookups on repeated calls.
  // Cache key = (classCodeIndex << 32) | methodNameIdx, value = methodCodeIndex.
  size_t objClassCodeIndex = 0;
  bool objIsClassInstance = false;
  if (objSlot.Type() == SlotObject) {
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    // Module function fast path: object is a module (CodeModule type), no GC data.
    // Cache interned method name ID to avoid repeated InternName calls.
    if (obj->classCodeIndex != 0 && obj->classCodeIndex < codes_.size() &&
        codes_[obj->classCodeIndex].type == CodeModule && obj->listData == nullptr && obj->dictData == nullptr &&
        obj->setData == nullptr) {
      auto &callerCode = codes_[E().frame_->code];
      // constNameInternIds is lazily resized and filled per-Code; parallel
      // workers share the Code, so the resize and read-modify-write must
      // not interleave.
      uint32_t methodId = UINT32_MAX;
      {
        ContainerGuard containerGuard(*this);
        if (callerCode.constNameInternIds.size() < callerCode.constants.size()) {
          callerCode.constNameInternIds.resize(callerCode.constants.size(), UINT32_MAX);
        }
        if (methodNameIdx < callerCode.constNameInternIds.size()) {
          methodId = callerCode.constNameInternIds[methodNameIdx];
          if (methodId == UINT32_MAX) {
            methodId = InternName(methodStr ? methodStr : "");
            callerCode.constNameInternIds[methodNameIdx] = methodId;
          }
        }
      }
      auto *foundAttr = obj->attrs.Find(methodId);
      if (foundAttr != nullptr && foundAttr->Type() == SlotFunction) {
        const Slot callable = *foundAttr;
        Slot argSlotsBuf[8];
        Slot *argSlots = argSlotsBuf;
        if (argsSize > 8) {
          argSlots = new Slot[argsSize];
        }
        {
          auto &cs = CurrentStack();
          for (size_t i = 0; i < argsSize; ++i) {
            argSlots[i] = std::move(*(cs.rbegin() + argsSize - 1 - i));
          }
          for (size_t i = 0; i < argsSize + 1; ++i) {
            cs.PopBack();
          }
        }
        E().frame_ = PushFrame(callable.GetCallable()->codeIndex);
        E().frame_->moduleObject = static_cast<Object *>(callable.GetCallable()->module);
        E().frame_->upvalues = callable.GetCallable()->upvalues;
        for (size_t i = 0; i < argsSize; ++i) {
          E().frame_->vars[i] = std::move(argSlots[i]);
        }
        size_t callableCodeIdx = callable.GetCallable()->codeIndex;
        const auto &callableCode = codes_[callableCodeIdx];
        size_t callableParamsSize = callableCode.argNames.size();
        for (size_t i = argsSize; i < callableParamsSize; ++i) {
          const auto &defaultVal = callableCode.argDefaults[i];
          if (!HasArgDefault(defaultVal)) {
            throw TypeError(
              "missing required argument '" + callableCode.argNames[i] + "' for " + callableCode.name + "'.",
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          E().frame_->vars[i] = ConvertConstType(defaultVal);
        }
        if (argsSize > 8) {
          delete[] argSlots;
        }
        E().AnchorIP();
        return;
      }
    }
    if (obj->classCodeIndex != 0 && obj->listData == nullptr && obj->dictData == nullptr && obj->setData == nullptr) {
      objClassCodeIndex = obj->classCodeIndex;
      objIsClassInstance = true;
      uint64_t cacheKey = (static_cast<uint64_t>(objClassCodeIndex) << 32) | static_cast<uint64_t>(methodNameIdx);
      // methodCallCache is shared per-Code across parallel workers; copy the
      // resolved code index out under the guard, another worker may rehash.
      size_t cachedMethodCodeIndex = SIZE_MAX;
      {
        ContainerGuard containerGuard(*this);
        auto *cacheVal = codes_[E().frame_->code].methodCallCache.Find(cacheKey);
        if (cacheVal != nullptr) {
          cachedMethodCodeIndex = *cacheVal;
        }
      }
      if (cachedMethodCodeIndex != SIZE_MAX) {
        size_t methodCodeIndex = cachedMethodCodeIndex;
        const auto &methodCode = codes_[methodCodeIndex];
        // Free-var methods need the interned method id to resolve the
        // per-instance closure - resolve it BEFORE PushFrame (methodNameIdx
        // and constNameInternIds belong to the CALLER's code, and
        // E().frame_->code changes once the callee frame is pushed). Gated on
        // freeVarNames so the plain-method hot path pays only an empty-vector
        // test; the resolved id is cached in constNameInternIds like the
        // module-namespace branch does.
        uint32_t cachedMethodId = UINT32_MAX;
        if (!methodCode.freeVarNames.empty()) {
          ContainerGuard containerGuard(*this);
          auto &callerCodeForId = codes_[E().frame_->code];
          if (callerCodeForId.constNameInternIds.size() < callerCodeForId.constants.size()) {
            callerCodeForId.constNameInternIds.resize(callerCodeForId.constants.size(), UINT32_MAX);
          }
          if (methodNameIdx < callerCodeForId.constNameInternIds.size()) {
            cachedMethodId = callerCodeForId.constNameInternIds[methodNameIdx];
            if (cachedMethodId == UINT32_MAX) {
              cachedMethodId = InternName(methodStr != nullptr ? methodStr : "");
              callerCodeForId.constNameInternIds[methodNameIdx] = cachedMethodId;
            }
          } else {
            cachedMethodId = InternName(methodStr != nullptr ? methodStr : "");
          }
        }
        // Move args from caller stack before PushFrame (which may resize E().frameStack_)
        Slot thisSlot = std::move(objSlot);
        Slot argSlotsBuf[8];
        Slot *argSlots = argSlotsBuf;
        if (argsSize > 8) {
          argSlots = new Slot[argsSize];
        }
        {
          auto &cs = CurrentStack();
          for (size_t i = 0; i < argsSize; ++i) {
            argSlots[i] = std::move(*(cs.rbegin() + argsSize - 1 - i));
          }
          for (size_t i = 0; i < argsSize + 1; ++i) {
            cs.PopBack();
          }
        }
        E().frame_ = PushFrame(methodCodeIndex);
        E().frame_->type = CodeFunction;
        // Bind the method's captured upvalues from the per-instance closure
        // (inline-cache path of the InstCallMethod binding below).
        if (!methodCode.freeVarNames.empty()) {
          CallableExt *methodClosure =
            FindMethodClosureWithUpvalues(static_cast<Object *>(thisSlot.GetPtr()), cachedMethodId);
          if (methodClosure == nullptr) {
            throw RuntimeError(
              "method '" + std::string(methodStr != nullptr ? methodStr : "") +
                "' captures free variables but no instance "
                "closure is available (the instance must be created while the captured variable is still in scope)",
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          methodClosure->retain();
          E().frame_->upvalues = methodClosure->upvalues;
          E().frame_->retainedCallable = Slot::Function(methodClosure);
        }
        {
          // Use the defining module of the class that OWNS the method: for
          // cross-module inherited methods (resolved through LinkClassMethods)
          // this is the parent's class, whose imports the body was compiled
          // against. For own and same-module-inherited methods it equals the
          // receiver's class, so this is behavior-preserving there.
          size_t ownerIdx = objClassCodeIndex;
          size_t methodOwner = methodCode.parentClassCodeIndex;
          if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass) {
            ownerIdx = methodOwner;
          }
          if (ownerIdx < codes_.size() && codes_[ownerIdx].definingModulePtr_ != 0) {
            E().frame_->moduleObject = reinterpret_cast<Object *>(codes_[ownerIdx].definingModulePtr_);
          }
        }
        E().frame_->vars[0] = std::move(thisSlot);
        for (size_t i = 0; i < argsSize; ++i) {
          E().frame_->vars[i + 1] = std::move(argSlots[i]);
        }
        if (argsSize > 8) {
          delete[] argSlots;
        }
        size_t paramsSize = methodCode.argNames.size();
        for (size_t i = argsSize + 1; i < paramsSize; ++i) {
          const auto &defaultVal = methodCode.argDefaults[i];
          if (!HasArgDefault(defaultVal)) {
            throw TypeError("missing required argument for method", GetCurrentFileName(), GetCurrentLineno(),
                            GetCurrentColStart(), GetCurrentColLen());
          }
          E().frame_->vars[i] = ConvertConstType(defaultVal);
        }
        E().AnchorIP();
        return;
      }
    }
  }
  // Fallback: insert method name from const pool and delegate to InstCallMethod.
  // This handles class method dispatch, native calls, inheritance, etc.
  {
    Slot methodNameSlot = ConvertConstType(codes_[E().frame_->code].constants[methodNameIdx]);
    CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), std::move(methodNameSlot));
    size_t callerCodeIndex = E().frame_->code;
    InstCallMethod(static_cast<ssize_t>(argsSize));
    // After InstCallMethod returns, E().frame_ points to the called method.
    // Update inline cache if it resolved a class method.
    if (objIsClassInstance && !E().coroYieldRequested_) {
      uint64_t cacheKey = (static_cast<uint64_t>(objClassCodeIndex) << 32) | static_cast<uint64_t>(methodNameIdx);
      const auto &methodTableFlat = codes_[objClassCodeIndex].methodTableFlat;
      const char *mName = codes_[callerCodeIndex].constants[methodNameIdx].value.str;
      if (mName != nullptr) {
        uint32_t mId = InternName(mName);
        auto *mVal = methodTableFlat.Find(mId);
        if (mVal != nullptr) {
          ContainerGuard containerGuard(*this);
          codes_[callerCodeIndex].methodCallCache.Insert(cacheKey, *mVal);
        }
      }
    }
    // If the native function yielded (coroutine block via CoroBlock), InstCallMethod rewound E().ip_
    // to re-dispatch the same CallMethodImm on resume. The method name we inserted above is now
    // dangling on the stack - remove it so the resume dispatch sees the correct [obj, args...] layout.
    if (E().coroYieldRequested_) {
      CurrentStack().Erase(CurrentStack().begin() + (CurrentStack().Size() - argsSize - 1));
    }
  }
}

// LoadLocalCallMethodImm: fused LoadLocal + CallMethodImm.
// Reads `this` directly from LocalVars, no stack push/pop for the object.
// offset = (argCount << 40) | (localOffset << 24) | constIdx
// Stack: [args...] (object is read from LocalVars[localOffset])
void VM::InstLoadLocalCallMethodImm(ssize_t offset) {
  size_t argsSize = static_cast<size_t>(offset) >> 40;
  size_t localOffset = static_cast<size_t>(offset >> 24) & 0xFFFF;
  size_t methodNameIdx = static_cast<size_t>(offset) & 0xFFFFFF;

  if (localOffset >= LocalVars().size()) {
    throw IndexError("LoadLocalCallMethodImm local index out of bounds", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }
  if (CurrentStack().Size() < argsSize) {
    throw RuntimeError("not enough slots for LoadLocalCallMethodImm", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  Slot &objSlot = LocalVars()[localOffset];

  // Local hooked to InstCallMethodImm. The fused instruction inserts a copy of
  // objSlot onto the operand stack before delegating; if the call yields, that
  // copy must be removed because the resume re-dispatches this whole instruction
  // and re-inserts a fresh object copy (InstCallMethodImm only removes the method
  // name it inserted). Leaking the object duplicate corrupts the operand stack
  // layout of subsequent instructions.
  auto callMethodImmFused = [&]() {
    InstCallMethodImm(static_cast<ssize_t>((argsSize << 24) | methodNameIdx));
    if (E().coroYieldRequested_) {
      CurrentStack().Erase(CurrentStack().begin() + (CurrentStack().Size() - argsSize - 1));
    }
  };

  // String method dispatch
  if (objSlot.Type() == SlotString) {
    // Insert obj before args on stack (CallMethodImm expects [obj, args...])
    // Copy objSlot to stack (don't move - objSlot is a reference to LocalVars)
    CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
    callMethodImmFused();
    return;
  }

  if (objSlot.Type() == SlotObject) {
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    // Caller's constant-pool method name, captured before any PushFrame (the
    // fused upvalue-binding path below needs it after the callee frame is up).
    const char *fusedMethodStr = codes_[E().frame_->code].constants[methodNameIdx].value.str;

    // Built-in container method dispatch (same fast paths as InstCallMethodImm)
    if (obj->listData != nullptr) {
      ContainerGuard containerGuard(*this);
      const char *methodStr = codes_[E().frame_->code].constants[methodNameIdx].value.str;
      // Fused append: args already on stack; objSlot stays in LocalVars.
      // Push the arr result back onto the stack (caller consumes it).
      if (methodStr != nullptr && argsSize >= 1 && methodStr == CachedMethodName(0)) {
        Slot &arg = CurrentStack().Back();
        if (obj->listData->intMode) {
          if (arg.IsInt()) {
            obj->listData->intElements.push_back(arg.GetInt());
          } else {
            obj->listData->FlushIntElements();
            obj->listData->elements.push_back(arg);
          }
        } else {
          obj->listData->elements.push_back(arg);
        }
        CurrentStack().PopBack();  // pop arg
        CurrentStack().EmplaceBack(Slot(objSlot));
        return;
      }
      // Fused pop: result replaces obj on the stack, no obj copy needed.
      if (methodStr != nullptr && argsSize == 0 && methodStr == CachedMethodName(1)) {
        auto *arr = obj->listData;
        if (arr->intMode) {
          if (arr->intElements.empty()) {
            throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                             GetCurrentColLen());
          }
          int64_t val = arr->intElements.back();
          arr->intElements.pop_back();
          CurrentStack().EmplaceBack(Slot::Int(val));
          return;
        }
        if (arr->elements.empty()) {
          throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
        }
        Slot result = std::move(arr->elements.back());
        arr->elements.pop_back();
        CurrentStack().EmplaceBack(std::move(result));
        return;
      }
      if (obj->dictData != nullptr || obj->setData != nullptr || obj->waitData != nullptr) {
        CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
        callMethodImmFused();
        return;
      }
      // Fall through to class-method dispatch below for non-append/pop list methods.
      CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
      callMethodImmFused();
      return;
    }
    if (obj->dictData != nullptr || obj->setData != nullptr || obj->waitData != nullptr) {
      CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
      callMethodImmFused();
      return;
    }

    // Inline cache for class method dispatch
    if (obj->classCodeIndex != 0) {
      size_t objClassCodeIndex = obj->classCodeIndex;
      uint64_t cacheKey = (static_cast<uint64_t>(objClassCodeIndex) << 32) | static_cast<uint64_t>(methodNameIdx);
      // methodCallCache is shared per-Code across parallel workers; copy the
      // resolved code index out under the guard, another worker may rehash.
      size_t cachedMethodCodeIndex = SIZE_MAX;
      {
        ContainerGuard containerGuard(*this);
        auto *cacheVal = codes_[E().frame_->code].methodCallCache.Find(cacheKey);
        if (cacheVal != nullptr) {
          cachedMethodCodeIndex = *cacheVal;
        }
      }
      if (cachedMethodCodeIndex != SIZE_MAX) {
        // Cache hit: set up frame directly from LocalVars, no stack push/pop
        size_t methodCodeIndex = cachedMethodCodeIndex;
        const auto &methodCode = codes_[methodCodeIndex];
        // Free-var methods need the interned method id to resolve the
        // per-instance closure - resolve it BEFORE PushFrame (methodNameIdx
        // and constNameInternIds belong to the CALLER's code). Gated on
        // freeVarNames so the plain-method hot path pays only an
        // empty-vector test; the resolved id is cached in constNameInternIds.
        uint32_t cachedMethodId = UINT32_MAX;
        if (!methodCode.freeVarNames.empty()) {
          ContainerGuard containerGuard(*this);
          auto &callerCodeForId = codes_[E().frame_->code];
          if (callerCodeForId.constNameInternIds.size() < callerCodeForId.constants.size()) {
            callerCodeForId.constNameInternIds.resize(callerCodeForId.constants.size(), UINT32_MAX);
          }
          if (methodNameIdx < callerCodeForId.constNameInternIds.size()) {
            cachedMethodId = callerCodeForId.constNameInternIds[methodNameIdx];
            if (cachedMethodId == UINT32_MAX) {
              cachedMethodId = InternName(fusedMethodStr != nullptr ? fusedMethodStr : "");
              callerCodeForId.constNameInternIds[methodNameIdx] = cachedMethodId;
            }
          } else {
            cachedMethodId = InternName(fusedMethodStr != nullptr ? fusedMethodStr : "");
          }
        }

        // Move args from caller stack to buffer before PushFrame
        Slot argSlotsBuf[8];
        Slot *argSlots = argSlotsBuf;
        if (argsSize > 8) {
          argSlots = new Slot[argsSize];
        }
        {
          auto &cs = CurrentStack();
          for (size_t i = 0; i < argsSize; ++i) {
            argSlots[i] = std::move(*(cs.rbegin() + argsSize - 1 - i));
          }
          cs.Resize(cs.Size() - argsSize);  // Truncate args (already moved)
        }

        E().frame_ = PushFrame(methodCodeIndex);
        E().frame_->type = CodeFunction;
        // Bind the method's captured upvalues from the per-instance closure
        // (inline-cache path of the InstCallMethod binding).
        if (!methodCode.freeVarNames.empty()) {
          CallableExt *methodClosure = FindMethodClosureWithUpvalues(obj, cachedMethodId);
          if (methodClosure == nullptr) {
            throw RuntimeError(
              "method '" + std::string(fusedMethodStr != nullptr ? fusedMethodStr : "") +
                "' captures free variables but no "
                "instance closure is available (the instance must be created while the captured variable is still in "
                "scope)",
              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
          methodClosure->retain();
          E().frame_->upvalues = methodClosure->upvalues;
          E().frame_->retainedCallable = Slot::Function(methodClosure);
        }
        {
          // Use the defining module of the class that OWNS the method: for
          // cross-module inherited methods this is the parent's class, whose
          // global table the body was compiled against. For own and
          // same-module-inherited methods it equals the receiver's class.
          size_t ownerIdx = objClassCodeIndex;
          size_t methodOwner = methodCode.parentClassCodeIndex;
          if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass) {
            ownerIdx = methodOwner;
          }
          if (ownerIdx < codes_.size() && codes_[ownerIdx].definingModulePtr_ != 0) {
            E().frame_->moduleObject = reinterpret_cast<Object *>(codes_[ownerIdx].definingModulePtr_);
          }
        }
        E().frame_->vars[0] = objSlot;  // Copy from LocalVars (holds a reference)
        for (size_t i = 0; i < argsSize; ++i) {
          E().frame_->vars[i + 1] = std::move(argSlots[i]);
        }
        if (argsSize > 8) {
          delete[] argSlots;
        }
        size_t paramsSize = methodCode.argNames.size();
        for (size_t i = argsSize + 1; i < paramsSize; ++i) {
          const auto &defaultVal = methodCode.argDefaults[i];
          if (!HasArgDefault(defaultVal)) {
            throw TypeError("missing required argument for method", GetCurrentFileName(), GetCurrentLineno(),
                            GetCurrentColStart(), GetCurrentColLen());
          }
          E().frame_->vars[i] = ConvertConstType(defaultVal);
        }
        E().AnchorIP();
        return;
      }
    }
  }

  // Fallback: insert obj before args on stack and delegate to InstCallMethodImm
  // Must copy (not move) - objSlot is a reference to LocalVars; moving would leave it invalid
  CurrentStack().Insert(CurrentStack().end() - static_cast<ssize_t>(argsSize), Slot(objSlot));
  callMethodImmFused();
}

// LoadLocalAttrImm: fused LoadLocal + LoadAttrImm.
// Reads object from LocalVars[localOffset], loads flat attr by flatIndex.
// offset = (localOffset << 24) | flatAttrIndex
void VM::InstLoadLocalAttrImm(ssize_t offset) {
  size_t localOffset = static_cast<size_t>(offset) >> 24;
  size_t flatIndex = static_cast<size_t>(offset) & 0xFFFFFF;

  if (localOffset >= LocalVars().size()) {
    throw IndexError("LoadLocalAttrImm local index out of bounds", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }

  Slot &objSlot = LocalVars()[localOffset];

  if (objSlot.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[localOffset] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.Type() == SlotObject) {
    size_t baseIdx = flatIndex;
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    baseIdx = RemapAttrFlatIdx(baseIdx, obj, E().frame_->code);
    if (baseIdx < obj->flatAttrs.size()) {
      CurrentStack().EmplaceBack(obj->flatAttrs[baseIdx]);
      return;
    }
  }

  // Fallback: push obj to stack and delegate to LoadAttrImm
  CurrentStack().EmplaceBack(Slot(objSlot));
  InstLoadAttrImm(static_cast<ssize_t>(flatIndex));
}

// LoadLocalStoreAttrImm: fused LoadLocal + [value loads] + StoreAttrImm.
// Reads object from LocalVars[localOffset], reads value from stack top,
// stores value[flatIndex] = value. Stores directly to LocalVars object.
// offset = (localOffset << 24) | flatAttrIndex
void VM::InstLoadLocalStoreAttrImm(ssize_t offset) {
  size_t localOffset = static_cast<size_t>(offset) >> 24;
  size_t flatIndex = static_cast<size_t>(offset) & 0xFFFFFF;

  if (localOffset >= LocalVars().size()) {
    throw IndexError("LoadLocalStoreAttrImm local index out of bounds", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for LoadLocalStoreAttrImm", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  Slot &objSlot = LocalVars()[localOffset];
  Slot valueSlot = std::move(CurrentStack().Back());
  CurrentStack().PopBack();

  if (objSlot.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[localOffset] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.Type() == SlotObject) {
    size_t baseIdx = flatIndex;
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    baseIdx = RemapAttrFlatIdx(baseIdx, obj, E().frame_->code);
    if (baseIdx < obj->flatAttrs.size()) {
      obj->flatAttrs[baseIdx] = std::move(valueSlot);
    }
    return;
  }

  // Fallback: push obj and value to stack, delegate to StoreAttrImm
  CurrentStack().EmplaceBack(Slot(objSlot));
  CurrentStack().EmplaceBack(std::move(valueSlot));
  InstStoreAttrImm(static_cast<ssize_t>(flatIndex));
}

// LoadAttrReturn: fused LoadAttrImm + ReturnVal.
// Loads flat attr from top-of-stack object and returns it directly.
// offset = flatAttrIndex.
// Eliminates one dispatch cycle for getter methods.
void VM::InstLoadAttrReturn(ssize_t offset) {
  Slot objSlot = std::move(CurrentStack().Back());
  CurrentStack().PopBack();

  size_t flatIdx = static_cast<size_t>(offset);
  if (objSlot.Type() == SlotObject) {
    size_t baseIdx = flatIdx;
    Object *obj = static_cast<Object *>(objSlot.GetPtr());
    baseIdx = RemapAttrFlatIdx(baseIdx, obj, E().frame_->code);
    if (baseIdx < obj->flatAttrs.size()) {
      CurrentStack().EmplaceBack(obj->flatAttrs[baseIdx]);
      InstReturnVal(0);
      return;
    }
  }

  // Fallback: push obj and delegate to LoadAttrImm + ReturnVal
  CurrentStack().EmplaceBack(std::move(objSlot));
  InstLoadAttrImm(offset);
  InstReturnVal(0);
}

// Call method with keyword args. offset = (posCount << 20) | kwPairCount
// Stack layout: [obj, methodName, posArg0..posArgN-1, kwNameStr0, kwVal0, ...]
void VM::InstCallMethodKw(ssize_t offset) {
  auto posCount = static_cast<size_t>(offset >> 20);
  auto kwPairCount = static_cast<size_t>(offset & 0xFFFFF);
  auto &stack = CurrentStack();
  auto totalSlotsOnStack = posCount + kwPairCount * 2 + 2;  // obj + methodName + pos args + kw pairs
  if (stack.Size() < totalSlotsOnStack) {
    throw RuntimeError("invalid keyword method call. stack size: " + std::to_string(stack.Size()), GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Pop keyword pairs from stack
  std::vector<std::pair<std::string, Slot>> kwPairs(kwPairCount);
  for (size_t i = kwPairCount; i > 0; --i) {
    kwPairs[i - 1].second = stack.Back();
    stack.PopBack();  // kwValue
    const Slot &kwNameSlot = stack.Back();
    kwPairs[i - 1].first = kwNameSlot.GetString()->c_str();
    stack.PopBack();  // kwNameStr
  }

  // Pop positional args from stack
  std::vector<Slot> posArgs(posCount);
  for (size_t i = posCount; i > 0; --i) {
    posArgs[i - 1] = stack.Back();
    stack.PopBack();
  }

  // Pop method name and object
  Slot methodNameSlot = stack.Back();
  stack.PopBack();
  Slot objSlot = stack.Back();
  stack.PopBack();

  // Resolve the method and reorder keyword args
  // This follows a similar pattern to InstCallMethod but with keyword arg resolution
  const std::string methodName = methodNameSlot.GetString()->c_str();

  // For string/list/dict/set built-in methods, keyword args are not supported
  if (objSlot.Type() == SlotString) {
    throw AttributeError("string method '" + methodName + "' does not support keyword arguments", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (objSlot.Type() != SlotObject) {
    throw TypeError("keyword method calls require an object, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  Object *obj = static_cast<Object *>(objSlot.GetPtr());
  CHECK_IF_FAIL(obj != nullptr);

  // Check for built-in container methods
  if (obj->listData != nullptr || obj->dictData != nullptr || obj->setData != nullptr || obj->waitData != nullptr) {
    // Push everything back and delegate to InstCallMethod (keyword args on built-in methods = positional)
    // But built-in methods don't have named params, so reject keyword args
    throw TypeError("built-in method '" + methodName + "' does not support keyword arguments", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Module namespace receiver resolving to a class attribute: instantiate the
  // class with keyword-arg binding, mirroring InstCallMethod's module + class
  // branch for positional calls. Rebuild the stack in DoCallKw layout and
  // delegate, so named / mixed initializers work through module prefixes
  // regardless of which compiler path emitted the method call.
  if (obj->classCodeIndex != 0 && obj->classCodeIndex < codes_.size() &&
      codes_[obj->classCodeIndex].type == CodeModule) {
    uint32_t classAttrId = InternName(methodName);
    auto *foundClass = obj->attrs.Find(classAttrId);
    if (foundClass != nullptr && foundClass->Type() == SlotClass) {
      stack.EmplaceBack(*foundClass);
      for (auto &arg : posArgs) {
        stack.EmplaceBack(std::move(arg));
      }
      for (auto &kw : kwPairs) {
        stack.EmplaceBack(Slot::InternedString(InternString(kw.first.c_str())));
        stack.EmplaceBack(std::move(kw.second));
      }
      InstDoCallKw(static_cast<ssize_t>((posCount << 20) | kwPairCount));
      return;
    }
  }

  // Declared class methods win over attribute-held callables (mirrors the
  // position path's method-table-first dispatch): reorder keyword args
  // against the method's parameter names and delegate to InstCallMethod.
  uint32_t methodId = InternName(methodName);
  if (obj->classCodeIndex < codes_.size() && codes_[obj->classCodeIndex].type == CodeClass) {
    const auto &classCode = codes_[obj->classCodeIndex];
    auto *methodVal = classCode.methodTableFlat.Find(methodId);
    if (methodVal != nullptr) {
      size_t methodCodeIndex = *methodVal;
      const auto &methodCode = codes_[methodCodeIndex];
      const auto &methodArgNames = methodCode.argNames;

      // Count user-visible params (skip 'this' at argNames[0])
      size_t thisSlotOffset = 0;
      if (!methodArgNames.empty() && methodArgNames[0] == "this") {
        thisSlotOffset = 1;
      }
      size_t userParamCount = methodArgNames.size() - thisSlotOffset;

      if (posCount > userParamCount) {
        throw TypeError("too many positional arguments (" + std::to_string(posCount) + ") for method '" + methodName +
                          "' (max: " + std::to_string(userParamCount) + ")",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }

      // Build reordered args by parameter order
      std::vector<Slot> reorderedArgs(userParamCount);
      std::unordered_map<std::string, std::string> filledNames;
      // Fill positional args
      for (size_t i = 0; i < posCount; ++i) {
        reorderedArgs[i] = std::move(posArgs[i]);
        filledNames[methodArgNames[i + thisSlotOffset]] = "positional";
      }
      // Fill keyword args by name
      for (auto &kw : kwPairs) {
        ssize_t paramIdx = -1;
        for (size_t pi = 0; pi < userParamCount; ++pi) {
          if (methodArgNames[pi + thisSlotOffset] == kw.first) {
            paramIdx = static_cast<ssize_t>(pi);
            break;
          }
        }
        if (paramIdx == -1) {
          throw TypeError("method '" + methodName + "' has no parameter named '" + kw.first + "'", GetCurrentFileName(),
                          GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        if (filledNames.count(kw.first)) {
          throw TypeError("parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
        reorderedArgs[paramIdx] = std::move(kw.second);
        filledNames[kw.first] = "keyword";
      }
      // Fill defaults for unfilled slots
      for (size_t i = 0; i < userParamCount; ++i) {
        if (!filledNames.count(methodArgNames[i + thisSlotOffset])) {
          size_t argIdx = i + thisSlotOffset;
          if (argIdx < methodCode.argDefaults.size()) {
            const auto &def = methodCode.argDefaults[argIdx];
            if (HasArgDefault(def)) {
              reorderedArgs[i] = ConvertConstType(def);
              continue;
            }
          }
          throw TypeError(
            "missing required argument '" + methodArgNames[i + thisSlotOffset] + "' for method '" + methodName + "'",
            GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
        }
      }

      // Push obj, methodName, reordered args, then delegate to InstCallMethod
      stack.EmplaceBack(objSlot);
      stack.EmplaceBack(methodNameSlot);
      for (auto &arg : reorderedArgs) {
        stack.EmplaceBack(std::move(arg));
      }
      InstCallMethod(static_cast<ssize_t>(userParamCount));
      return;
    }
  }

  // Fallback for non-class objects and method-miss receivers (module
  // functions, attribute-held callables, etc.): look up the name in the
  // object's attributes, de-kwargs against the callable's parameter names.
  auto *foundAttr = FindAttrForCall(obj, methodId);
  if (foundAttr != nullptr && foundAttr->Type() == SlotNativeFunc) {
    // Native function attribute (e.g. module.func(...)). Reorders kw args
    // against the registered parameter names and invokes the native.
    auto *nativeFuncExt = foundAttr->GetNativeFunc();
    bool yielded = false;
    // Set receiver so native methods can access their object state (__ctx
    // etc.). heapFrame/resumeContext are set by CallNative (via CallNativeKw)
    // - do NOT touch coroResumingNative here or resume would be lost.
    auto *apiStructKw = static_cast<LangModuleApi *>(nativeFuncExt->api);
    apiStructKw->namespaceObj = obj;
    Slot vmResult = CallNativeKw(nativeFuncExt, posArgs, kwPairs, posCount, &yielded);
    if (yielded) {
      // CallNative rewound PC; restore the original stack layout for
      // re-dispatch: [obj, methodName, posArgs..., kwName0, kwVal0, ...].
      stack.EmplaceBack(objSlot);
      stack.EmplaceBack(Slot::InternedString(InternString(methodName.c_str())));
      for (auto &arg : posArgs) {
        stack.EmplaceBack(std::move(arg));
      }
      for (auto &kw : kwPairs) {
        stack.EmplaceBack(Slot::InternedString(InternString(kw.first.c_str())));
        stack.EmplaceBack(std::move(kw.second));
      }
      return;
    }
    CurrentStack().EmplaceBack(std::move(vmResult));
    return;
  }
  if (foundAttr != nullptr && (foundAttr->Type() == SlotFunction || foundAttr->Type() == SlotGraph)) {
    const Slot &callable = *foundAttr;
    size_t funcCodeIndex = callable.GetCallable()->codeIndex;
    CHECK_IF_FAIL(funcCodeIndex < codes_.size());
    const auto &funcCode = codes_[funcCodeIndex];
    const auto &funcArgNames = funcCode.argNames;

    // Handle 'this' slot for class methods found via attrs
    size_t thisSlotOffset = 0;
    if (!funcArgNames.empty() && funcArgNames[0] == "this") {
      thisSlotOffset = 1;
    }
    size_t userParamCount = funcArgNames.size() - thisSlotOffset;

    if (posCount > userParamCount) {
      throw TypeError("too many positional arguments (" + std::to_string(posCount) + ") for function '" + methodName +
                        "' (max: " + std::to_string(userParamCount) + ")",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }

    std::vector<Slot> reorderedArgs(userParamCount);
    std::unordered_map<std::string, std::string> filledNames;
    for (size_t i = 0; i < posCount; ++i) {
      reorderedArgs[i] = std::move(posArgs[i]);
      filledNames[funcArgNames[i + thisSlotOffset]] = "positional";
    }
    for (auto &kw : kwPairs) {
      if (kw.first.empty()) {
        throw TypeError("invalid keyword argument name (empty string)", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      ssize_t paramIdx = -1;
      for (size_t pi = 0; pi < userParamCount; ++pi) {
        if (funcArgNames[pi + thisSlotOffset] == kw.first) {
          paramIdx = static_cast<ssize_t>(pi);
          break;
        }
      }
      if (paramIdx == -1) {
        throw TypeError("function '" + methodName + "' has no parameter named '" + kw.first + "'", GetCurrentFileName(),
                        GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      if (filledNames.count(kw.first)) {
        throw TypeError("parameter '" + kw.first + "' already provided as " + filledNames[kw.first] + " argument",
                        GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      reorderedArgs[paramIdx] = std::move(kw.second);
      filledNames[kw.first] = "keyword";
    }
    for (size_t i = 0; i < userParamCount; ++i) {
      if (!filledNames.count(funcArgNames[i + thisSlotOffset])) {
        size_t argIdx = i + thisSlotOffset;
        if (argIdx < funcCode.argDefaults.size()) {
          const auto &def = funcCode.argDefaults[argIdx];
          if (HasArgDefault(def)) {
            reorderedArgs[i] = ConvertConstType(def);
            continue;
          }
        }
        throw TypeError(
          "missing required argument '" + funcArgNames[i + thisSlotOffset] + "' for function '" + methodName + "'",
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }

    // Push the receiver then reordered user args, so CallCode maps
    // vars[0]=this, vars[1..]=user params matching argNames order. Module
    // namespace functions take no receiver: pushing objSlot anyway would
    // leave it unconsumed on the operand stack (CallCode pops exactly
    // funcArgNames.size() slots) and misalign every subsequent instruction.
    if (thisSlotOffset > 0) {
      stack.EmplaceBack(objSlot);
    }
    for (auto &arg : reorderedArgs) {
      stack.EmplaceBack(std::move(arg));
    }
    auto *moduleObject = static_cast<Object *>(callable.GetCallable()->module);
    auto *upvalues = callable.GetCallable()->upvalues;
    CallCode(funcCodeIndex, funcArgNames.size(), moduleObject, upvalues);
    return;
  }

  // Neither a declared method nor an attribute-held callable: report the
  // miss with the most specific message the receiver shape allows.
  if (obj->classCodeIndex >= codes_.size() || codes_[obj->classCodeIndex].type != CodeClass) {
    throw AttributeError("object has no class for method call '" + methodName + "'", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  throw AttributeError("class '" + codes_[obj->classCodeIndex].name + "' has no method named '" + methodName + "'",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
}

// Call known built-in method. Stack: [object, arg1, ..., argN]
// Offset packs: (methodId << 24) | argCount. No method name string on stack.
void VM::InstCallBuiltinMethod(ssize_t offset) {
  LOG_D << "offset: " << offset;
  int methodId = static_cast<int>((static_cast<size_t>(offset) >> 24) & 0xFF);
  size_t argsSize = static_cast<size_t>(offset & 0xFFFFFF);

  if (CurrentStack().Size() < argsSize + 1) {
    throw RuntimeError("not enough slots for CallBuiltinMethod. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // Every builtin dispatched here is a pure container/value op (no parks), so
  // one guard covers the whole dispatch.
  ContainerGuard containerGuard(*this);

  const auto &objSlot = *(CurrentStack().rbegin() + argsSize);

  switch (methodId) {
    case BUILTIN_APPEND: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError("list.append() requires a list and an argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->listData) {
        throw TypeError("list.append() called on non-list object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      {
        Slot &arg = CurrentStack().Back();
        if (obj->listData->intMode) {
          if (arg.IsInt()) {
            obj->listData->intElements.push_back(arg.GetInt());
          } else {
            obj->listData->FlushIntElements();
            obj->listData->elements.push_back(arg);
          }
        } else {
          obj->listData->elements.push_back(arg);
        }
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::MakeObject(obj));
      return;
    }
    case BUILTIN_POP: {
      if (!objSlot.IsObject()) {
        throw TypeError("list.pop() requires a list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                        GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->listData ||
          (obj->listData->intMode ? obj->listData->intElements.empty() : obj->listData->elements.empty())) {
        throw IndexError("list.pop() on empty list", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
      }
      Slot result;
      if (obj->listData->intMode) {
        result = Slot::Int(obj->listData->intElements.back());
        obj->listData->intElements.pop_back();
      } else {
        auto &elements = obj->listData->elements;
        result = std::move(elements.back());
        elements.pop_back();
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    case BUILTIN_CONTAINS: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError("contains() requires an object and a key argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      bool found = false;
      if (obj->dictData) {
        found = obj->dictData->entries.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
      } else if (obj->setData) {
        found = obj->setData->members.Contains(CurrentStack()[CurrentStack().Size() - argsSize]);
      } else {
        throw TypeError("contains() called on non-dict/non-set object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      Slot result;
      result = Slot::Bool(found);
      result = Slot::Bool(found);
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    case BUILTIN_GET: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError("dict.get() requires a dict and a key argument", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->dictData) {
        throw TypeError("dict.get() called on non-dict object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Slot *found = obj->dictData->entries.Find(CurrentStack()[CurrentStack().Size() - argsSize]);
      if (found == nullptr) {
        throw KeyError("dict.get() key not found: " + ToString(CurrentStack()[CurrentStack().Size() - argsSize]),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(*found);
      return;
    }
    case BUILTIN_PUT: {
      if (objSlot.Type() != SlotObject || argsSize < 2) {
        throw TypeError("dict.put() requires a dict, key, and value", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->dictData) {
        throw TypeError("dict.put() called on non-dict object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      // Stack: [..., obj, key, val] with val on top
      obj->dictData->entries.Insert(*(CurrentStack().rbegin() + 1), CurrentStack().Back());
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::MakeObject(obj));
      return;
    }
    case BUILTIN_ADD: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError("set.add() requires a set and an element", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (!obj->setData) {
        throw TypeError("set.add() called on non-set object", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      if (!IsLegalContainerKey(CurrentStack().Back())) {
        throw TypeError(
          "set element must be a hashable value type (int, float, bool, str, bytes) or a class instance, not a "
          "container, got: " +
            std::string(GetSlotTypeStr(CurrentStack().Back())),
          GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      obj->setData->members.Insert(CurrentStack().Back());
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::MakeObject(obj));
      return;
    }
    case BUILTIN_LEN: {
      if (objSlot.Type() != SlotObject || argsSize != 0) {
        throw TypeError(".len requires an object and no arguments", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      size_t len = 0;
      if (obj->listData) {
        len = obj->listData->Len();
      } else if (obj->dictData) {
        len = obj->dictData->entries.Size();
      } else if (obj->setData) {
        len = obj->setData->members.Size();
      } else {
        throw TypeError(".len() called on object without length", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      Slot result;
      result = Slot::Int(static_cast<ssize_t>(len));
      result = Slot::Int(static_cast<ssize_t>(len));
      CurrentStack().EmplaceBack(std::move(result));
      return;
    }
    case BUILTIN_REMOVE: {
      if (objSlot.Type() != SlotObject || argsSize < 1) {
        throw TypeError(".remove() requires an object and a key", GetCurrentFileName(), GetCurrentLineno(),
                        GetCurrentColStart(), GetCurrentColLen());
      }
      Object *obj = static_cast<Object *>(objSlot.GetPtr());
      if (obj->dictData) {
        if (!obj->dictData->entries.Erase(CurrentStack().Back())) {
          throw KeyError(".remove() key not found in dict", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
        }
      } else if (obj->setData) {
        if (!obj->setData->members.Erase(CurrentStack().Back())) {
          throw ValueError(".remove() element not found in set", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
        }
      } else {
        throw AttributeError(".remove() called on object without remove support", GetCurrentFileName(),
                             GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
      for (size_t i = 0; i < argsSize + 1; ++i) {
        CurrentStack().PopBack();
      }
      CurrentStack().EmplaceBack(Slot::MakeObject(obj));
      return;
    }
    default:
      throw RuntimeError("unknown builtin method ID: " + std::to_string(methodId), GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Call method with explicit target class (ParentClass.method())
// Stack: [object, methodName, args...]
// Offset: number of arguments (excluding implicit this)
void VM::InstCallMethodExplicit(ssize_t offset) {
  LOG_D << "offset: " << offset;
  size_t argsSize = static_cast<size_t>(offset);

  // Stack layout (from compiler): [obj, targetClassName, methodName, args...]
  // Total items on stack: argsSize + 3

  if (CurrentStack().Size() < argsSize + 3) {
    throw RuntimeError("not enough slots for CallMethodExplicit. stack size: " + std::to_string(CurrentStack().Size()),
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Read from stack top using rbegin (same pattern as InstCallMethod):
  // stack top = last arg, then more args, then methodName, targetClassName, obj
  auto &callerStack = CurrentStack();

  // methodName is at position (argsSize + 0) from top (just below args)
  Slot methodNameSlot = *(callerStack.rbegin() + argsSize);
  if (methodNameSlot.Type() != SlotString) {
    throw TypeError("expected string slot for methodName in CallMethodExplicit", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // targetClassName is at position (argsSize + 1) from top
  Slot targetClassNameSlot = *(callerStack.rbegin() + argsSize + 1);
  if (targetClassNameSlot.Type() != SlotString) {
    throw TypeError("expected string slot for targetClassName in CallMethodExplicit", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // obj is at position (argsSize + 2) from top
  Slot objSlot = *(callerStack.rbegin() + argsSize + 2);
  if (objSlot.Type() != SlotObject) {
    throw TypeError("expected object slot for CallMethodExplicit, got: " + std::string(GetSlotTypeStr(objSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (objSlot.GetPtr() == nullptr) {
    throw RuntimeError("null object in CallMethodExplicit", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }

  Object *obj = static_cast<Object *>(objSlot.GetPtr());
  const std::string &methodName = methodNameSlot.GetString()->c_str() ? methodNameSlot.GetString()->c_str() : "";
  const std::string &targetClassName =
    targetClassNameSlot.GetString()->c_str() ? targetClassNameSlot.GetString()->c_str() : "";

  // Find target class code index
  size_t targetClassIndex = FindClassCodeIndex(targetClassName);
  if (targetClassIndex == 0) {
    throw NameError("target class '" + targetClassName + "' not found", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }

  // Use pre-computed method table for direct lookup (no MRO needed for explicit call)
  size_t methodCodeIndex = 0;
  bool foundMethod = false;

  const auto &methodTableFlat = codes_[targetClassIndex].methodTableFlat;
  uint32_t methodId = InternName(methodName);
  auto *methodVal = methodTableFlat.Find(methodId);
  if (methodVal != nullptr) {
    methodCodeIndex = *methodVal;
    foundMethod = true;
  }

  if (!foundMethod) {
    throw AttributeError("class '" + targetClassName + "' has no method '" + methodName + "'", GetCurrentFileName(),
                         GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Create new frame for method call
  const auto &methodCode = codes_[methodCodeIndex];
  E().frame_ = PushFrame(methodCodeIndex);
  E().frame_->type = CodeFunction;
  // Bind the method's captured upvalues from the receiver's per-instance
  // closure (same contract as InstCallMethod). The closure lookup keys on the
  // receiver's own class layout; an inherited free-var method whose defining
  // scope is gone has no instance closure and fails loudly below instead of
  // faulting on a null upvalue array.
  if (!methodCode.freeVarNames.empty()) {
    CallableExt *methodClosure = FindMethodClosureWithUpvalues(obj, methodId);
    if (methodClosure == nullptr) {
      throw RuntimeError("method '" + methodName + "' of '" + targetClassName +
                           "' captures free variables but no instance closure is "
                           "available (the instance must be created while the captured variable is still in scope)",
                         GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    methodClosure->retain();
    E().frame_->upvalues = methodClosure->upvalues;
    E().frame_->retainedCallable = Slot::Function(methodClosure);
  }

  // Set moduleObject - use the defining module of the class that OWNS the
  // method. For explicit parent calls the target class is usually the owner;
  // when the target inherited the method cross-module (linked table entry)
  // the owner is the parent's class, whose imports the body was compiled
  // against.
  {
    size_t ownerIdx = targetClassIndex;
    size_t methodOwner = methodCode.parentClassCodeIndex;
    if (methodOwner != 0 && methodOwner < codes_.size() && codes_[methodOwner].type == CodeClass) {
      ownerIdx = methodOwner;
    }
    if (ownerIdx < codes_.size() && codes_[ownerIdx].definingModulePtr_ != 0) {
      E().frame_->moduleObject = reinterpret_cast<Object *>(codes_[ownerIdx].definingModulePtr_);
    } else {
      Object *foundModule = nullptr;
      {
        ContainerGuard containerGuard(*this);
        auto *modPtr = classDefiningModule_.Find(ownerIdx);
        if (modPtr != nullptr) {
          foundModule = *modPtr;
        }
      }
      if (foundModule != nullptr) {
        E().frame_->moduleObject = foundModule;
      } else {
        for (int fi = static_cast<int>(E().frameDepth_) - 2; fi >= 0; --fi) {
          if (E().frameStack_[fi].moduleObject != nullptr) {
            E().frame_->moduleObject = E().frameStack_[fi].moduleObject;
            break;
          }
        }
      }
    }
  }

  // Push 'this' (the object) as first argument
  E().frame_->vars[0] = objSlot;

  // Copy positional arguments from callerStack (same rbegin pattern as InstCallMethod)
  for (size_t i = 0; i < argsSize; ++i) {
    E().frame_->vars[i + 1] = *(callerStack.rbegin() + argsSize - 1 - i);
  }

  // Fill default values for omitted arguments (vars[0] is 'this', user params start at vars[1])
  size_t paramsSize = methodCode.argNames.size();
  for (size_t i = argsSize + 1; i < paramsSize; ++i) {
    const auto &defaultVal = methodCode.argDefaults[i];
    if (!HasArgDefault(defaultVal)) {
      throw TypeError("missing required argument '" + methodCode.argNames[i] + "' for method '" + methodName + "'",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    E().frame_->vars[i] = ConvertConstType(defaultVal);
  }

  if (traceActive_) {
    E().lastTraceLineno_ = 0;
    CallTraceHook("call", Slot::String(InternString(methodName.c_str())));
  }

  // Restore closure for inherited methods (same logic as CallMethod)
  size_t parentClassCodeIndex = methodCode.parentClassCodeIndex;
  if (parentClassCodeIndex != 0 && parentClassCodeIndex != targetClassIndex) {
    const Code &parentClassCode = codes_[parentClassCodeIndex];
    for (size_t i = 0; i < parentClassCode.symbols.size(); ++i) {
      const std::string &symName = parentClassCode.symbols[i];
      Slot slot;
      bool hasValidSlot = false;

      if (i < parentClassCode.constants.size() && parentClassCode.constants[i].type != End) {
        slot = ConvertConstType(parentClassCode.constants[i]);
        hasValidSlot = true;
      } else {
        for (size_t c = parentClassCodeIndex + 1; c < codes_.size(); ++c) {
          if (codes_[c].type == CodeClass && codes_[c].name == symName) {
            auto *callable = new CallableExt();
            callable->codeIndex = c;
            callable->module = nullptr;
            slot = Slot::Class(callable);
            hasValidSlot = true;
            break;
          }
        }
      }

      if (hasValidSlot) {
        E().frame_->Names()[symName] = slot;
      }
    }
    LOG_D << "CallMethodExplicit: restored closure from parent class " << parentClassCode.name;
  }

  // Pop all items from caller stack: args + methodName + targetClassName + obj = argsSize + 3
  for (size_t i = 0; i < argsSize + 3; ++i) {
    callerStack.PopBack();
  }

  E().AnchorIP();

  LOG_D << "Call method explicit: " << targetClassName << "." << methodName << " on object of class " << obj->className;
}

// Unary tilde: bitwise NOT on int, list reverse (~arr)
void VM::InstUnaryTilde(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack is empty for unary tilde.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot val = std::move(CurrentStack().Back());
  if (val.Type() == SlotInt) {
    Slot slot;
    slot = Slot::Int(~val.GetInt());
    LOG_D << "unary tilde: ~" << ToString(val) << " = " << ToString(slot);
    CurrentStack().Back() = std::move(slot);
    return;
  } else if (val.Type() == SlotObject && val.GetPtr() != nullptr) {
    Object *srcObj = static_cast<Object *>(val.GetPtr());
    if (srcObj->listData != nullptr) {
      List *srcData = srcObj->listData;
      Object *newObj = GcNew<Object>();
      GcRef(reinterpret_cast<GcHeader *>(newObj));
      auto &gc = GcCollector::instance();
      gc.AddTempRoot(reinterpret_cast<GcHeader *>(newObj));
      newObj->className = "list";
      newObj->classCodeIndex = 0;
      List *newData = GcNew<List>();
      newObj->listData = newData;
      if (srcData->intMode) {
        newData->intElements.reserve(srcData->intElements.size());
        for (auto it = srcData->intElements.rbegin(); it != srcData->intElements.rend(); ++it) {
          newData->intElements.push_back(*it);
        }
      } else {
        newData->intMode = false;
        newData->elements.reserve(srcData->elements.size());
        for (auto it = srcData->elements.rbegin(); it != srcData->elements.rend(); ++it) {
          newData->elements.push_back(*it);
        }
      }
      Slot result = Slot::MakeObject(newObj);
      gc.RemoveTempRoot(reinterpret_cast<GcHeader *>(newObj));
      GcUnref(reinterpret_cast<GcHeader *>(newObj));
      LOG_D << "unary tilde: ~" << ToString(val) << " = reversed list[" << newData->Len() << "]";
      CurrentStack().Back() = std::move(result);
      return;
    }
  }
  throw TypeError("unary tilde only supports int or list, got: " + ToString(val), GetCurrentFileName(),
                  GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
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

void VM::InstDupTop(ssize_t offset) {
  if (CurrentStack().Empty()) {
    return;
  }
  CurrentStack().EmplaceBack(CurrentStack().Back());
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

void VM::InstLoadUpvalue(ssize_t offset) {
  // A frame with no bound upvalue array must never reach here: the compiler
  // only emits LoadUpvalue for codes with freeVarNames, and every call path
  // that can run such a code binds the array (CallCode, method dispatch via
  // FindMethodClosureWithUpvalues, generator frames). A null array means a
  // dispatch path dropped the closure binding - fail loudly instead of
  // faulting on a null dereference.
  if (E().frame_->upvalues == nullptr) {
    throw RuntimeError("upvalue read in a frame without bound upvalues (closure binding missing on the call path)",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  Upvalue *uv = E().frame_->upvalues[offset];
  Slot &slot = uv->isClosed ? uv->heapValue : *uv->stackPtr;
  LOG_D << "offset: " << offset << ", value: " << ToString(slot);
  CurrentStack().EmplaceBack(slot);
}

void VM::InstStoreUpvalue(ssize_t offset) {
  auto slot = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  if (E().frame_->upvalues == nullptr) {
    throw RuntimeError("upvalue write in a frame without bound upvalues (closure binding missing on the call path)",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  Upvalue *uv = E().frame_->upvalues[offset];
  Slot &target = uv->isClosed ? uv->heapValue : *uv->stackPtr;
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] store-upvalue val=%lld closed=%d cell=%p frame=%p\n",
                 (long long)(slot.IsInt() ? slot.GetInt() : -1), (int)uv->isClosed, (void *)&target,
                 (void *)E().frame_);
  }
  target = slot;
  LOG_D << "offset: " << offset << ", stored: " << ToString(slot);
}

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
      auto *foundAttr = obj->attrs.Find(methodId);
      if (foundAttr != nullptr && foundAttr->Type() == SlotFunction) {
        codeIndex = foundAttr->GetCallable()->codeIndex;
        moduleObject = static_cast<Object *>(foundAttr->GetCallable()->module);
        upvalues = foundAttr->GetCallable()->upvalues;
      } else {
        throw AttributeError("class '" + obj->className + "' has no method '" + methodName + "'", GetCurrentFileName(),
                             GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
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

  hf->ForceState(CORO_READY);
  hf->stack.push_back(std::move(root));
  hf->stack.push_back(std::move(funcFrame));
  hf->stack.resize(32);  // Pre-allocate to avoid reallocation during nested calls
  hf->stackDepth = 2;
  // Anchor the spawned closure (co on a function expression): the operand
  // stack slot is popped right after this returns, so the coroutine must
  // hold its own reference or its captured upvalues can be reaped while it
  // is parked. closureAnchor is an early COPY - the crbegin reference is not
  // guaranteed stable across the frame setup above.
  hf->retainedClosure = closureAnchor;

  GcRef(reinterpret_cast<GcHeader *>(hf));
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
                           const std::vector<Slot> &callArgs, std::function<void(Slot &, bool)> onComplete) {
  const auto &callCode = codes()[codeIndex];
  HeapFrame *hf = GcNew<HeapFrame>();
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
  hf->onComplete = std::move(onComplete);

  GcRef(reinterpret_cast<GcHeader *>(hf));  // scheduler ownership slot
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

// Register the stdin watcher on the event loop. MUST run on the event loop's
// own (main) thread: WatchFd mutates the loop's fd set, and park sites run on
// worker threads in the parallel runtime - hence the PostCallback indirection
// in EnsureStdinWatcher.
void VM::RegisterStdinWatcherOnLoop() {
  if (eventLoop_ == nullptr || stdinWatching_.load(std::memory_order_acquire)) {
    return;
  }
  int ret = lang::WatchFd(eventLoop_, STDIN_FILENO, lang::kEventRead, StdinReadyCallback, this);
  LOG_D << "RegisterStdinWatcherOnLoop: WatchFd(stdin) ret=" << ret;
  stdinWatching_.store(ret == 0, std::memory_order_release);
}

// Thread-safe stdin watcher registration: parks happen on arbitrary worker
// threads, so the actual WatchFd is posted to the main loop. Level-triggered
// readiness re-fires for bytes already buffered when the watch lands.
void VM::EnsureStdinWatcher() {
  if (eventLoop_ == nullptr || stdinWatching_.load(std::memory_order_acquire)) {
    return;
  }
  lang::PostCallback(eventLoop_, [](void *ctx) { static_cast<VM *>(ctx)->RegisterStdinWatcherOnLoop(); }, this);
}

// Register the stdout writability watcher (main loop thread only - see
// RegisterStdinWatcherOnLoop). Registered lazily from the first EAGAIN park
// and unregistered again once the last parked writer drains: fd 1 is always
// writable on a terminal, so a persistent watch would re-fire the callback
// on every poll pass and never let the blocking pump rest.
void VM::RegisterStdoutWatcherOnLoop() {
  if (eventLoop_ == nullptr || IsStdoutWatching()) {
    return;
  }
  int ret = lang::WatchFd(eventLoop_, STDOUT_FILENO, lang::kEventWrite, StdoutWritableCallback, this);
  if (ret != 0) {
    // A parked writer waits for this watch; losing the registration would
    // strand it (no timer, no sweep covers a bare fd watch). Fail loudly.
    LOG_E << "RegisterStdoutWatcherOnLoop: WatchFd(stdout) failed ret=" << ret;
  }
  SetStdoutWatching(ret == 0);
}

bool VM::StdoutWatchDismissIfIdle() {
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    if (!stdoutBlockedCoros_.empty()) {
      return false;
    }
    stdoutWatching_.store(false, std::memory_order_release);
  }
  // Unwatch OUTSIDE stdoutStateMutex_: UnwatchFd waits for concurrent event
  // dispatches to end (WaitForDispatchIdle), and a worker dispatch can block
  // on this very mutex (the park path) - holding it here would invert the
  // lock order and deadlock. The flip is already published; a park after it
  // sees watching==false and posts a fresh registration, which the loop
  // thread runs only in a LATER pass (posts never run mid-callback), so this
  // dismiss's UnwatchFd cannot strip the new watch.
  if (eventLoop_ != nullptr) {
    lang::UnwatchFd(eventLoop_, STDOUT_FILENO);
  }
  return true;
}

void VM::EnsureStdoutWatcher() {
  if (eventLoop_ == nullptr || IsStdoutWatching()) {
    return;
  }
  lang::PostCallback(eventLoop_, [](void *ctx) { static_cast<VM *>(ctx)->RegisterStdoutWatcherOnLoop(); }, this);
}

void VM::DetachStdinWatcher() {
  LOG_D << "DetachStdinWatcher: removing stdin watcher";
  if (eventLoop_ != nullptr) {
    lang::UnwatchFd(eventLoop_, STDIN_FILENO);
  }
  stdinWatching_.store(false, std::memory_order_release);
}

void VM::CoroBlock(HeapFrame *hf) {
  // Null-context defense in depth: every caller derives hf from
  // E().currentCoro_, but a native path with no running slice must never
  // reach the park machinery (the derefs below would fault).
  if (hf == nullptr) {
    throw RuntimeError("cannot yield coroutine: no running coroutine context", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  if (E().nestedNativeDepth_ > 0) {
    // A block here would overwrite the outer native call's pending wait in
    // the coroutine's single (retryPc, coroNativeContext) slot: the outer
    // waiter's resume would re-dispatch the wrong instruction with the wrong
    // context (observed as stack underflows, faulted coroutines, and UAF on
    // freed frames). Refuse loudly instead of corrupting.
    throw RuntimeError(
      "cannot yield coroutine inside a nested native call: blocking in a callback invoked by a "
      "native function would corrupt the pending wait of the outer call",
      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  hf->retryPc = E().frame_->pc - 1;
  // Mark the teardown window BEFORE publishing WAITING: any CoroUnblock that
  // observes WAITING then sees parkTeardown and defers the enqueue to this
  // thread's slice end (seq_cst pairs with the CoroUnblock-side reads).
  hf->parkTeardown.store(true, std::memory_order_seq_cst);
  hf->ForceState(CORO_WAITING);
  ParkNativeCoro(hf);
  // Cancel-window re-check: a cancel landing while this coroutine was
  // RUNNING (mid-native) set cancelRequested before this park published
  // WAITING - without a re-check the flag sleeps until the parked operation
  // completes on its own (SPEC 13.2.3: the parked wait is interrupted
  // immediately). Self-wake via the same Dekker handshake as cancel(): the
  // state flips to READY now, the teardown flush owns the single enqueue,
  // and the re-dispatched slice start delivers CancelledError through the
  // normal injection point.
  if (hf->cancelRequested.load(std::memory_order_acquire)) {
    CoroForceWake(hf);
  }
  E().coroYieldRequested_ = true;
  LOG_D << "CoroBlock: hf=" << (void *)hf << " -> WAITING (retryPc=" << (long long)hf->retryPc
        << ", readyQueue=" << (int)readyQueue_.size() << ")";
}

void VM::RegisterSyncPayload(Object *o) {
  if (o == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(syncPayloadMutex_);
  syncPayloadObjects_.push_back(o);
}

void VM::UnregisterSyncPayload(Object *o) {
  if (o == nullptr) {
    return;
  }
  std::lock_guard<std::mutex> lock(syncPayloadMutex_);
  for (size_t i = 0; i < syncPayloadObjects_.size(); ++i) {
    if (syncPayloadObjects_[i] == o) {
      syncPayloadObjects_.erase(syncPayloadObjects_.begin() + static_cast<ssize_t>(i));
      return;
    }
  }
}

void VM::ParkNativeCoro(HeapFrame *hf) {
  std::lock_guard<std::mutex> lock(parkedCorosMutex_);
  // Dedup: the same frame parks again on every native wait call, and each
  // push would leave a duplicate entry here until it completes. The exit-time
  // prune erases duplicates one-by-one (quadratic memmove), so repeated waits
  // (a read loop over a dead peer) made shutdown burn a core for minutes.
  // The pin below is pushed once per LIST ENTRY, not once per park call.
  if (hf->nativeParked) {
    return;
  }
  // Pin while parked: the wait may never complete (e.g. a background server),
  // and without a root the mark-sweep would free the frame mid-wait.
  GcRef(reinterpret_cast<GcHeader *>(hf));
  hf->nativeParked = true;
  nativeParkedCoros_.push_back(hf);
}

void VM::PruneParkedNativeCoros() {
  std::lock_guard<std::mutex> lock(parkedCorosMutex_);
  for (size_t i = 0; i < nativeParkedCoros_.size();) {
    HeapFrame *hf = nativeParkedCoros_[i];
    // Abandoned parks keep their pin on purpose: the module's late
    // completion still holds the raw frame pointer and must find the frame
    // alive (CoroUnblock's reject path consumes the marker).
    if (hf->state == CORO_DONE && !hf->nativeParkAbandoned) {
      hf->nativeParked = false;
      nativeParkedCoros_.erase(nativeParkedCoros_.begin() + static_cast<ssize_t>(i));
      GcUnref(reinterpret_cast<GcHeader *>(hf));
      continue;
    }
    ++i;
  }
}

// Drop an abandoned park's registry pin: called when the module's late
// completion finally arrives for a finished frame (CoroUnblock's reject
// path). The frame is DONE and never re-arms its wait, so the wake itself
// is rejected - only the pin is consumed.
void VM::ReleaseAbandonedPark(HeapFrame *hf) {
  std::lock_guard<std::mutex> lock(parkedCorosMutex_);
  if (!hf->nativeParkAbandoned) {
    return;
  }
  hf->nativeParkAbandoned = false;
  hf->nativeParked = false;
  nativeParkedCoros_.erase(std::remove(nativeParkedCoros_.begin(), nativeParkedCoros_.end(), hf),
                           nativeParkedCoros_.end());
  GcUnref(reinterpret_cast<GcHeader *>(hf));
}

void VM::WakeCorosParkedOn(void *ioContext) {
  // Context-keyed wake for module close paths (socket close vs a parked
  // recv): the module holds its own context, not a coroutine frame, and a
  // frame pointer cached in module memory carries no lifetime guarantee once
  // the parked coroutine has resumed and completed - a concurrent sweep may
  // free it mid-deref. Every frame in nativeParkedCoros_ is pinned (GcRef at
  // registration, dropped at prune), so matching under the registry lock and
  // holding an extra pin across the wake is safe by construction. The
  // pending-wait match (CoroUnblock's pending == ioContext rule) arbitrates:
  // frames parked on a different context, already woken, or finished are
  // rejected harmlessly.
  if (ioContext == nullptr) {
    return;
  }
  std::vector<HeapFrame *> matches;
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    for (auto *hf : nativeParkedCoros_) {
      void *pending = hf->coroNativeContext;
      if (pending != nullptr && hf->coroNativeContextWrapped) {
        pending = static_cast<CoroNativeContextEntry *>(pending)->ctx;
      }
      if (pending == ioContext) {
        GcRef(reinterpret_cast<GcHeader *>(hf));
        matches.push_back(hf);
      }
    }
  }
  for (auto *hf : matches) {
    CoroUnblock(hf, ioContext);
    GcUnref(reinterpret_cast<GcHeader *>(hf));
  }
}

void VM::ConsumeAbandonedNativePark(HeapFrame *hf) {
  // Cancel-time consumption of a parked native call's context entry. The
  // cancel injection throws before the parked instruction re-dispatches, so
  // nothing else will ever consume the entry: left attached, a later native
  // call in the same coroutine received the entry pointer as its
  // resumeContext (type confusion against the module's context struct - the
  // module then freed it with the wrong deallocator or read out of bounds).
  // The registry lock pairs with CoroUnblock's unwrap: a wake can never be
  // mid-unwrap here (the frame is RUNNING, claimed by this slice), but the
  // lock keeps the field dance consistent with WakeCorosParkedOn's reads.
  if (hf == nullptr) {
    return;
  }
  CoroNativeContextEntry *entry = nullptr;
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    if (hf->coroNativeContextWrapped && hf->coroNativeContext != nullptr) {
      entry = static_cast<CoroNativeContextEntry *>(hf->coroNativeContext);
      hf->coroNativeContext = nullptr;
      hf->coroNativeContextWrapped = false;
    } else if (hf->coroNativeContext != nullptr) {
      // A delivered-but-not-yet-re-dispatched wake (the cancel raced the
      // completion): the wake already unwrapped the entry, so the raw
      // context's releaser was the would-be resume. Drop the pointer - the
      // module's own completion bookkeeping owns it in this narrow window.
      hf->coroNativeContext = nullptr;
    } else {
      // Internal park (channel / wg / mutex / stdin / timer): no native
      // context entry to consume.
      return;
    }
  }
  hf->coroResumingNative = false;
  if (entry == nullptr) {
    return;
  }
  // The module's late completion still holds the raw frame pointer (an
  // abandon hook can cancel wake sources it controls, but a detached
  // resolver/connect thread cannot be revoked): keep the registry pin until
  // that completion arrives - CoroUnblock's reject path consumes the marker.
  {
    std::lock_guard<std::mutex> lock(parkedCorosMutex_);
    hf->nativeParkAbandoned = true;
  }
  if (entry->abandon != nullptr) {
    // The module can release mid-run: cancel its wake sources and drop its
    // park reference now (must not throw; runs on this runner thread).
    entry->abandon(entry->ctx);
    delete entry;
    return;
  }
  // The module cannot safely release mid-run (background completions may
  // still hold the context): keep it alive and defer the cleanup to
  // shutdown alongside the frame walk.
  {
    std::lock_guard<std::mutex> lock(abandonedParksMutex_);
    abandonedParks_.push_back(entry);
  }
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

int VM::RunCoroSlice(HeapFrame *hf, int maxInsts) {
  // Skip I/O-blocked coroutines - they must wait for event loop resume
  if (hf->state == CORO_WAITING) {
    return 0;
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
  // currentCoro_ == hf + RUNNING. The c4897bb1 currentCoro_ restore made
  // the bare currentCoro_ check match a stale value  --  a frame owned by
  // ANOTHER thread  --  bypassing the claim CAS and double-running.
  bool sameThreadReentry = false;
  if (E().currentCoro_ == hf && hf->sliceActive.load(std::memory_order_acquire) && hf->state == CORO_RUNNING) {
    sameThreadReentry = true;
  }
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
  E().sliceDeadline_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(kCoroSliceTimeBudgetMs);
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
      saved = e.sliceStartUs.load(std::memory_order_relaxed);
      e.sliceStartUs.store(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count(),
        std::memory_order_release);
    }
    ~SliceStartGuard() { e.sliceStartUs.store(saved, std::memory_order_release); }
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
  int instCount = 0;
  bool exceptionHit = false;
  // Set when a faulted spawned child delivered its fault to the native
  // completion callback (onComplete): the post-restore rethrow must then be
  // suppressed - the observer already handled it (e.g. HTTP 500).
  bool faultContained = false;
  std::string caughtFilename;
  // c.cancel() delivery: captured once per slice; the injection happens
  // inside the instruction-dispatch try (so the coroutine's handler search
  // routes it) via a predicted-false local check.
  bool cancelInjectPending = hf->cancelRequested.exchange(false, std::memory_order_acq_rel);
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
  E().thrownValue_ = std::move(hf->thrownValue);
  hf->thrownValue = Slot();

  // Resolve the module-var sync partner: main's live module frame. Normally
  // main is blocked mid-slice on .result/.done and its frames were just
  // swapped out into savedStack. But when main itself is parked
  // (WAITING/SUSPENDED in mainCoro_), its live frames live in
  // mainCoro_->stack and E().frameStack_ only holds zero-init shell frames -
  // syncing against anything else leaves every coroutine on its
  // creation-time snapshot, so extern writes never reach main or sibling
  // coroutines (parked-regime isolation bug, spec 13.5 violation).
  // Parallel runtime: the partner copy is DISABLED. Two workers would race
  // on the partner's vars vector; cross-coroutine visibility of module
  // globals flows through the module namespace attrs instead (LoadGlobal
  // reads attrs, stores sync to attrs under globalVarsMutex_).
  Frame *syncPartner = nullptr;
  if (!mnParallel_ && hf != mainCoro_) {  // main IS the sync authority; never sync with itself
    if (!savedStack.empty() && savedStack[0].type == CodeModule) {
      syncPartner = &savedStack[0];
    } else if (mainCoro_ != nullptr && mainCoro_->state != CORO_RUNNING && !mainCoro_->stack.empty() &&
               mainCoro_->stack[0].type == CodeModule) {
      syncPartner = &mainCoro_->stack[0];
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

  // Restore coroutine stack
  E().frameStack_.swap(hf->stack);
  E().frameDepth_ = hf->stackDepth;
  E().openUpvalues_ = hf->openUpvalues;
  // The field is only meaningful while parked: once the chain moves back to
  // the exec, pop-time closes mutate E().openUpvalues_ and would leave this
  // stale copy pointing at closed-and-reaped upvalues (the mark walk reads
  // it for reachable frames - heap-use-after-free). The chain is re-parked
  // freshly at the next slice end.
  hf->openUpvalues = nullptr;
  hf->sliceActive.store(true, std::memory_order_release);

  // If resuming from I/O-waiting, coroNativeContext contains the saved context.
  // Native function dispatch (InstDoCall/InstCallMethod) will set resume_context
  // from hf->coroNativeContext when re-dispatching the yielded instruction.

  hf->ForceState(CORO_RUNNING);
  // If coroNativeContext is set (from CoroUnblock), mark that we're resuming
  // a yielded native instruction so resume_context is properly set
  if (hf->coroNativeContext != nullptr) {
    hf->coroResumingNative = true;
  }

#ifdef __GNUC__
#define INSTRUCTION(I) &&do_##I,
  static void *dispatch_table[] = {
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION
    &&do_End};
#endif

  try {
    while (E().frameDepth_ > 0 && instCount < maxInsts && !E().coroYieldRequested_ && !E().sliceDeadlineHit_) {
      E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
      E().AnchorIP();
      while (E().ip_ < E().ipEnd_ && instCount < maxInsts && !E().coroYieldRequested_ && !E().sliceDeadlineHit_) {
        ssize_t offset = E().ip_->offset;
        int instType = E().ip_->inst;
        ++E().ip_;
        // E().frame_->pc is the CURRENT instruction's pc plus one (E().ip_ was
        // pre-incremented) - TraceRecorder::currentPc_ inherits this; the
        // recorder's own pc bookkeeping (SafeResumePc, side-exit resume pcs)
        // depends on it.
        E().frame_->pc = E().ip_ - E().frame_->instsBase;
        ++instCount;
        // SysMon dispatch tick: one relaxed increment per instruction. The
        // watchdog thread's poll reads it to distinguish computing executors
        // (preemption criterion) from executors frozen inside a native call
        // (retake criterion).
        E().dispatchTick.fetch_add(1, std::memory_order_relaxed);
        // Slice wall-clock check (see kCoroSliceTimeBudgetMs): fire the
        // deadline marker so the loop conditions end the slice. Also honor a
        // blown nested-callback deadline - the callback itself must not be
        // interrupted mid-flight, but the enclosing slice yields at this check
        // right after the callback completes (see the nested dispatch loop).
        // An externally flagged async preemption (SIGURG -> TLS flag) ends the
        // slice the same way, giving cross-thread preemption requests a
        // bounded response of at most kCoroSliceTimeCheckInterval
        // instructions.
        if ((instCount & (kCoroSliceTimeCheckInterval - 1)) == 0 &&
            (E().coroDeadlineBlown_ ||
             (E().sliceDeadline_ != std::chrono::steady_clock::time_point{} &&
              std::chrono::steady_clock::now() >= E().sliceDeadline_) ||
             ConsumeThreadAsyncPreempt())) {
          E().sliceDeadlineHit_ = true;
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
          int curLineno = (E().ip_ - 1)->lineno;
          if (curLineno != E().lastTraceLineno_ && curLineno > 0) {
            E().lastTraceLineno_ = curLineno;
            CallTraceHook("line", Slot());
          }
        }

        if (E().jitRecording_ && E().jitRecorder_ != nullptr) {
          InstCall inst = {(Inst)instType, offset, (ssize_t)(E().ip_ - 1)->lineno, (E().ip_ - 1)->colStart,
                           (E().ip_ - 1)->colLen};
          bool ok = E().jitRecorder_->RecordInstruction(inst, offset);
          if (!ok) {
            uint64_t abortKey = JitHotKey(E().frame_->code, static_cast<size_t>(E().jitRecorder_->startPc_));
            // Reset the hot counter so an environmentally interrupted
            // recording (foreign coro, unsound capture) can re-record; the
            // untraceable ban is reserved for permanently unsound loop
            // shapes reported via abortBanWorthy_.
            E().hotCounters_.erase(abortKey);
            if (E().jitRecorder_->abortBanWorthy_) {
              E().untraceable_.Insert(abortKey);
            }
            E().jitRecording_ = false;
            E().jitRecorder_->Abort();
          } else if (instType == Inst_Jump && E().jitRecorder_->InEntryFrame() &&
                     static_cast<ssize_t>(offset) == static_cast<ssize_t>(E().jitRecorder_->startPc_)) {
            // Only finalize trace when Jump goes back to the loop header that started recording
            // (and the jump executes in that same entry frame - a callee-frame jump whose offset
            // numerically matches the loop head must not finalize the trace).
            E().jitRecording_ = false;
            jit::Trace *trace = new jit::Trace(E().jitRecorder_->Finish());
            uint8_t *nativeCode = jit::CompileTrace(*trace, jitDump_);
            if (nativeCode != nullptr) {
              uint64_t key = JitHotKey(trace->codeIndex, trace->loopStartPc);
              // FlatHashMap::Insert overwrites an existing key's value without
              // freeing the old one; a duplicate Insert would orphan the prior
              // Trace*. Defensively delete any stale entry first (the normal
              // side-exit path Erases the key, so this only fires on re-Insert
              // without a prior side exit, but closes the ownership gap).
              auto *existing = E().jitTraceCache_.Find(key);
              if (existing != nullptr && *existing != nullptr) {
                delete *existing;
                *existing = nullptr;
              }
              E().jitTraceCache_.Insert(key, trace);
            } else {
              uint64_t failKey = JitHotKey(trace->codeIndex, trace->loopStartPc);
              E().untraceable_.Insert(failKey);
              delete trace;
            }
          }
        }

        // Debug breakpoint/step check
        if (debugActive_) {
          CheckDebugBreak();
        }

        try {
          if (cancelInjectPending) {
            cancelInjectPending = false;
            ChannelDetachParked(hf);
            // A select parked when the cancel arrived still carries its
            // poll-timer state: without teardown the timer keeps firing at
            // the (never-resumed) coroutine and the state leaks; worse, a
            // catch-and-retry channelSelect would misread the stale state
            // as a resume (see the resumed path's deadline reuse).
            ChannelSelectTeardown(hf);
            // A wg.wait(timeout) timer armed by the cancelled coroutine is
            // disposed the same way: the frame never resumes the wait, so
            // the pending timer must not fire at it afterwards.
            WgWaitTeardown(hf);
            // A worker-context waitAny park timer is disposed the same way.
            WaitAnyParkTeardown(hf);
            // The parked native call will never re-dispatch: consume its
            // context entry now (it must not reach a later native call as
            // a bogus resumeContext - that type-confused the module's
            // context struct). Parks registered with an abandon hook
            // release immediately; others defer to the shutdown drain.
            ConsumeAbandonedNativePark(hf);
            MutexDetachParked(hf);
            WgDetachParked(hf);
            // A stdin park registered by the cancelled frame must leave the
            // blocked-reader registry now (catch-and-continue or fault - in
            // both shapes the entry would otherwise dangle or steal a wake
            // once the frame is reclaimed). Same for the stdout park state
            // (blocked writer entry and the write lock the frame may hold),
            // and for a result-wait registration on another coroutine.
            EraseStdinBlockedCoro(hf);
            StdoutTeardown(hf);
            DetachResultWait(hf);
            throw CancelledError("coroutine cancelled", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                                 GetCurrentColLen());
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
              throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(),
                              GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            const auto &cons = consts()[constIndex];
            // Inline Int47 decode when possible (branch-free); GetInt() covers
            // the heap-box fallback.
            int64_t cur = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
            Slot::StoreInt(lhs, AddWrap64(cur, cons.value.int_));
            SyncMutatedModuleLocal(localIndex, lhs);
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
          }
          continue;

        do_hot_IncLocalFloat:
          {
            const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
            const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
            auto &lhs = LocalVars()[localIndex];
            if (lhs.IsInvalid()) {
              const auto &name = LocalSyms()[localIndex];
              throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(),
                              GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            const auto &cons = consts()[constIndex];
            if (cons.type == ConstType_int) {
              lhs = Slot::Float(lhs.GetFloat() + static_cast<double>(cons.value.int_));
            } else {
              lhs = Slot::Float(lhs.GetFloat() + cons.value.float_);
            }
            SyncMutatedModuleLocal(localIndex, lhs);
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
          }
          continue;

        do_hot_ArithAddLocal:
          {
            const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
            const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
            if (a >= LocalVars().size() || b >= LocalVars().size()) {
              throw IndexError("internal VM error: ArithAddLocal index out of bounds", GetCurrentFileName(),
                               GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            auto &lhs = LocalVars()[a];
            auto &rhs = LocalVars()[b];
            if (lhs.IsInvalid()) {
              throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                              GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            if (rhs.IsInvalid()) {
              throw NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                              GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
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
              GcStrData result;
              result.reserve(GetSlotStrLen(lhs) + GetSlotStrLen(rhs));
              AppendSlotStr(lhs, result);
              AppendSlotStr(rhs, result);
              lhs = Slot::String(stringPool_.StoreUnique(std::move(result)));
            } else if (lhs.IsString() || rhs.IsString()) {
              // Mixed str+non-str addition is a TypeError (SPEC sec.4.2: no
              // implicit concatenation) - "1 + \"s\"" must not yield "1s".
              throw TypeError(std::string("'") + GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) +
                                "' cannot be added; use str(x) for explicit conversion",
                              GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            } else if (lhs.IsObject() && lhs.GetPtr() != nullptr &&
                       static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
              CurrentStack().EmplaceBack(std::move(lhs));
              CurrentStack().EmplaceBack(std::move(rhs));
              InstBinaryAdd(0);
              lhs = std::move(CurrentStack().Back());
              CurrentStack().PopBack();
            } else {
              throw TypeError(
                "unsupported types for binary operation[+]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            SyncMutatedModuleLocal(a, lhs);
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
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
              throw IndexError("internal VM error: CompareLocalLocalJumpFalse index out of bounds",
                               GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            const auto &lhs = LocalVars()[aIdx];
            const auto &rhs = LocalVars()[bIdx];
            if (lhs.IsInvalid()) {
              throw NameError("variable '" + LocalSyms()[aIdx] + "' used before initialization.", GetCurrentFileName(),
                              GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            if (rhs.IsInvalid()) {
              throw NameError("variable '" + LocalSyms()[bIdx] + "' used before initialization.", GetCurrentFileName(),
                              GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            bool res = CompareSlots(lhs, rhs, compareOp);
            if (!res) {
              E().frame_->pc = jumpTarget;
              E().AnchorIP();
            }
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
          }
          continue;

        do_hot_LoadLocal:
          {
            if (offset < 0 || static_cast<size_t>(offset) >= LocalVars().size()) {
              throw IndexError("internal VM error: LoadLocal index out of bounds", GetCurrentFileName(),
                               GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            auto &slot = LocalVars()[offset];
            if (slot.IsInvalid()) {
              const auto &name = LocalSyms()[offset];
              Slot *found = FindLoadedName(name);
              if (found != nullptr) {
                CurrentStack().EmplaceBack(*found);
                if (E().coroYieldRequested_) {
                  break;
                }
                if (E().moduleReturnedFlag_) {
                  goto module_check;
                }
                continue;
              }
              throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(),
                              GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            CurrentStack().EmplaceBack(slot);
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
          }
          continue;

        do_hot_StoreLocal:
          {
            if (offset < 0 || static_cast<size_t>(offset) >= LocalVars().size()) {
              throw IndexError("internal VM error: StoreLocal index out of bounds", GetCurrentFileName(),
                               GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
            }
            if (CurrentStack().Empty()) {
              throw RuntimeError("stack is empty.\nfail to store local.", GetCurrentFileName(), GetCurrentLineno(),
                                 GetCurrentColStart(), GetCurrentColLen());
            }
            if (E().frame_->moduleObject != nullptr && E().frame_->type == CodeModule) {
              const auto &name = LocalSyms()[offset];
              auto slot = CurrentStack().Back();
              slot = ApplyModuleInitializerOverride(name, slot);
              LocalVars()[offset] = slot;
              SyncModuleAttr(name, slot);
              // The computed-goto dispatch bypasses InstStoreLocal (which mirrors
              // in its module branch), so mirror here to keep moduleVarsMirror_
              // fresh for exit handlers. MirrorMainModuleVar self-guards to the
              // main module frame, so imported modules are skipped cheaply.
              MirrorMainModuleVar(offset, slot);
              CurrentStack().PopBack();
            } else {
              LocalVars()[offset] = std::move(CurrentStack().Back());
              CurrentStack().PopBack();
            }
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
          }
          continue;

        do_hot_StoreLocalFast:
          {
            LocalVars()[offset] = std::move(CurrentStack().Back());
            CurrentStack().PopBack();
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
          }
          continue;

        do_hot_Jump:
          {
            size_t prevPc = E().frame_->pc;
            E().frame_->pc = offset;
            E().AnchorIP();
            if (jitEnabled_ && offset < static_cast<ssize_t>(prevPc)) {
              uint64_t key = JitHotKey(E().frame_->code, static_cast<size_t>(offset));
              auto *tracePtr2 = E().jitTraceCache_.Find(key);
              if (tracePtr2 != nullptr) {
                auto *trace = *tracePtr2;
                if (trace != nullptr && trace->isCompiled && trace->nativeCode != nullptr) {
                  // Ensure E().frameStack_ has capacity for nested method calls during JIT execution
                  if (E().frameStack_.size() <= E().frameDepth_ + 16) {
                    E().frameStack_.reserve(E().frameDepth_ + 64);
                    E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
                  }
                  currentVmForJit_ = this;
                  Slot *varsBase = E().frame_->vars.data();
                  Frame *framePtr = E().frame_;
                  auto traceEntry =
                    reinterpret_cast<void (*)(Slot *, Frame *)>(trace->nativeCode + trace->nativeEntryOffset);
                  traceEntry(varsBase, framePtr);
                  E().AnchorIP();
                  // Do NOT return early - RunCoroSlice must continue dispatching
                  // from the current pc (set by side exit or trace completion).
                  // Early return would skip the cleanup code that saves the
                  // coroutine frame and restores the main VM state, causing
                  // state corruption and crashes.
                }
              } else if (E().untraceable_.Contains(key) > 0) {
                // Already known untraceable, skip
              } else if (JitDisabled()) {
                // Tracing off: skip the hot-counter logic, keep running the
                // shared slice cleanup below (an early return here would skip
                // the coroutine frame save and corrupt state).
              } else {
                uint64_t hotKey = JitHotKey(E().frame_->code, static_cast<size_t>(offset));
                auto &counter = E().hotCounters_[hotKey];
                ++counter;
                if (counter == kHotThreshold && !E().jitRecording_) {
                  if (!IsJitTraceableLoop(E().frame_->code, static_cast<size_t>(offset))) {
                    E().untraceable_.Insert(key);
                    E().hotCounters_.erase(hotKey);
                  } else {
                    E().jitRecording_ = true;
                    if (E().jitRecorder_ == nullptr) {
                      E().jitRecorder_ = new jit::TraceRecorder(*this);
                    }
                    E().jitRecorder_->Start(E().frame_->code, static_cast<size_t>(offset));
                  }
                }
              }
            }
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
          }
          continue;

        do_hot_PopTop:
          {
            CurrentStack().PopBack();
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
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
                (static_cast<size_t>(constIndex) < codes_[E().frame_->code].constInternedGcStrings.size())
                  ? codes_[E().frame_->code].constInternedGcStrings[constIndex]
                  : nullptr;
              int cmp_res;
              if (lhsStr == nullptr && rhsGcPtr == nullptr) {
                cmp_res = 0;
              } else if (lhsStr == nullptr || rhsGcPtr == nullptr) {
                cmp_res = (lhsStr == nullptr) ? -1 : 1;
              } else if (lhsStr == rhsGcPtr) {
                cmp_res = 0;
              } else {
                const GcString *rhsStr = static_cast<const GcString *>(rhsGcPtr);
                size_t lhsLen = lhsStr->data.size();
                size_t rhsLen = rhsStr->data.size();
                if (lhsLen != rhsLen) {
                  cmp_res = (lhsLen < rhsLen) ? -1 : 1;
                } else {
                  // Equal length: memcmp over the full byte range (NUL-safe;
                  // byte ordering == codepoint ordering for UTF-8).
                  cmp_res = memcmp(lhsStr->data.data(), rhsStr->data.data(), lhsLen);
                }
              }
              switch (compareOp) {
                case OpId_Equal:
                  res = cmp_res == 0;
                  break;
                case OpId_NotEqual:
                  res = cmp_res != 0;
                  break;
                case OpId_GreaterThan:
                  res = cmp_res > 0;
                  break;
                case OpId_LessThan:
                  res = cmp_res < 0;
                  break;
                case OpId_GreaterEqual:
                  res = cmp_res >= 0;
                  break;
                case OpId_LessEqual:
                  res = cmp_res <= 0;
                  break;
                default:
                  goto do_CompareLocalConstJumpFalse;
              }
            } else {
              goto do_CompareLocalConstJumpFalse;
            }
            if (!res) {
              E().frame_->pc = jumpTarget;
              E().AnchorIP();
            }
          }
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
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
              CurrentStack().Back() = Slot::String(InternChar(gs->data.c_str()[static_cast<size_t>(index)]));
            } else if (entitySlot.IsObject() && entitySlot.GetPtr() != nullptr) {
              Object *obj = static_cast<Object *>(entitySlot.GetPtr());
              if (obj->listData != nullptr && obj->listData->intMode && indexSlot.IsInt()) {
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
          if (E().coroYieldRequested_) {
            break;
          }
          if (E().moduleReturnedFlag_) {
            goto module_check;
          }
          continue;

#define INSTRUCTION(I)           \
  do_##I : Inst##I(offset);      \
  if (E().coroYieldRequested_) { \
    break;                       \
  }                              \
  if (E().moduleReturnedFlag_) { \
    goto module_check;           \
  }                              \
  continue;
#include "compiler/instruction.list"
#include "compiler/instruction_opt.list"
#undef INSTRUCTION

        do_End:
          break;

        module_check:
          E().moduleReturnedFlag_ = false;
          if (E().frameDepth_ == 0) {
            break;
          }
          if (E().frame_->pc >= E().frame_->instsCount) {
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
          // Trace hook: "exception" event
          if (traceActive_) {
            Slot exValue = ex.value();
            CallTraceHook("exception", exValue);
          }
          if (CoroTraceEnabled()) {
            std::fprintf(stderr,
                         "[COROTRACE] dispatch-catch hf=%p id=%llu main=%d "
                         "handlers=%zu msg=%.40s\n",
                         (void *)hf, (unsigned long long)hf->logCoroId, (int)(hf == mainCoro_),
                         E().exceptionHandlers_.size(), ex.what());
          }

          // Search exception handlers (same logic as routeEvalException)
          bool handled = false;
          ssize_t handledCatchPc = -1;
          while (!E().exceptionHandlers_.empty()) {
            auto handler = E().exceptionHandlers_.back();
            E().exceptionHandlers_.pop_back();
            // Skip stale handlers first: applying one would resume execution
            // at its catchPc inside a foreign frame (see IsStaleExceptionHandler).
            if (IsStaleExceptionHandler(handler)) {
              if (CoroTraceEnabled()) {
                std::fprintf(stderr,
                             "[COROTRACE] dispatch-catch stale handler skip "
                             "fd=%d code=%d curDepth=%d\n",
                             (int)handler.frameDepth, (int)handler.codeIndex, (int)E().frameStack_.size());
              }
              continue;
            }
            // Panic unwinding skips catch handlers; finally pads run.
            if (ex.isPanic() && !handler.isFinally) {
              continue;
            }
            if (E().frameDepth_ > handler.frameDepth) {
              while (E().frameDepth_ > handler.frameDepth) {
                PopFrame();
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
            if ((E().thrownValue_.Type() == SlotVoid || ex.isPanic()) &&
                (ex.isRuntimeError() || !ex.className().empty())) {
              auto *info = GcNew<ExceptionInfo>();
              // Root info before any allocation that may trigger Collect:
              // SweepPhase frees non-string/bytes objects regardless of
              // refcount, so the GcRef performed by Slot::Exception alone
              // cannot protect info. The Intern() calls below may allocate
              // GcStrings and fire Collect while info is still unreferenced
              // from E().thrownValue_ (which holds the prior SlotVoid).
              GcCollector::TempRootGuard infoGuard(reinterpret_cast<GcHeader *>(info));
              info->filename = stringPool_.Intern(filename())->data.c_str();
              info->message = stringPool_.Intern(ex.what())->data.c_str();
              info->className = ex.className().empty() ? std::string("RuntimeError") : ex.className();
              info->lineno = ex.lineno();
              info->colStart = ex.colStart();
              info->colLen = ex.colLen();
              info->extAttrs = ex.extAttrs();
              info->panic = ex.isPanic();
              info->payload = ex.value();
              E().thrownValue_ = Slot::Exception(info);
            }
            if (handler.catchPc != 0 && E().frameDepth_ > 0) {
              if (!handler.isFinally && handler.catchVarIndex != -1) {
                CurrentStack().EmplaceBack(E().thrownValue_);
              }
              E().frame_->pc = handler.catchPc;
              E().AnchorIP();
              handled = true;
              handledCatchPc = handler.catchPc;
              break;
            }
          }
          if (handled) {
            if (CoroTraceEnabled()) {
              std::fprintf(stderr,
                           "[COROTRACE] dispatch-catch HANDLED hf=%p id=%llu "
                           "catchPc=%zd\n",
                           (void *)hf, (unsigned long long)hf->logCoroId, handledCatchPc);
            }
            continue;  // continue inner while loop with handler's pc
          }
          if (CoroTraceEnabled()) {
            std::fprintf(stderr, "[COROTRACE] dispatch-catch UNHANDLED hf=%p id=%llu main=%d\n", (void *)hf,
                         (unsigned long long)hf->logCoroId, (int)(hf == mainCoro_));
          }
          throw;  // no handler found - re-throw to outer catch
        }

#ifndef __GNUC__
        if (E().coroYieldRequested_) {
          break;
        }
        E().moduleReturnedFlag_ = false;
        if (E().frameDepth_ == 0) {
          break;
        }
        E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
        E().AnchorIP();
#endif
      }
      if (E().coroYieldRequested_) {
        break;
      }
      if (E().sliceDeadlineHit_) {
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
      if (E().frameDepth_ == 0) {
        break;
      }

      // Frame exhausted (root frame with instsCount=0) - recycle it
      if (E().frame_->returnModuleToCaller && E().frame_->moduleObject != nullptr) {
        Slot namespaceSlot = Slot::MakeObject(E().frame_->moduleObject);
        GcUnref(reinterpret_cast<GcHeader *>(E().frame_->moduleObject));
        // Cache module namespace to avoid re-execution on subsequent imports
        if (E().frame_->cacheModule) {
          GcRef(reinterpret_cast<GcHeader *>(E().frame_->moduleObject));
          moduleCache_[E().frame_->code] = namespaceSlot;
        }
        if (E().frameDepth_ >= 2) {
          E().frameStack_[E().frameDepth_ - 2].slots.EmplaceBack(std::move(namespaceSlot));
        }
      }
      if (E().openUpvalues_ != nullptr) {
        CloseUpvaluesForFrame(E().frame_);
      }
      PopFrame();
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
      std::exit(1);
    }
    exceptionHit = true;
    caughtFilename = filename();
    e.setFilename(caughtFilename);
    E().coroExceptionMsg = e.what();
    E().coroExceptionClassName = e.className();
    // A user-thrown typed exception (throw ValueError(...)) rides a plain
    // C++ Exception wrapper whose className is empty - the visible class
    // lives in the embedded value slot's ExceptionInfo, the same source a
    // direct catch reads. Without this recovery the observer rethrow at
    // .result degrades the class to RuntimeError.
    if (e.value().Type() == SlotException && e.value().GetException() != nullptr &&
        !e.value().GetException()->className.empty()) {
      E().coroExceptionClassName = e.value().GetException()->className;
    }
    E().coroExceptionExtAttrs = e.extAttrs();
    E().coroExceptionLineno = e.lineno();
    E().coroExceptionColStart = e.colStart();
    E().coroExceptionColLen = e.colLen();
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
      const std::string &rawMsg = E().coroExceptionMsg;
      hf->faultMessage =
        (rawMsg.size() >= kCoroFaultPrefix.size() && rawMsg.compare(0, kCoroFaultPrefix.size(), kCoroFaultPrefix) == 0)
          ? rawMsg
          : kCoroFaultPrefix + rawMsg;
      hf->faultClassName = !E().coroExceptionClassName.empty() ? E().coroExceptionClassName : "RuntimeError";
      hf->faultFilename = caughtFilename;
      hf->faultLineno = E().coroExceptionLineno;
      hf->faultColStart = E().coroExceptionColStart;
      hf->faultColLen = E().coroExceptionColLen;
      hf->faultExtAttrs = E().coroExceptionExtAttrs;
      // Fault-chain exemption: this fault IS a wait-cycle detection (or its
      // re-delivery along an observation chain). The cycle is a deterministic
      // program bug whose error is already in flight through the member
      // chains - counting every member's echo would fire a spurious deferred
      // fatal even though a real observer received the error. Exempt the
      // whole chain from the unobserved accounting; residual all-parked
      // hangs are covered by the deadlock detection instead.
      if (e.isCoroFaultRedelivery()) {
        hf->faultExemptUnobserved = true;
      }
    }
    if (e.isRuntimeError()) {
      E().coroExceptionValue = e.value();
    } else {
      // User-thrown value - the thrown Slot is the exception's value
      E().coroExceptionValue = e.value();
    }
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

  // Save coroutine stack before restoring main
  if (exceptionHit) {
    hf->ForceState(CORO_DONE);
    E().frameStack_.clear();
    // The coroutine stack stays swapped-out (empty): keep the (stack, depth)
    // pair self-consistent so a late slice attempt on the finished frame is
    // readable as DONE, not as a double-run signature.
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
      hf->onComplete(resultCopy, true);
      hf->onComplete = nullptr;
    }
  } else if (E().frameDepth_ == 0) {
    if (!E().frameStack_.empty() && !E().frameStack_[0].slots.Empty()) {
      hf->result = std::move(E().frameStack_[0].slots.Back());
    }
    hf->ForceState(CORO_DONE);
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] slice-end DONE(depth0) hf=%p id=%llu resultType=%d\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)hf->result.Type());
    }
    E().frameStack_.clear();
    // The coroutine stack stays swapped-out (empty): keep the (stack, depth)
    // pair self-consistent so a late slice attempt on the finished frame is
    // readable as DONE, not as a double-run signature.
    hf->stackDepth = 0;
    // Same as the fault path: a completed frame never re-arms its wait slot,
    // so staged early wakes for it are dropped and unpinned.
    SweepEarlyWakes(hf);
    if (hf->onComplete) {
      GcGuard onCompleteGuard;
      Slot resultCopy = hf->result;
      hf->onComplete(resultCopy, false);
      hf->onComplete = nullptr;
    }
  } else {
    // Swap E().frameStack_ directly into hf->stack - avoids frame-by-frame copy
    // and redundant clear()+resize(32) that destroys+recreates 30 empty frames.
    E().frameStack_.swap(hf->stack);
    hf->stackDepth = E().frameDepth_;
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
    // Ensure hf->stack has pre-allocated capacity for next slice
    if (hf->stack.size() < 32) {
      hf->stack.resize(32);
    }
    // Persist exception handlers for continuation in next slice
    hf->exceptionHandlers = std::move(E().exceptionHandlers_);
    // Persist thrown value (bare rethrow) for continuation in next slice
    hf->thrownValue = std::move(E().thrownValue_);
    if (CoroTraceEnabled()) {
      std::fprintf(stderr, "[COROTRACE] slice-end hf=%p id=%llu state=%d depth=%zu\n", (void *)hf,
                   (unsigned long long)hf->logCoroId, (int)hf->state, hf->stackDepth);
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
      EnqueueRunnable(hf);
    }
    // Replay an early wake staged while this coroutine was still executing
    // the call that parked here (arm-then-park race): the wait slot is
    // observable now, so deliver through the normal path. Module waits match
    // by context identity; internal waits (null context) match by shape - a
    // coroutine holds exactly one wait slot, so a staged context-less wake
    // pairs with the context-less park.
    {
      bool hasStaged = false;
      void *stagedCtx = nullptr;
      {
        std::lock_guard<std::mutex> lk(earlyWakeMutex_);
        void *pendingCtx = hf->coroNativeContext;
        if (pendingCtx != nullptr && hf->coroNativeContextWrapped) {
          pendingCtx = static_cast<CoroNativeContextEntry *>(pendingCtx)->ctx;
        }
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
    const std::string &msg = E().coroExceptionMsg;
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
    // (SPEC 13.9.1 delivers the body's ORIGINAL exception from next(), and
    // the repeat-next rebuild reconstructs the same shape) and the MAIN
    // coroutine (its slice rethrow unwinds to Run(), whose uncaught report
    // renders the original throw shape from the slot - SPEC 18.1.6). Plain
    // sub-coroutines use the wrapped RuntimeError form in both runtimes
    // (uniform catch contract; the divergence issue's authoritative form).
    const Slot &rethrowValue = (E().coroExceptionValue.Type() == SlotException && (hf->isGenerator || hf == mainCoro_))
                                 ? E().coroExceptionValue
                                 : Slot::Void();
    RuntimeError rethrowed(fullMsg, caughtFilename, E().coroExceptionLineno, E().coroExceptionColStart,
                           E().coroExceptionColLen, rethrowValue);
    // Preserve the original Exception subclass name (e.g. SystemExit) so the
    // outer Run() can detect it and convert to a process exit instead of an
    // error report.
    if (!E().coroExceptionClassName.empty()) {
      rethrowed.setClassName(E().coroExceptionClassName);
    } else if (rethrowValue.Type() != SlotVoid && rethrowValue.Type() != SlotException) {
      // Raw user-thrown value: keep the value's own type name so the
      // top-level report never launders it into "RuntimeError"
      // (SPEC sec.18.1.6 row 3).
      rethrowed.setClassName(GetSlotTypeStr(rethrowValue));
    } else {
      // Root Exception instances throw with an empty class name; keep that so
      // the report renders the no-class-segment form (SPEC sec.18.1.6).
      rethrowed.setClassName("");
    }
    // Preserve extended attributes (e.g. SystemExit .code) so the outer Run()
    // can exit with the requested code instead of defaulting to 0.
    for (const auto &kv : E().coroExceptionExtAttrs) {
      rethrowed.setExtAttr(kv.first, kv.second);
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
        std::lock_guard<std::mutex> lock(sched_->mu);
        hasWaiter = !hf->resultWaiters.empty();
      } else {
        // Single-worker runtime: waitAny observers register here too
        // (single-threaded heap, no lock); counting their faulting target
        // as unobserved would fire a spurious deferred fatal at exit.
        hasWaiter = !hf->resultWaiters.empty();
      }
      if (!hasWaiter && !hf->scopeObserved.load(std::memory_order_acquire) && !hf->faultExemptUnobserved) {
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
      hf->faultExemptUnobserved = true;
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

void VM::ThrowCoroFault(HeapFrame *hf) {
  // Observing a faulted coroutine delivers it to the observer. The
  // unobserved-fault accounting is consumed only by the first observation
  // AND only when it was counted (faults that had waiters never
  // incremented; idempotent repeat observations must not drive the counter
  // negative - either drift could suppress the exit-fatal for a later
  // genuinely-unobserved fault).
  if (hf->faulted && hf->faultCountedUnobserved) {
    hf->faultCountedUnobserved = false;
    int prev = unobservedFaultCount_.fetch_sub(1, std::memory_order_acq_rel);
    if (prev <= 1) {
      unobservedFault_.store(false, std::memory_order_release);
    }
  }
  // Delivery latch: this fault has now reached an observer, so the unified
  // DONE bookkeeping must never (re)count it as unobserved - the consume
  // above clears the counted flag, and a later FinishCoro re-marking the
  // same frame would resurrect the deferred fatal after a caught fault.
  if (hf->faulted) {
    hf->faultExemptUnobserved = true;
  }
  // Cross-thread observers rethrow with the THROWER's recorded position: the
  // observer's own GetCurrentXxx() would blame the observation site instead
  // of the original throw point (error_lineno contract).
  const std::string &file = !hf->faultFilename.empty() ? hf->faultFilename : GetCurrentFileName();
  ssize_t line = hf->faultLineno != 0 ? hf->faultLineno : GetCurrentLineno();
  int colStart = hf->faultColStart != 0 ? hf->faultColStart : GetCurrentColStart();
  int colLen = hf->faultColLen;
  RuntimeError rethrow(hf->faultMessage, file, line, colStart, colLen);
  if (!hf->faultClassName.empty()) {
    rethrow.setClassName(hf->faultClassName);
  }
  // Preserve the typed extension attributes (SystemExit .code, socket
  // .errno, ...). Two record shapes exist: raw typed throws carry their
  // attrs in the frame's faultExtAttrs (persisted at slice-end; the value
  // slot stays Void), while slot-carrying throws keep them in the stored
  // ExceptionInfo - rebuild from whichever is present, exactly like the
  // generator fault delivery, so the observer can inspect them and a
  // rethrow reaching the top level exits with the requested code.
  if (hf->result.Type() == SlotException && hf->result.GetException() != nullptr) {
    for (const auto &attr : hf->result.GetException()->extAttrs) {
      rethrow.setExtAttr(attr.first, attr.second);
    }
  }
  for (const auto &attr : hf->faultExtAttrs) {
    rethrow.setExtAttr(attr.first, attr.second);
  }
  // Chain marker: only exempt (wait-cycle) faults carry the exemption
  // through the observation chain; normal faults keep their accounting.
  rethrow.setCoroFaultRedelivery(hf->faultExemptUnobserved);
  throw rethrow;
}

HeapFrame *VM::CoroHandleFromSlot(const Slot &slot) {
  if (slot.Tag() != Slot::kTagCoro || slot.GetPtr() == nullptr) {
    return nullptr;
  }
  return static_cast<HeapFrame *>(slot.GetPtr());
}

bool VM::ParseWaitTimeout(const SlotArgsView &args, std::chrono::steady_clock::time_point *outDeadline) {
  if (args.size() < 2) {
    return false;
  }
  const Slot &msSlot = args[args.size() - 1];
  if (!msSlot.IsInt()) {
    throw TypeError("timeout must be an int number of milliseconds", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const int64_t ms = msSlot.GetInt();
  if (ms < 0) {
    throw ValueError("timeout must be >= 0", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                     GetCurrentColLen());
  }
  *outDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  return true;
}

Slot VM::IntrinsicWaitAll(const SlotArgsView &args) {
  if (args.size() < 1 || args.size() > 2) {
    throw TypeError("waitAll(list[, timeoutMs]) requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const Slot &listSlot = args[0];
  if (!listSlot.IsObject() || listSlot.GetObject()->listData == nullptr) {
    throw TypeError("waitAll requires a list of coroutine handles", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  List *arr = listSlot.GetObject()->listData;
  // Pure-int lists store their elements in intElements with an empty
  // elements vector: without the flush the handle-validation loop below
  // never runs and int lists silently pass as empty handle lists
  // (waitAll returned [], waitAny misreported "requires a non-empty list").
  arr->FlushIntElements();
  std::vector<HeapFrame *> targets;
  targets.reserve(arr->elements.size());
  for (const auto &elem : arr->elements) {
    HeapFrame *hf = CoroHandleFromSlot(elem);
    if (hf == nullptr) {
      throw TypeError("waitAll list elements must be coroutine handles", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    targets.push_back(hf);
  }
  std::chrono::steady_clock::time_point deadline{};
  const bool hasDeadline = ParseWaitTimeout(args, &deadline);
  HeapFrame *selfCoro = E().currentCoro_;
  // Waiting on the running coroutine itself can never complete - reject
  // instead of pumping (or parking on) an unfinishable target forever.
  for (auto *hf : targets) {
    if (hf == selfCoro) {
      throw RuntimeError("waitAll target is the running coroutine", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
  }
  // Any non-main caller parks (same split as waitAny): the blocking drive
  // below would run inside the caller's slice, keeping the frame RUNNING -
  // un-observable by .wait in the single-worker runtime (false wait-cycle
  // refusal) - and touching the coordinator-only queues in the parallel
  // runtime.
  if (selfCoro != nullptr && selfCoro != mainCoro_) {
    return MultiTargetWorkerWait(MultiWaitMode::kAll, targets, hasDeadline ? &deadline : nullptr);
  }
  Object *resultObj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(resultObj));
  GcCollector::TempRootGuard resultObjGuard2(reinterpret_cast<GcHeader *>(resultObj));
  resultObj->className = "list";
  resultObj->classCodeIndex = 0;
  List *resultList = GcNew<List>();
  resultObj->listData = resultList;
  resultList->intMode = false;
  for (HeapFrame *hf : targets) {
    if (hf->state != CORO_DONE) {
      // Runs the scheduler (and the event loop) until this target completes.
      // A deadline expiry throws TimeoutError; a faulted target rethrows its
      // catchable fault (idempotent, same as .result). The waited
      // coroutines are never cancelled by a timeout.
      RunCoroUntilDone(hf, hasDeadline ? &deadline : nullptr);
    } else {
      // DONE fast path (or the re-dispatch after our park was woken): the
      // earlier MnWaitForResult registration's pin must go.
      ReleaseResultPin(E().currentCoro_, hf);
    }
    if (hf->faulted) {
      GcUnref(reinterpret_cast<GcHeader *>(resultObj));
      ThrowCoroFault(hf);
    }
    resultList->elements.push_back(hf->result);
  }
  Slot result = Slot::MakeObject(resultObj);
  GcUnref(reinterpret_cast<GcHeader *>(resultObj));
  return result;
}

Slot VM::MultiTargetWorkerWait(MultiWaitMode mode, const std::vector<HeapFrame *> &targets,
                               const std::chrono::steady_clock::time_point *deadline) {
  const bool isAny = (mode == MultiWaitMode::kAny);
  HeapFrame *self = E().currentCoro_;
  std::chrono::steady_clock::time_point deadlineLocal{};
  bool hasDeadline = deadline != nullptr;
  if (hasDeadline) {
    deadlineLocal = *deadline;
  }
  // Deregister this observer from every target (one lock acquisition; the
  // single-worker runtime has no scheduler mutex - heap mutations are
  // single-threaded there).
  auto deregisterAll = [&]() {
    if (sched_ != nullptr) {
      std::lock_guard<std::mutex> lock(sched_->mu);
      for (auto *hf : targets) {
        auto &w = hf->resultWaiters;
        w.erase(std::remove(w.begin(), w.end(), self), w.end());
      }
    } else {
      for (auto *hf : targets) {
        auto &w = hf->resultWaiters;
        w.erase(std::remove(w.begin(), w.end(), self), w.end());
      }
    }
  };
  // Dispose the park state at every exit path (return, timeout, fault
  // rethrow). The state must NOT die on the CoroParkedSignal unwind - it is
  // handed to the frame for the park and recovered at the next entry.
  auto disposeState = [&]() {
    if (self->waitAnyState == nullptr) {
      return;
    }
    auto *st = static_cast<WaitAnyParkState *>(self->waitAnyState);
    self->waitAnyState = nullptr;
    void *timer = nullptr;
    {
      std::lock_guard<std::mutex> lock(st->mu);
      st->dead = true;
      timer = st->timer;
      st->timer = nullptr;
    }
    if (timer != nullptr && eventLoop_ != nullptr) {
      LangEventLoopDelTimer(eventLoop_, timer);
    }
    delete st;
  };
  // Park-state recovery/creation. The state lives for the WHOLE call
  // (created before the first registration): the cancel injection and the
  // DONE bookkeeping tear it down even when the frame dies mid-loop
  // unparked, so no waiter entry outlives the frame. A resume of a parked
  // wait recovers the ORIGINAL deadline - the re-dispatched intrinsic
  // re-parsed the literal args into a fresh now+ms, and parking on that
  // would restart the timer forever (never expiring; same contract as the
  // wg timed wait). Registrations stay in place across the recovery:
  // dropping them before the re-scan would open a window where a faulting
  // target is accounted unobserved even though this observer was about to
  // observe it.
  if (self->waitAnyState != nullptr) {
    auto *st0 = static_cast<WaitAnyParkState *>(self->waitAnyState);
    void *oldTimer = nullptr;
    {
      std::lock_guard<std::mutex> lock(st0->mu);
      hasDeadline = st0->timed;
      deadlineLocal = st0->deadline;
      oldTimer = st0->timer;
      st0->timer = nullptr;
    }
    if (oldTimer != nullptr && eventLoop_ != nullptr) {
      LangEventLoopDelTimer(eventLoop_, oldTimer);
    }
  } else {
    auto *st = new WaitAnyParkState{this, self, nullptr, hasDeadline, deadlineLocal, targets, {}, false};
    self->waitAnyState = st;
  }
  for (;;) {
    MnEnterSafepointIfRequested();
    if (isAny) {
      // Completed-target scan (registration order decides ties: the first
      // completed target in argument order wins).
      for (size_t i = 0; i < targets.size(); ++i) {
        if (targets[i]->state == CORO_DONE) {
          deregisterAll();
          disposeState();
          return Slot::Int(static_cast<int64_t>(i));
        }
      }
    } else {
      // Sequential-contract scan: the original blocking drive completed
      // targets in argument order and rechecked each one's fault before
      // driving the next. The prefix scan mirrors that: the first DONE
      // target that faulted (with every predecessor completed) rethrows;
      // a not-yet-DONE target gates its successors' faults exactly like
      // the sequential drive.
      size_t donePrefix = 0;
      for (; donePrefix < targets.size(); ++donePrefix) {
        HeapFrame *hf = targets[donePrefix];
        if (hf->state != CORO_DONE) {
          break;
        }
        if (hf->faulted) {
          deregisterAll();
          disposeState();
          ThrowCoroFault(hf);
          return Slot::Void();
        }
      }
      if (donePrefix == targets.size()) {
        deregisterAll();
        disposeState();
        // Results in argument order (same tail as the main-path waitAll).
        Object *resultObj = GcNew<Object>();
        GcRef(reinterpret_cast<GcHeader *>(resultObj));
        GcCollector::TempRootGuard resultObjGuard(reinterpret_cast<GcHeader *>(resultObj));
        resultObj->className = "list";
        resultObj->classCodeIndex = 0;
        List *resultList = GcNew<List>();
        resultObj->listData = resultList;
        resultList->intMode = false;
        for (HeapFrame *hf : targets) {
          resultList->elements.push_back(hf->result);
        }
        Slot result = Slot::MakeObject(resultObj);
        GcUnref(reinterpret_cast<GcHeader *>(resultObj));
        return result;
      }
    }
    if (hasDeadline && std::chrono::steady_clock::now() >= deadlineLocal) {
      deregisterAll();
      disposeState();
      throw TimeoutError(isAny ? "waitAny timed out" : "waitAll timed out", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    // Registration refresh: remove + re-add under one lock so the
    // registration is continuous across iterations. A target completing
    // right after the unlock sees a registered waiter (no unobserved-fault
    // accounting) and its completion is caught by the next loop's scan.
    {
      if (sched_ != nullptr) {
        std::lock_guard<std::mutex> lock(sched_->mu);
        for (auto *hf : targets) {
          auto &w = hf->resultWaiters;
          w.erase(std::remove(w.begin(), w.end(), self), w.end());
          if (hf->state != CORO_DONE) {
            w.push_back(self);
          }
        }
      } else {
        for (auto *hf : targets) {
          auto &w = hf->resultWaiters;
          w.erase(std::remove(w.begin(), w.end(), self), w.end());
          if (hf->state != CORO_DONE) {
            w.push_back(self);
          }
        }
      }
    }
    // Assist-pull (parallel runtime only): give runnable targets one slice
    // on this worker so a target no popper picks up still progresses. In
    // the single-worker runtime the observer PARKS instead - the rotation
    // (main's readyQueue_ round-robin) drives the targets. A fault in the
    // assisted slice is contained on the handle (ambient drive markers -
    // the observer reads it at .result, the waitAny contract); re-enqueue
    // an unqueued suspended target after the slice or it strands with no
    // runner.
    for (size_t i = 0; mnParallel_ && i < targets.size(); ++i) {
      HeapFrame *hf = targets[i];
      if (hf->state != CORO_READY && hf->state != CORO_SUSPENDED) {
        continue;
      }
      if (MnPullIfQueued(hf) || (hf->state == CORO_SUSPENDED && MnCoroUnqueued(hf))) {
        RunCoroSlice(hf, StressSliceSize());
        if (hf->state == CORO_DONE) {
          FinishCoro(hf);
        } else if (hf->state == CORO_SUSPENDED && MnCoroUnqueued(hf)) {
          EnqueueRunnable(hf);
        }
      }
    }
    bool progressed = false;
    if (isAny) {
      for (auto *hf : targets) {
        if (hf->state == CORO_DONE) {
          progressed = true;
          break;
        }
      }
    } else {
      progressed = true;
      for (auto *hf : targets) {
        if (hf->state != CORO_DONE) {
          progressed = false;
          break;
        }
      }
    }
    if (progressed) {
      continue;
    }
    // Arm the deadline timer BEFORE the park: the wake may arrive the
    // instant WAITING publishes, and a timer armed after a missed wake
    // would strand the waiter. Floor at 1ms - a sub-millisecond remainder
    // would truncate to 0 and arm nothing.
    if (hasDeadline && eventLoop_ != nullptr) {
      auto remainingMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadlineLocal - std::chrono::steady_clock::now()).count();
      if (remainingMs <= 0) {
        deregisterAll();
        disposeState();
        throw TimeoutError(isAny ? "waitAny timed out" : "waitAll timed out", GetCurrentFileName(), GetCurrentLineno(),
                           GetCurrentColStart(), GetCurrentColLen());
      }
      auto *st = static_cast<WaitAnyParkState *>(self->waitAnyState);
      st->timer =
        LangEventLoopAddTimer(eventLoop_, static_cast<uint32_t>(std::max<int64_t>(remainingMs, 1)), WaitAnyTimerCb, st);
    }
    MnParkForResult(self);
  }
}

Slot VM::IntrinsicWaitAny(const SlotArgsView &args) {
  if (args.size() < 1 || args.size() > 2) {
    throw TypeError("waitAny(list[, timeoutMs]) requires 1 or 2 arguments", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const Slot &listSlot = args[0];
  if (!listSlot.IsObject() || listSlot.GetObject()->listData == nullptr) {
    throw TypeError("waitAny requires a list of coroutine handles", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  List *arr = listSlot.GetObject()->listData;
  // Same intMode blindness as waitAll: flush so pure-int lists reach the
  // handle validation instead of degrading to an empty target list.
  arr->FlushIntElements();
  std::vector<HeapFrame *> targets;
  targets.reserve(arr->elements.size());
  for (const auto &elem : arr->elements) {
    HeapFrame *hf = CoroHandleFromSlot(elem);
    if (hf == nullptr) {
      throw TypeError("waitAny list elements must be coroutine handles", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    targets.push_back(hf);
  }
  if (targets.empty()) {
    throw ValueError("waitAny requires a non-empty list", GetCurrentFileName(), GetCurrentLineno(),
                     GetCurrentColStart(), GetCurrentColLen());
  }
  std::chrono::steady_clock::time_point deadline{};
  const bool hasDeadline = ParseWaitTimeout(args, &deadline);
  HeapFrame *selfCoro = E().currentCoro_;
  // Waiting on the running coroutine itself can never complete - reject
  // instead of pumping siblings forever and reporting a generic deadlock.
  for (auto *hf : targets) {
    if (hf == selfCoro) {
      throw RuntimeError("waitAny target is the running coroutine", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
  }
  // Any non-main caller parks: the pump below blocks the caller's slice
  // inside a native frame, which makes the observer un-observable (a
  // concurrent .wait on it hits the running-frame refusal) and, in the
  // parallel runtime, races the coordinator-only readyQueue_. The park is
  // the same multi-target result-wait for both runtimes - the single-worker
  // rotation drives the targets and their completion wakes the observer.
  if (selfCoro != nullptr && selfCoro != mainCoro_) {
    return MultiTargetWorkerWait(MultiWaitMode::kAny, targets, hasDeadline ? &deadline : nullptr);
  }
  for (;;) {
    if (mnParallel_) {
      MnEnterSafepointIfRequested();
    }
    DrainPendingWakes();
    // Registration order decides ties: the first completed target wins.
    for (size_t i = 0; i < targets.size(); ++i) {
      if (targets[i]->state == CORO_DONE) {
        return Slot::Int(static_cast<int64_t>(i));
      }
    }
    bool anyWaiting = false;
    for (HeapFrame *hf : targets) {
      if (hf->state == CORO_WAITING) {
        anyWaiting = true;
        break;
      }
    }
    bool pumped = false;
    const int64_t nowMs =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
    for (size_t ri = 0; ri < readyQueue_.size();) {
      HeapFrame *other = readyQueue_[ri];
      if (other == selfCoro) {
        ++ri;
        continue;
      }
      if (other->state == CORO_DONE) {
        // Unified DONE bookkeeping (FinishCoro is idempotent - a frame the
        // worker pop path already finished is a no-op here), then drop the
        // stale queue entry.
        FinishCoro(other);
        readyQueue_[ri] = readyQueue_.back();
        readyQueue_.pop_back();
        continue;
      }
      // A mid-park-teardown frame (stack still live in the parking
      // thread's executor, a waker may already have flipped it READY) is
      // not dispatchable by state: the in-slice claim would succeed
      // against the woken state and enter with an empty stack. A WAITED
      // target is always driven (same contract as RunCoroUntilDone driving
      // its target - the observer explicitly waits on it, the yield-park
      // freeze would deadlock the very wait that holds the handle);
      // bystander frames respect the rotation freeze (SPEC 13.8) with the
      // same valve and blocked-target lift as the round-robin pump.
      bool isTarget = false;
      for (auto *hf : targets) {
        if (hf == other) {
          isTarget = true;
          break;
        }
      }
      bool dispatchable = other->state == CORO_READY && !other->parkTeardown.load(std::memory_order_seq_cst);
      if (!dispatchable && other->state == CORO_SUSPENDED) {
        dispatchable = isTarget || !other->yieldParked || anyWaiting ||
                       other->refcount.load(std::memory_order_acquire) == 1 ||
                       nowMs - other->yieldParkedAtMs >= kYieldParkFreezeMs;
      }
      if (dispatchable) {
        RunCoroSlice(other, StressSliceSize());
        pumped = true;
      }
      ++ri;
    }
    // Real progress marker for the sysmon's quiescent-pump check: a round
    // that ran sibling slices must reset the streak (the heartbeat alone is
    // re-fed by the blocking pump's kick cycle without any coroutine having
    // run).
    if (pumped && sysmonActive_) {
      sysmon_.NoteProgress();
    }
    if (anyWaiting) {
      if (blockingPumpFunc_ != nullptr) {
        blockingPumpFunc_(blockingPumpCtx_);
        pumped = true;
      }
      if (eventLoop_ != nullptr) {
        LangEventLoopProcessPosts(eventLoop_);
        LangEventLoopFireExpiredTimers(eventLoop_);
        pumped = true;
      }
    }
    if (hasDeadline && std::chrono::steady_clock::now() >= deadline) {
      throw TimeoutError("waitAny timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    if (!pumped) {
      // No runnable sibling and nothing to pump: the remaining targets can
      // only be waiting on I/O that nothing drives (or the caller spun from
      // the main coroutine with no siblings at all). Waiting targets still
      // have pending I/O driven by their own parked slices - if nothing is
      // runnable and nothing is waiting on driven I/O, this is a deadlock -
      // except in the parallel runtime, where alive targets progress on
      // worker threads: block on the event loop with a bounded kick timer
      // (mirror the RunCoroUntilDone main branch) and re-scan on every
      // kick, instead of spinning a 2ms cv wait that also delays GC
      // safepoint arrival (main never enters the barrier from here).
      bool anyAlive = false;
      for (HeapFrame *hf : targets) {
        if (hf->state != CORO_DONE) {
          anyAlive = true;
          break;
        }
      }
      if (anyAlive && !anyWaiting) {
        if (mnParallel_ && sched_ != nullptr) {
          if (eventLoop_ != nullptr) {
            // Quiescent-pump tracking (sysmon watchdog): evaluated BEFORE
            // any kick/deadline timer is armed - those are poll timers, not
            // real wakeups. This path runs only when nothing was pumped
            // this round, so quiescence is just the nothing-armed check.
            sysmon_.PumpEntry(!lang::HasWatchers(eventLoop_));
            void *deadlineTimer = nullptr;
            // Parallel runtime: worker-side progress must be re-checked at
            // bounded latency even with a deadline armed - the kick timer
            // stops the loop so the loop top re-scans.
            void *parallelKickTimer = LangEventLoopAddTimer(
              eventLoop_, 25,
              [](void *ctx, int, uint32_t) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
            if (hasDeadline) {
              auto remainingMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now())
                  .count();
              if (remainingMs > 0) {
                deadlineTimer = LangEventLoopAddTimer(
                  eventLoop_, static_cast<uint32_t>(std::max<int64_t>(remainingMs, 1)),
                  [](void *ctx, int, uint32_t) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); },
                  eventLoop_);
              }
            }
            // Block only when a wakeup is guaranteed (the kick timer armed;
            // an AddTimer failure would otherwise wedge the wait with no
            // wakeup at all - same guard as the RunCoroUntilDone pump).
            if (deadlineTimer != nullptr || parallelKickTimer != nullptr) {
              lang::RunEventLoop(eventLoop_);
            }
            sysmon_.PumpExit();
            if (deadlineTimer != nullptr) {
              LangEventLoopDelTimer(eventLoop_, deadlineTimer);
            }
            if (parallelKickTimer != nullptr) {
              LangEventLoopDelTimer(eventLoop_, parallelKickTimer);
            }
            // Recovery sweep: drain completions that landed while the loop
            // was exiting (same contract as the RunCoroUntilDone pump).
            LangEventLoopProcessPosts(eventLoop_);
            LangEventLoopFireExpiredTimers(eventLoop_);
          } else {
            std::unique_lock<std::mutex> lock(sched_->mu);
            sched_->cv.wait_for(lock, std::chrono::milliseconds(2),
                                [this] { return !sched_->AllQueuesEmpty() || sched_->gcRequested; });
          }
          continue;
        }
        throw RuntimeError("waitAny deadlock: no runnable coroutine can complete the targets", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
      }
    }
  }
}

Slot VM::HandleCoroMethod(HeapFrame *hf, const std::string &method, const SlotArgsView &args) {
  if (method == "cancel") {
    if (!args.empty()) {
      throw TypeError("cancel() takes no arguments", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                      GetCurrentColLen());
    }
    if (hf->state == CORO_DONE) {
      return Slot::Bool(false);
    }
    hf->cancelRequested.store(true, std::memory_order_release);
    if (hf->state == CORO_WAITING) {
      // Force-wake: cancellation is not an I/O completion, so the wakeup
      // must bypass CoroUnblock's matching-pending-wait contract (a
      // cleanup-parked wait - e.g. sleep - would reject a null-context
      // wakeup and the cancellation would never be delivered).
      CoroForceWake(hf);
    }
    return Slot::Bool(true);
  }
  if (method != "wait") {
    throw AttributeError("coroutine has no method '" + method + "'", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
  }
  if (args.size() > 1) {
    throw TypeError("wait([timeoutMs]) takes at most 1 argument", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  std::chrono::steady_clock::time_point deadline{};
  bool hasDeadline = false;
  if (args.size() == 1) {
    const Slot &msSlot = args[0];
    if (!msSlot.IsInt()) {
      throw TypeError("timeout must be an int number of milliseconds", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
    }
    const int64_t ms = msSlot.GetInt();
    if (ms < 0) {
      throw ValueError("timeout must be >= 0", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                       GetCurrentColLen());
    }
    deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    hasDeadline = true;
  }
  Slot result;
  if (hf->state != CORO_DONE) {
    // Bounded .result: drives the scheduler (and event loop) until this
    // coroutine completes or the deadline passes. On timeout the coroutine
    // keeps running in the queue; a later .result/wait still works.
    RunCoroUntilDone(hf, hasDeadline ? &deadline : nullptr);
  } else {
    // DONE fast path (or the re-dispatch after our park was woken by the
    // completion): release the observer pin the earlier MnWaitForResult
    // registration took - RunCoroUntilDone's own exit paths never ran.
    ReleaseResultPin(E().currentCoro_, hf);
  }
  if (hf->faulted) {
    ThrowCoroFault(hf);
  }
  result = hf->result;
  return result;
}

void VM::ThrowGeneratorFault(HeapFrame *hf) {
  // SPEC 13.9.1: the generator body's uncaught exception rethrows from every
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
  throw rethrow;
}

bool VM::IsGeneratorObject(const Slot &slot) {
  if (slot.Type() != SlotObject || slot.GetPtr() == nullptr) {
    return false;
  }
  return static_cast<Object *>(slot.GetPtr())->generatorHf != nullptr;
}

Slot VM::MakeGeneratorFromCall(size_t codeIndex, Object *moduleObject, Upvalue **upvalues, Object *selfObj,
                               std::vector<Slot> &&callArgs) {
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

  hf->ForceState(CORO_SUSPENDED);  // Not runnable by the scheduler until next()
  hf->isGenerator = true;
  hf->stack.push_back(std::move(root));
  hf->stack.push_back(std::move(funcFrame));
  hf->stack.resize(32);
  hf->stackDepth = 2;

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
  try {
    hf->generatorYielded = false;
    while (true) {
      if (sysmonActive_) {
        sysmon_.Heartbeat();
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
        if (blockingPumpFunc_) {
          blockingPumpFunc_(blockingPumpCtx_);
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
    throw;
  }
  E().currentCoro_ = savedCoro;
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
  Iterator *it = CreateIterator(IteratorGenerator, reinterpret_cast<GcHeader *>(genObj->generatorHf));
  GcRef(reinterpret_cast<GcHeader *>(it));
  Slot result = Slot::MakeIterator(it);
  GcUnref(reinterpret_cast<GcHeader *>(it));
  return result;
}

bool VM::JitTickShouldYield() {
  // SysMon dispatch tick: compiled traces bypass the interpreter loops, so
  // the back-edge tick is the trace executor's liveness proof (the retake
  // scan must not mistake a computing trace for a native call).
  E().dispatchTick.fetch_add(1, std::memory_order_relaxed);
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

// Pool-exec drive: the coordinator (single worker) or the scheduler workers
// (parallel) advance the target; this thread parks on the scheduler cv and
// arrives at GC safepoints while it waits. Deliberately free of every
// coordinator-only structure - no readyQueue_ scan, no pending-wake drain, no
// event-loop pump. The 1ms cv poll bounds wakeup latency for DONE detection
// (FinishCoro's notifies target the coordinator/workers, not this thread).
// Merge pool-exec-submitted coroutines into the coordinator's readyQueue_.
// Runs on the coordinator thread only (drive-loop top, every slice boundary);
// the mailbox itself is mutex-guarded because submitters are non-executor
// threads (the lock is taken even when empty: the emptiness check must not
// race a concurrent submit). Each entry already carries its readyQueue_
// ownership GcRef.
void VM::DrainExternalSubmits() {
  std::vector<HeapFrame *> incoming;
  {
    std::lock_guard<std::mutex> lock(externalSubmitMutex_);
    if (externalSubmitCoros_.empty()) {
      return;
    }
    incoming.swap(externalSubmitCoros_);
  }
  for (auto *h : incoming) {
    readyQueue_.push_back(h);
  }
}

Slot VM::PoolThreadWaitDone(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline) {
  for (;;) {
    MnEnterSafepointIfRequested();
    if (hf->state == CORO_DONE) {
      // Acquire-side fence: order the runner's result writes before the read.
      while (!MnIsDone(hf)) {
        std::this_thread::yield();
      }
      if (hf->faulted) {
        ThrowCoroFault(hf);
      }
      return hf->result;
    }
    if (deadline != nullptr && std::chrono::steady_clock::now() >= *deadline) {
      throw TimeoutError("wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                         GetCurrentColLen());
    }
    std::unique_lock<std::mutex> lock(sched_->mu);
    sched_->cv.wait_for(lock, std::chrono::milliseconds(1),
                        [this, hf] { return hf->state == CORO_DONE || sched_->shutdown; });
    if (sched_->shutdown && hf->state != CORO_DONE) {
      throw RuntimeError("VM is shutting down before the coroutine completed", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
  }
}

Slot VM::RunCoroUntilDone(HeapFrame *hf, const std::chrono::steady_clock::time_point *deadline) {
  if (CoroTraceEnabled()) {
    std::fprintf(stderr, "[COROTRACE] rud enter hf=%p state=%d par=%d\n", (void *)hf, (int)hf->state, (int)mnParallel_);
  }
  if (hf->state == CORO_DONE) {
    // Acquire-side fence: order the worker's result writes before the read.
    while (!MnIsDone(hf)) {
      std::this_thread::yield();
    }
    // Parallel runtime: the observer resumes mid-slice (its module-root vars
    // copy was refreshed only at the last slice start), so pull the current
    // attribute values before it reads globals after this wait.
    if (mnParallel_ && E().currentCoro_ != nullptr) {
      SyncModuleRootFromAttrs(E().currentCoro_, "until-done-early", true);
    }
    // Same idempotent-rethrow rule as the .result attribute path: a faulted
    // coroutine never yields its raw stored exception value as a result.
    if (hf->faulted) {
      ReleaseResultPin(E().currentCoro_, hf);
      ThrowCoroFault(hf);
    }
    ReleaseResultPin(E().currentCoro_, hf);
    return hf->result;
  }
  // A running coroutine must not wait on itself: RunCoroSlice would
  // re-enter an already-running frame and swap its live stack out
  // mid-execution (self-referential .result through an attribute),
  // corrupting both stacks. Surface it as a catchable error instead.
  if (hf == E().currentCoro_) {
    throw RuntimeError("coroutine cannot observe its own result while running", GetCurrentFileName(),
                       GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  // Single-worker runtime: a RUNNING frame that is not the current
  // coroutine can only be an ancestor of this nested pump (blocked
  // mid-slice inside its own observation of us). Waiting on it is a wait
  // cycle - without this check the nested RunCoroSlice would hit the
  // double-run guard and abort the process.
  if (!mnParallel_ && hf->state == CORO_RUNNING) {
    RuntimeError cycleError("coroutine wait cycle detected: coroutines are waiting on each other", GetCurrentFileName(),
                            GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    cycleError.setCoroFaultRedelivery(true);
    throw cycleError;
  }
  // Non-executor drive (pool-exec member): the assist branch below parks via
  // the caller's currentCoro_ (which a pool thread does not have), and the
  // nested path is the coordinator's pump (readyQueue_ iteration, pending-
  // wake drain, the blocking event-loop pump) - coordinator-only territory
  // a pool thread must never touch. The target was enqueued on the scheduler
  // queue (parallel) or readyQueue_ (single worker) by its creator, so the
  // coordinator/workers advance it; park and wait.
  if (E().schedWorkerId < 0) {
    return PoolThreadWaitDone(hf, deadline);
  }
  // Nested-pump native stack accounting: every re-entrant wait drive pins
  // RunCoroUntilDone + RunCoroSlice native frames (tens of KB per level), and
  // a chain of `co X(); X.wait()` recursed natively with no cap - ~91 levels
  // exhausted the 8MB main stack and died on the guard page (silent
  // SIGBUS/SIGILL with empty forensics, the dump writer itself faulting).
  // Throw a catchable RuntimeError BEFORE pinning more frames, at a depth
  // whose stack cost is bounded well under the thread stack budget; the
  // parked-chain guard (resultPinFor hops) never sees this recursion because
  // local slicing does not park.
  if (static_cast<size_t>(E().nestedDriveDepth_) >= maxWaitDriveDepth_) {
    throw RuntimeError("coroutine wait chain too deep (native stack budget " + std::to_string(maxWaitDriveDepth_) +
                         " nested pumps; tune AL_CO_WAIT_CHAIN_DEPTH)",
                       GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  ++E().nestedDriveDepth_;
  struct DriveDepthGuard {
    int &d;
    ~DriveDepthGuard() { --d; }
  } driveDepthGuard{E().nestedDriveDepth_};
  // Parallel runtime, worker caller: assist the target - run its slices on
  // this worker (nested-pump semantics, same as the legacy coordinating loop)
  // until it completes; park self ONLY when the target is blocked on I/O or
  // owned by another worker. RunFunctionToCompletion (http handler children)
  // depends on this pump running the target to completion on the calling
  // thread. Main-thread callers (currentCoro_ == null or main itself) use the
  // same assist loop below - only the main thread pumps the event loop.
  if (mnParallel_ && E().currentCoro_ != nullptr && E().currentCoro_ != mainCoro_) {
    // The drive target lives in a C++ local across safepoint arrivals (the
    // pull below removes it from every queue and no registry holds it
    // between slices): register it for the duration of the drive so the
    // collector traces it (the sweep frees unmarked frames regardless of
    // refcount). On every exit path the drive also owns the target's DONE
    // bookkeeping when it completed here (worker pop did not see it), and a
    // non-DONE unqueued SUSPENDED target must be re-enqueued or it strands
    // with no runner. RAII so timeout/fault rethrows cannot skip either.
    struct AssistDriveGuard {
      VM *vm;
      HeapFrame *hf;
      AssistDriveGuard(VM *v, HeapFrame *h) : vm(v), hf(h) {
        if (vm->sched_ != nullptr) {
          std::lock_guard<std::mutex> lock(vm->sched_->mu);
          vm->sched_->inFlightDrives_.push_back(hf);
        }
      }
      ~AssistDriveGuard() {
        if (vm->sched_ == nullptr) {
          return;
        }
        {
          std::lock_guard<std::mutex> lock(vm->sched_->mu);
          auto &v = vm->sched_->inFlightDrives_;
          v.erase(std::remove(v.begin(), v.end(), hf), v.end());
        }
        if (hf->state == CORO_DONE) {
          vm->FinishCoro(hf);
        } else if (hf->state == CORO_SUSPENDED && vm->MnCoroUnqueued(hf)) {
          vm->EnqueueRunnable(hf);
        }
      }
    } assistDrive(this, hf);
    while (hf->state != CORO_DONE) {
      if (deadline != nullptr && std::chrono::steady_clock::now() >= *deadline) {
        AbandonResultWait(E().currentCoro_, hf);
        throw TimeoutError("wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
      }
      if (hf->state == CORO_WAITING || hf->state == CORO_RUNNING) {
        // Target blocked on I/O or owned by another worker: park self until
        // its completion wakes us. The RUNNING case must park too - without
        // it two coroutines mutually observing each other's .result spin
        // forever (each sees the other RUNNING) and never reach the
        // resultPinFor cycle detection inside MnWaitForResult.
        MnWaitForResult(hf, deadline);
        continue;
      }
      if (MnPullIfQueued(hf)) {
        // We pulled its queue entry: run a slice locally (affinity:
        // lastRunner is refreshed below). The in-slice claim inside
        // RunCoroSlice arbitrates if another runner got there first.
        SliceFaultClassifyGuard classifyGuard(E(), hf, E().sliceNoObserver_);
        RunCoroSlice(hf, StressSliceSize());
      } else if (hf->state == CORO_READY || hf->state == CORO_SUSPENDED) {
        // Not queued and not done: either we just sliced it (SUSPENDED) or
        // another worker owns it (RUNNING). Re-slice unqueued SUSPENDED
        // targets immediately; a concurrent runner of the same target is
        // decided by RunCoroSlice's claim, not here.
        if (hf->state == CORO_SUSPENDED && MnCoroUnqueued(hf)) {
          SliceFaultClassifyGuard classifyGuard(E(), hf, E().sliceNoObserver_);
          RunCoroSlice(hf, StressSliceSize());
        } else {
          MnWaitForResult(hf, deadline);
        }
      }
      if (hf->state != CORO_DONE && mnParallel_) {
        MnEnterSafepointIfRequested();
      }
    }
    // Acquire-side fence: order the worker's result writes before the read.
    while (!MnIsDone(hf)) {
      std::this_thread::yield();
    }
    if (hf->faulted) {
      ReleaseResultPin(E().currentCoro_, hf);
      ThrowCoroFault(hf);
    }
    ReleaseResultPin(E().currentCoro_, hf);
    return hf->result;
  }
  // Nested RunCoroUntilDone (e.g. coroutine .result accessed inside a native
  // call) runs other coroutines via RunCoroSlice, which leaves E().currentCoro_
  // pointing at the last-run coroutine (or null). Restore the caller's
  // coroutine context on every exit path so subsequent native calls observe
  // the correct heapFrame and CoroBlock can yield properly.
  HeapFrame *savedCoro = E().currentCoro_;
  int stallCount = 0;
  try {
    while (hf->state != CORO_DONE) {
      if (deadline != nullptr && std::chrono::steady_clock::now() >= *deadline) {
        AbandonResultWait(E().currentCoro_, hf);
        throw TimeoutError("wait timed out", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                           GetCurrentColLen());
      }
      if (sysmonActive_) {
        sysmon_.Heartbeat();
      }
      MnEnterSafepointIfRequested();
      DrainPendingWakes();
      DrainExternalSubmits();
      int totalInsts = 0;
      LOG_V << "RunCoroUntilDone: loop top hf=" << (void *)hf << " state=" << CoroStateStr(hf->state)
            << " readyQueue=" << (int)readyQueue_.size();
      // Parallel runtime: a coroutine owned by the scheduler queue is being
      // executed by workers - do not double-run it here. The main thread
      // still runs its OWN coroutines (mainCoro + main-thread ephemerals);
      // for those the in-slice claim inside RunCoroSlice arbitrates against
      // any concurrent assist-loop runner - exactly one owner per slice.
      if (!mnParallel_ || !hf->schedOwned) {
        if (CoroTraceEnabled()) {
          std::fprintf(stderr, "[COROTRACE] rud-nested hf=%p id=%llu drive=%p tid=%s\n", (void *)hf,
                       (unsigned long long)hf->logCoroId, (void *)hf, GetTidStr().c_str());
        }
        SliceFaultClassifyGuard classifyGuard(E(), hf, E().sliceNoObserver_);
        totalInsts += RunCoroSlice(hf, StressSliceSize());
      }
      if (hf->state == CORO_DONE) {
        // The result is already available - return it immediately instead of
        // falling through to the I/O-wait branch below. When a function returns
        // exactly at the slice yield budget boundary, RunCoroSlice leaves only
        // the root frame and saves the coroutine as SUSPENDED; the next slice
        // pops the root frame (0 instructions) and completes it. Without this
        // early exit the loop kept going, and with totalInsts==0 plus another
        // coroutine WAITING (e.g. a client http.get whose response this handler
        // is about to produce) it blocked in lang::RunEventLoop until an
        // unrelated timeout event fired, stalling the whole request.
        break;
      }
      // Cooperative rotation contract (SPEC 13.8): a coroutine parked by its
      // own bare `yield` stays frozen out of the rotation while its handle is
      // held, so the parked-at-yield observation ("suspended") is
      // deterministic on every platform and under stress preemption. The
      // queue owns exactly one reference: refcount == 1 means every user
      // handle was dropped - a fire-and-forget worker whose progress depends
      // on the rotation, or an abandoned coroutine reclaimable only by
      // running to completion - and both rotate normally. Held handles keep
      // the coroutine frozen until .result/wait drives it; the
      // kYieldParkFreezeMs valve bounds the freeze for handles that are
      // never observed.
      const bool pumpTargetBlocked = (hf->state == CORO_WAITING);
      const int64_t nowMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count();
      for (size_t ri = 0; ri < readyQueue_.size();) {
        auto *other = readyQueue_[ri];
        if (other == hf) {
          ++ri;
          continue;
        }
        // A mid-park-teardown frame (stack still live in the parking
        // thread's executor, a waker may already have flipped it READY) is
        // not dispatchable by state: the in-slice claim would succeed
        // against the woken state and enter with an empty stack. Its
        // teardown flush re-enqueues it once the stack is saved.
        bool dispatchable = (other->state == CORO_READY && !other->parkTeardown.load(std::memory_order_seq_cst)) ||
                            (other->state == CORO_SUSPENDED && (!other->yieldParked || pumpTargetBlocked ||
                                                                other->refcount.load(std::memory_order_acquire) == 1 ||
                                                                nowMs - other->yieldParkedAtMs >= kYieldParkFreezeMs));
        if (dispatchable) {
          LOG_V << "RunCoroUntilDone: round-robin run other hf=" << (void *)other
                << " (state=" << CoroStateStr(other->state) << ")";
          if (CoroTraceEnabled()) {
            std::fprintf(stderr, "[COROTRACE] rud-roundrobin other=%p id=%llu drive=%p tid=%s\n", (void *)other,
                         (unsigned long long)other->logCoroId, (void *)E().observerDriveTarget_, GetTidStr().c_str());
          }
          // The in-slice claim inside RunCoroSlice arbitrates against worker
          // runners of the same frame (stale dual-queue entries included).
          totalInsts += RunCoroSlice(other, StressSliceSize());
          ++ri;
        } else if (other->state == CORO_DONE) {
          // Legacy DONE cleanup (readyQueue_-owned coroutines): the unified
          // DONE bookkeeping (teardowns, waiter wake, ownership unref) -
          // FinishCoro is idempotent, so a frame the worker pop path or an
          // assist drive already finished is a no-op here.
          FinishCoro(other);
          readyQueue_[ri] = readyQueue_.back();
          readyQueue_.pop_back();
        } else {
          ++ri;
        }
      }
      // A slice driven by this sweep may have woken a frame that the sweep
      // already passed (FinishCoro flips a result waiter READY; the
      // swap-remove DONE cleanup also reorders the queue). Re-sweep once
      // before considering the blocking pump: without this, the pump swallows
      // the wait target's own wakeup event and the woken READY frame sits
      // undriven while the target resumes and observes it mid-state
      // (undriven waitAll worker, deterministic on slow pump platforms).
      bool resweep = false;
      for (size_t ri = 0; ri < readyQueue_.size(); ++ri) {
        auto *other = readyQueue_[ri];
        if (other == hf || other == nullptr) {
          continue;
        }
        if ((other->state == CORO_READY && !other->parkTeardown.load(std::memory_order_seq_cst))) {
          resweep = true;
          break;
        }
      }
      if (resweep) {
        continue;
      }
      // Real progress marker for the sysmon's quiescent-pump check: a round
      // that ran instructions must reset the streak (the heartbeat alone is
      // re-fed by the blocking pump's kick cycle without any coroutine
      // having run).
      if (totalInsts > 0 && sysmonActive_) {
        sysmon_.NoteProgress();
      }
      // Detect I/O-wait: any coroutine yielded via CoroBlock - call blocking pump
      // Must check ALL coroutines, not just hf - child coroutines doing I/O may be
      // CORO_WAITING while hf itself is running/suspended waiting for child's .result
      bool anyWaiting = (hf->state == CORO_WAITING);
      for (size_t ri = 0; ri < readyQueue_.size(); ++ri) {
        if (readyQueue_[ri]->state == CORO_WAITING) {
          anyWaiting = true;
          break;
        }
      }
      if (!anyWaiting) {
        // Scheduler-owned coroutines parked on timers/native I/O never enter
        // the observer's readyQueue_; without the registry check the blocking
        // pump below is skipped and their wakeups are never delivered.
        anyWaiting = HasParkedNativeCoroWaiting();
      }
      LOG_V << "RunCoroUntilDone: hf state=" << CoroStateStr(hf->state) << " totalInsts=" << totalInsts
            << " anyWaiting=" << (int)anyWaiting;
      if (anyWaiting) {
        // Net module's pump (if registered) - runs hloop_run for network I/O
        if (blockingPumpFunc_) {
          LOG_D << "RunCoroUntilDone: calling net blockingPumpFunc_" << CoroTag();
          blockingPumpFunc_(blockingPumpCtx_);
          LOG_D << "RunCoroUntilDone: returned from net blockingPumpFunc_" << CoroTag();
        }
        // lang::EventLoop pump - only if still needed after net pump
        // Net pump may have already unblocked all coroutines, so re-check
        bool stillWaiting = (hf->state == CORO_WAITING);
        if (!stillWaiting) {
          for (size_t ri = 0; ri < readyQueue_.size(); ++ri) {
            if (readyQueue_[ri]->state == CORO_WAITING) {
              stillWaiting = true;
              break;
            }
          }
        }
        if (!stillWaiting) {
          // Same registry fallback as the anyWaiting scan above: the net pump
          // cannot deliver timer/post completions, so a scheduler-owned parked
          // coroutine is still waiting no matter what it just pumped.
          stillWaiting = HasParkedNativeCoroWaiting();
        }
        LOG_D << "RunCoroUntilDone: after net pump stillWaiting=" << (int)stillWaiting;
        // If any coroutine executed instructions this round (totalInsts > 0), there
        // is potential for progress from SUSPENDED coroutines (e.g. a spin loop before
        // calling feedInput). However, posted I/O completion callbacks from background
        // threads must also be processed promptly. Call ProcessPosts (non-blocking)
        // instead of skipping the event loop entirely - otherwise RunEventLoop may
        // block on epoll_wait waiting for stdin while the only data source (feedInput)
        // lives in a SUSPENDED coroutine that cannot run.
        if (totalInsts > 0) {
          stallCount = 0;
          if (stillWaiting && eventLoop_ != nullptr) {
            LOG_D << "RunCoroUntilDone: non-blocking LangEventLoopProcessPosts+FireExpiredTimers";
            LangEventLoopProcessPosts(eventLoop_);
            LangEventLoopFireExpiredTimers(eventLoop_);
            // Do NOT poll stdin unconditionally here. feedInput() wakes blocked
            // coroutines directly, and a poll during another coroutine's
            // execution can fire StdinReadyCallback spuriously under a
            // pseudo-console (CONIN$ records reported pending with no real
            // keystroke), clearing stdinBlockedCoros_ and starving
            // feedInput-driven pairs. Stdin delivery belongs to the
            // fully-stalled RunEventLoop path below.
            //
            // Starvation guard: when coroutine activity is continuous (some
            // coroutine executes instructions every round), that fully-stalled
            // path never runs and a coroutine blocked on stdin starves
            // indefinitely - no watcher callback ever fires. Time-gate a
            // single NON-blocking poll so delivery resumes: the generous
            // interval keeps normal workloads on the cheap path above, and it
            // arms only while a stdin reader is actually waiting. allowEof
            // stays false so EOF semantics remain with the fully-stalled path.
            // Stdout starvation guard (mirrors the stdin one below): when
            // coroutine activity is continuous, the fully-stalled
            // RunEventLoop path never runs and a coroutine parked on a full
            // stdout buffer starves - its writability wakeup is an fd event
            // that only an event-loop pass delivers. Time-gate a blocking
            // event pass so the parked write resumes.
            if (!stdoutBlockedCoros_.empty()) {
              const auto nowMs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                         std::chrono::steady_clock::now().time_since_epoch())
                                                         .count());
              if (nowMs >= starvedStdoutPollAtMs_) {
                starvedStdoutPollAtMs_ = nowMs + kStarvedStdoutPollIntervalMs;
                lang::RunEventLoop(eventLoop_);
              }
            }
            if (HasStdinBlockedCoros()) {
              const auto nowMs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                         std::chrono::steady_clock::now().time_since_epoch())
                                                         .count());
              if (nowMs >= starvedStdinPollAtMs_) {
                // StdinReadyCallback stops the loop after every firing and only
                // RunEventLoop's entry clears the flag; this direct poll must
                // reset it or every poll early-returns.
                LangEventLoopResetStop(eventLoop_);
                LangEventLoopPollStdin(eventLoop_, false);
                starvedStdinPollAtMs_ = nowMs + kStarvedStdinPollIntervalMs;
              }
            } else {
              starvedStdinPollAtMs_ = 0;
            }
          }
        } else if (stillWaiting && eventLoop_ != nullptr) {
          // Block on event loop: it handles posted completions from background
          // I/O threads (BlockingWorkQueue + CoroCompletionHub), stdin watchers,
          // and timers. The internal postFd is always in the epoll set so
          // completions are always deliverable even without external watchers.
          // Pump-quiescence deadlock backstop (SPEC 13.3): the park-time check
          // is conservative while other slices are live, so a mutual park that
          // raced past it reaches here instead - nothing running, nothing
          // queued, no native completion pending, no event-loop work. Blocking
          // now would never wake. An observer deadline vetoes: the wait can
          // still time out.
          LOG_D << "RunCoroUntilDone: blocking lang::RunEventLoop (totalInsts=" << totalInsts << ")";
          // Quiescent-pump tracking (sysmon watchdog): evaluated BEFORE any
          // kick/deadline timer is armed - those are poll timers, not real
          // wakeups. Quiescent = nothing ran this round AND the loop has no
          // watchers/timers/pending posts that could deliver progress; an
          // armed stdin/stdout watcher (interactive wait) is legitimately
          // unbounded and resets the streak instead.
          if (sysmonActive_) {
            sysmon_.PumpEntry(!lang::HasWatchers(eventLoop_));
          }
          void *deadlineTimer = nullptr;
          void *parallelKickTimer = nullptr;
          if (deadline != nullptr) {
            const auto remainingMs =
              std::chrono::duration_cast<std::chrono::milliseconds>(*deadline - std::chrono::steady_clock::now())
                .count();
            if (remainingMs > 0) {
              // Wake the blocking pump when the deadline passes: the timer
              // stops the loop so the top-of-loop deadline check can throw
              // TimeoutError. Deleted below if the loop returned early.
              // Floor at 1ms: a sub-millisecond remainder truncates to 0 and
              // would leave the blocking pump with NO wakeup at all (the
              // deadline can never fire), wedging the wait forever.
              deadlineTimer = LangEventLoopAddTimer(
                eventLoop_, static_cast<uint32_t>(std::max<int64_t>(remainingMs, 1)),
                [](void *ctx, int, uint32_t) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
            }
          }
          // Parallel runtime: a worker's main-coroutine wakeup (readyQueue_
          // push + posted stop) can race this blocking entry - a stop fired
          // before entry is consumed by the entry-time flag clear. Arm a
          // bounded re-check timer EVEN WITH a deadline armed: worker-side
          // progress (e.g. a safepoint GC or a parked-wakeup flush) must be
          // re-checked at the loop top within bounded latency, while the
          // deadline timer only covers the observer's own timeout.
          if (mnParallel_) {
            parallelKickTimer = LangEventLoopAddTimer(
              eventLoop_, 25,
              [](void *ctx, int, uint32_t) { lang::StopEventLoop(static_cast<lang::EventLoop *>(ctx)); }, eventLoop_);
          }
          // Block only when nothing can be missed: with a deadline but no
          // armed timer (expired remainder or AddTimer failure) the loop-top
          // check must run again to throw TimeoutError - blocking here would
          // wait forever with no wakeup armed.
          if (!CopyStdoutBlockedCoros().empty()) {
            // Backstop: a writer parked on a full stdout buffer must never
            // enter this blocking wait with the writability watch dismissed.
            // The park/dismiss lock protocol keeps them in step; this covers
            // a WatchFd registration failure (logged) and any future path
            // that grows the list without re-arming the watch.
            EnsureStdoutWatcher();
          }
          if (deadline == nullptr || deadlineTimer != nullptr || parallelKickTimer != nullptr) {
            coordinatorPumping_.store(true, std::memory_order_release);
            lang::RunEventLoop(eventLoop_);
            coordinatorPumping_.store(false, std::memory_order_release);
          }
          sysmon_.PumpExit();
          if (deadlineTimer != nullptr) {
            LangEventLoopDelTimer(eventLoop_, deadlineTimer);
          }
          if (parallelKickTimer != nullptr) {
            LangEventLoopDelTimer(eventLoop_, parallelKickTimer);
          }
          // Recovery sweep: drain completions that landed while the loop was
          // exiting (a one-shot kqueue timer event can be dropped during the
          // stop/re-enter window; the timer entry remains until fired, so
          // FireExpiredTimers re-delivers it). Without this, a coroutine
          // parked on I/O whose completion raced the pump exit hangs forever.
          LangEventLoopProcessPosts(eventLoop_);
          LangEventLoopFireExpiredTimers(eventLoop_);
        } else if (stillWaiting && !blockingPumpFunc_ && eventLoop_ == nullptr) {
          ++stallCount;
          LOG_D << "RunCoroUntilDone: no pump available, stallCount=" << stallCount;
          if (stallCount >= 100) {
            throw RuntimeError("coroutine stalled on I/O - no event loop available", GetCurrentFileName(),
                               GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
          }
        }
      } else {
        stallCount = 0;
        if (mnParallel_ && totalInsts == 0 && sched_ != nullptr) {
          // Main has nothing runnable and nothing parked on I/O: the target
          // progresses on worker threads. Wait for scheduler activity (new
          // work or a GC request) instead of burning the core; the deadline
          // check at the loop top still fires because the wait is bounded.
          std::unique_lock<std::mutex> lock(sched_->mu);
          sched_->cv.wait_for(lock, std::chrono::milliseconds(2),
                              [this] { return !sched_->AllQueuesEmpty() || sched_->gcRequested; });
        }
      }
    }
  } catch (...) {
    E().currentCoro_ = savedCoro;
    ::lang::log::SetCoroutineId(savedCoro != nullptr ? savedCoro->logCoroId : 0);
    throw;
  }
  E().currentCoro_ = savedCoro;
  ::lang::log::SetCoroutineId(savedCoro != nullptr ? savedCoro->logCoroId : 0);
  LOG_D << "RunCoroUntilDone: hf=" << (void *)hf << " finished (state=" << CoroStateStr(hf->state)
        << ", readyQueue=" << (int)readyQueue_.size() << ")";
  // Acquire-side completion fence: the loop may exit on a racy plain-state
  // read; make sure the worker's result-slot writes are visible before the
  // result is captured below (mutex handoff with FinishCoro).
  while (!MnIsDone(hf)) {
    std::this_thread::yield();
  }
  // Capture the result BEFORE cleanup - the cleanup below GcUnref's (and may
  // free) every DONE coroutine, including hf, so reading hf->result afterwards
  // would be use-after-free.
  Slot mainResult = hf->result;
  // Release the observer pin AFTER capturing the result (the pin may be the
  // last reference keeping this DONE coroutine readable).
  ReleaseResultPin(savedCoro, hf);
  // Parallel runtime: main resumes mid-slice after a nested wait - refresh
  // its module-root vars from the namespace attrs (worker stores landed in
  // attrs while main was waiting).
  if (mnParallel_ && savedCoro != nullptr) {
    SyncModuleRootFromAttrs(savedCoro, "until-done-exit", true);
    // The coordinating loop never runs the target's slices (workers do), so
    // the slice-end fault rethrow cannot propagate it - rethrow here, on the
    // observer's dispatch (its ALang catch handles it, same as the legacy
    // rethrow contract).
    if (hf->faulted) {
      ThrowCoroFault(hf);
    }
  }
  // Clean up only DONE coroutines from readyQueue_ (preserve READY/SUSPENDED ones such
  // as mainCoro which may still be running in an outer RunCoroUntilDone context).
  DrainPendingWakes();
  for (size_t ri = 0; ri < readyQueue_.size();) {
    auto *remaining = readyQueue_[ri];
    if (remaining->state == CORO_DONE) {
      // Unified DONE bookkeeping (same contract as the round-robin sweep).
      FinishCoro(remaining);
      readyQueue_[ri] = readyQueue_.back();
      readyQueue_.pop_back();
    } else {
      ++ri;
    }
  }
  return mainResult;
}

void VM::InstImportNativeModule(ssize_t offset) {
  size_t pairCount = static_cast<size_t>(offset);
  size_t argsSize = pairCount * 2;

  // Pop initializer name/value pairs
  std::vector<Slot> initArgs(argsSize);
  auto argStartIndex = CurrentStack().Size() - argsSize;
  for (size_t i = 0; i < argsSize; ++i) {
    initArgs[i] = CurrentStack()[argStartIndex + i];
  }
  CurrentStack().Erase(CurrentStack().begin() + argStartIndex, CurrentStack().end());

  // Pop module name string (from LoadConst)
  Slot nameSlot = std::move(CurrentStack().Back());
  CurrentStack().PopBack();

  if (nameSlot.Type() != SlotString) {
    throw TypeError("expected module name string for ImportNativeModule, got: " + std::string(GetSlotTypeStr(nameSlot)),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  const std::string moduleName(nameSlot.GetString()->c_str());

  // Check cache (reuse if no initializer overrides)
  if (pairCount == 0) {
    auto cachedIter = nativeModuleCache_.find(moduleName);
    if (cachedIter != nativeModuleCache_.end()) {
      CurrentStack().EmplaceBack(Slot::MakeObject(cachedIter->second.namespaceObj));
      LOG_D << "Reused cached native module: " << moduleName;
      return;
    }
  }

  // Find native module file via ModuleLoader
  std::string libPath = nativeModuleLoader_.FindNativeModuleFile(moduleName, filename_);
  if (libPath.empty()) {
    throw ImportError("cannot find native module '" + moduleName + "'", GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }

  // Load the shared library
#ifdef _WIN32
  ModuleLoadResult loadResult = LoadModuleWithDeps(libPath);
  if (loadResult.handle == nullptr) {
    // Same contract as the POSIX path: a native library that fails to load
    // (garbage file, missing deps, bad PE) raises a catchable ImportError
    // at import time (SPEC 27.5.13).
    throw ImportError(FormatModuleLoadError(moduleName, libPath, loadResult), GetCurrentFileName(), GetCurrentLineno(),
                      GetCurrentColStart(), GetCurrentColLen());
  }
  void *handle = loadResult.handle;

  // Find LangModuleInit symbol
  auto initFunc =
    reinterpret_cast<int (*)(LangModuleApi *)>(GetProcAddress(static_cast<HMODULE>(handle), "LangModuleInit"));
  if (initFunc == nullptr) {
    FreeLibrary(static_cast<HMODULE>(handle));
    throw ImportError("native module '" + moduleName + "' <" + libPath + "> missing LangModuleInit entry point",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
#else
  void *handle = dlopen(libPath.c_str(), RTLD_LAZY);
  if (handle == nullptr) {
    throw ImportError("failed to load native module '" + moduleName + "' <" + libPath + ">: " + std::string(dlerror()),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Find LangModuleInit symbol
  auto initFunc = reinterpret_cast<int (*)(LangModuleApi *)>(dlsym(handle, "LangModuleInit"));
  if (initFunc == nullptr) {
    dlclose(handle);
    throw ImportError("native module '" + moduleName + "' <" + libPath + "> missing LangModuleInit entry point",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
#endif

  // Create namespace Object
  GcGuard _g;
  Object *namespaceObj = GcNew<Object>();
  GcRef(reinterpret_cast<GcHeader *>(namespaceObj));
  namespaceObj->className = moduleName;
  namespaceObj->classCodeIndex = 0;

  // Populate API and call init (heap-allocated for persistence)
  auto *api = new LangModuleApi();
  PopulateModuleApi(api, this, namespaceObj);

  int initResult = initFunc(api);
  if (initResult != 0) {
    delete api;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
    throw ImportError("native module '" + moduleName + "' init failed with code: " + std::to_string(initResult),
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  // Cache result (api lives as long as the module)
  NativeModuleEntry entry;
  entry.dlopenHandle = handle;
  entry.namespaceObj = namespaceObj;
  entry.api = api;
  nativeModuleCache_[moduleName] = entry;

  LOG_D << "Loaded native module: " << moduleName << " from " << libPath;

  // Push namespace onto stack
  CurrentStack().EmplaceBack(Slot::MakeObject(namespaceObj));
  GcUnref(reinterpret_cast<GcHeader *>(namespaceObj));
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"

// Cold diagnostic builder for the fused binary-const handlers. The ToString /
// stringstream expansion must stay out of these always_inline bodies - inlined
// here, it bloats the dispatcher loop and perturbs its hot-path layout.
std::string __attribute__((noinline)) VM::BuildBinopConstTypeMessage(const char *prefix, const Slot &lhs,
                                                                     const Constant &cons) {
  Slot rhs = ConvertConstType(cons);
  return std::string(prefix) + ", but got {" + ToString(lhs) + ", " + ToString(rhs) + "}.";
}

void __attribute__((always_inline)) VM::InstBinaryAddConst(ssize_t offset) {
  GcGuard _g;
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for binary add const", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto lhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Int(AddWrap64(lhs.GetInt(), cons.value.int_));
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotObject && lhs.GetPtr() != nullptr &&
             static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
    // List + const: create new list with appended element
    Object *srcObj = static_cast<Object *>(lhs.GetPtr());
    List *srcData = srcObj->listData;
    Object *newObj = GcNew<Object>();
    GcRef(reinterpret_cast<GcHeader *>(newObj));
    GcCollector::TempRootGuard newObjGuard(reinterpret_cast<GcHeader *>(newObj));
    newObj->className = "list";
    newObj->classCodeIndex = 0;
    List *newData = GcNew<List>();
    newObj->listData = newData;
    if (srcData->intMode) {
      newData->intElements = srcData->intElements;
    } else {
      newData->intMode = false;
      newData->elements = srcData->elements;
    }
    Slot rhs = ConvertConstType(cons);
    if (newData->intMode && rhs.IsInt()) {
      newData->intElements.push_back(rhs.GetInt());
    } else {
      if (newData->intMode) {
        newData->FlushIntElements();
      }
      newData->elements.push_back(std::move(rhs));
    }
    Slot slot = Slot::MakeObject(newObj);
    GcUnref(reinterpret_cast<GcHeader *>(newObj));
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotBytes && cons.type == ConstType_bytes) {
    // Bytes + bytes literal (SPEC sec.9.8: bytes follow Python 3 semantics).
    Slot rhs = ConvertConstType(cons);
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
    Slot slot = Slot::Bytes(GcNew<GcBytes>(std::move(result)));
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotString && (cons.type == ConstType_str || cons.type == ConstType_fstr)) {
    Slot rhs = ConvertConstType(cons);
    GcStrData result;
    result.reserve(GetSlotStrLen(lhs) + GetSlotStrLen(rhs));
    AppendSlotStr(lhs, result);
    AppendSlotStr(rhs, result);
    Slot slot = Slot::String(stringPool_.StoreUnique(std::move(result)));
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotString || cons.type == ConstType_str || cons.type == ConstType_fstr) {
    // Mixed str+non-str addition is a TypeError (SPEC sec.4.2: no implicit
    // concatenation) - "1 + \"s\"" must not silently produce "1s".
    Slot rhs = ConvertConstType(cons);
    throw TypeError(std::string("'") + GetSlotTypeStr(lhs) + "' and '" + GetSlotTypeStr(rhs) +
                      "' cannot be added; use str(x) for explicit conversion",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() + cons.value.float_);
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetInt() + cons.value.float_);
    CurrentStack().EmplaceBack(std::move(slot));
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() + cons.value.int_);
    CurrentStack().EmplaceBack(std::move(slot));
  } else {
    throw TypeError(BuildBinopConstTypeMessage("only support int, float or string binary operation[+]", lhs, cons),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}
#pragma GCC diagnostic pop

void VM::InstBinarySubConst(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for binary sub const", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Int(SubWrap64(lhs.GetInt(), cons.value.int_));
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() - cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetInt() - cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() - cons.value.int_);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError(BuildBinopConstTypeMessage("only support int or float binary operation[-]", lhs, cons),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

void VM::InstBinaryMulConst(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for binary mul const", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Int(MulWrap64(lhs.GetInt(), cons.value.int_));
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() * cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    Slot slot;
    slot = Slot::Float(lhs.GetInt() * cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() * cons.value.int_);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError(BuildBinopConstTypeMessage("only support int or float binary operation[*]", lhs, cons),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

void VM::InstBinaryDivConst(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for binary div const", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto lhs = std::move(CurrentStack().Back());
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot slot;
    slot = Slot::Float(static_cast<double>(lhs.GetInt()) / static_cast<double>(cons.value.int_));
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    if (cons.value.float_ == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() / cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    if (cons.value.float_ == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot slot;
    slot = Slot::Float(lhs.GetInt() / cons.value.float_);
    CurrentStack().Back() = std::move(slot);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot slot;
    slot = Slot::Float(lhs.GetFloat() / cons.value.int_);
    CurrentStack().Back() = std::move(slot);
  } else {
    throw TypeError(BuildBinopConstTypeMessage("only support int or float binary operation[/]", lhs, cons),
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
}

// Type-specialized binary ops: assume both operands are int, type guard + fast path.
// On type guard failure, re-push operands and delegate to the generic version.

void VM::InstBinaryAddInt(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for BinaryAddInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot &lhs = CurrentStack().Back();
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    // Hot path: both inline Int47 - exact single-tag test + branch-free
    // decode, no heap-box branch on the common int-int add.
    Slot::StoreInt(lhs, AddWrap64(lhs.GetInlineInt(), rhs.GetInlineInt()));
    return;
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    // One or both heap-boxed int64 - box-aware decode (cold).
    Slot::StoreInt(lhs, AddWrap64(lhs.GetInt(), rhs.GetInt()));
    return;
  }
  CurrentStack().EmplaceBack(std::move(rhs));
  InstBinaryAdd(0);
}

void VM::InstBinarySubInt(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for BinarySubInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot &lhs = CurrentStack().Back();
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    // Hot path: both inline Int47 - exact single-tag test + branch-free
    // decode, no heap-box branch on the common int-int sub.
    Slot::StoreInt(lhs, SubWrap64(lhs.GetInlineInt(), rhs.GetInlineInt()));
    return;
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    // One or both heap-boxed int64 - box-aware decode (cold).
    Slot::StoreInt(lhs, SubWrap64(lhs.GetInt(), rhs.GetInt()));
    return;
  }
  CurrentStack().EmplaceBack(std::move(rhs));
  InstBinarySub(0);
}

void VM::InstBinaryMulInt(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for BinaryMulInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot &lhs = CurrentStack().Back();
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    // Hot path: both inline Int47 - exact single-tag test + branch-free
    // decode. Unsigned mul: well-defined two's-complement wraparound (signed
    // overflow is UB); matches BinaryMulConstInt's semantics.
    Slot::StoreInt(lhs, MulWrap64(lhs.GetInlineInt(), rhs.GetInlineInt()));
    return;
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    // One or both heap-boxed int64 - box-aware decode (cold).
    lhs = Slot::Int(MulWrap64(lhs.GetInt(), rhs.GetInt()));
    return;
  }
  CurrentStack().EmplaceBack(std::move(rhs));
  InstBinaryMul(0);
}

void VM::InstBinaryModInt(ssize_t offset) {
  (void)offset;
  if (CurrentStack().Size() < 2) {
    throw RuntimeError("stack too small for BinaryModInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  Slot rhs = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
  Slot &lhs = CurrentStack().Back();
  if (lhs.IsInlineInt() && rhs.IsInlineInt()) {
    auto l = lhs.GetInlineInt();
    auto r = rhs.GetInlineInt();
    if (r != 0) {
      // Hot path: both inline Int47 - branch-free decode. l is Int47-ranged,
      // so INT64_MIN % -1 cannot occur here.
      Slot::StoreInt(lhs, l % r);
      return;
    }
    // r == 0: fall through to the general path for the modulo-by-zero error.
  }
  if (lhs.IsInt() && rhs.IsInt()) {
    // One or both heap-boxed int64 - box-aware decode (cold).
    auto l = lhs.GetInt();
    auto r = rhs.GetInt();
    if (r == 0) {
      CurrentStack().EmplaceBack(std::move(rhs));
      throw ZeroDivisionError("modulo by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    // Guard INT64_MIN % -1, which would otherwise raise SIGFPE (UB in C++).
    Slot::StoreInt(lhs, (l == std::numeric_limits<int64_t>::min() && r == -1) ? 0 : l % r);
    return;
  }
  CurrentStack().EmplaceBack(std::move(rhs));
  InstBinaryMod(0);
}

void VM::InstBinaryMulConstInt(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for BinaryMulConstInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  if (CurrentStack().Back().IsInt() && cons.type == ConstType_int) {
    // Unsigned mul: well-defined two's-complement wraparound (signed overflow is UB).
    int64_t res = static_cast<int64_t>(static_cast<uint64_t>(CurrentStack().Back().GetInt()) *
                                       static_cast<uint64_t>(cons.value.int_));
    CurrentStack().Back() = Slot::Int(res);
    return;
  }
  InstBinaryMulConst(offset);
}

void VM::InstBinaryDivConstInt(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < consts().size());
  const auto &cons = consts()[offset];
  if (CurrentStack().Empty()) {
    throw RuntimeError("stack empty for BinaryDivConstInt", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  if (CurrentStack().Back().IsInt() && cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    double res = static_cast<double>(CurrentStack().Back().GetInt()) / static_cast<double>(cons.value.int_);
    CurrentStack().Back() = Slot::Float(res);
    return;
  }
  InstBinaryDivConst(offset);
}

COMPARE_JUMP_INST(InstCompareJumpTrue, res)
COMPARE_JUMP_INST(InstCompareJumpFalse, !res)

void VM::InstCompareLocalConstJumpFalse(ssize_t offset) {
  const auto packed = static_cast<uint64_t>(offset);
  const auto compareOp = static_cast<ssize_t>(packed >> 56);
  const auto localIndex = static_cast<size_t>((packed >> 40) & 0xFFFFULL);
  const auto constIndex = static_cast<size_t>((packed >> 24) & 0xFFFFULL);
  const auto jumpTarget = static_cast<ssize_t>(packed & 0xFFFFFFULL);
  CHECK_IF_FAIL(localIndex < LocalVars().size());
  const auto &lhs = LocalVars()[localIndex];
  if (lhs.IsInvalid()) {
    CHECK_IF_FAIL(localIndex < LocalSyms().size());
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  CHECK_IF_FAIL(constIndex < consts().size());
  const auto &cons = consts()[constIndex];

  bool res;
  if (lhs.IsInt() && cons.type == ConstType_int) {
    // Inline Int47 decode when possible (branch-free); GetInt() covers the
    // heap-box fallback.
    auto lhsVal = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
    const auto rhsVal = cons.value.int_;
    switch (compareOp) {
      case OpId_Equal:
        res = lhsVal == rhsVal;
        break;
      case OpId_NotEqual:
        res = lhsVal != rhsVal;
        break;
      case OpId_GreaterThan:
        res = lhsVal > rhsVal;
        break;
      case OpId_LessThan:
        res = lhsVal < rhsVal;
        break;
      case OpId_GreaterEqual:
        res = lhsVal >= rhsVal;
        break;
      case OpId_LessEqual:
        res = lhsVal <= rhsVal;
        break;
      default:
        throw RuntimeError("unsupported compare op in CompareLocalConstJumpFalse", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  } else if (lhs.IsVoid()) {
    Slot rhs = ConvertConstType(cons);
    switch (compareOp) {
      case OpId_Equal:
        res = rhs.IsVoid();
        break;
      case OpId_NotEqual:
        res = !rhs.IsVoid();
        break;
      default:
        res = false;
        break;
    }
  } else if (lhs.IsString() && cons.type == ConstType_str) {
    GcString *lhsStr = lhs.GetString();
    const char *rhsCStr = cons.value.str;
    // Constant length: strLen when recorded, strlen otherwise (identifier
    // constants cannot carry NUL, so the fallback is exact).
    const size_t rhsCLen = cons.strLen != 0 ? cons.strLen : (rhsCStr != nullptr ? std::strlen(rhsCStr) : 0);
    int cmp_res;
    if (lhsStr == nullptr && rhsCStr == nullptr) {
      cmp_res = 0;
    } else if (lhsStr == nullptr || rhsCStr == nullptr) {
      cmp_res = (lhsStr == nullptr) ? -1 : 1;
    } else if (lhsStr->data.data() == rhsCStr) {
      cmp_res = 0;
    } else {
      const size_t lhsLen = lhsStr->data.size();
      if (lhsLen != rhsCLen) {
        cmp_res = (lhsLen < rhsCLen) ? -1 : 1;
      } else {
        cmp_res = (lhsLen != 0) ? memcmp(lhsStr->data.data(), rhsCStr, lhsLen) : 0;
      }
    }
    switch (compareOp) {
      case OpId_Equal:
        res = cmp_res == 0;
        break;
      case OpId_NotEqual:
        res = cmp_res != 0;
        break;
      case OpId_GreaterThan:
        res = cmp_res > 0;
        break;
      case OpId_LessThan:
        res = cmp_res < 0;
        break;
      case OpId_GreaterEqual:
        res = cmp_res >= 0;
        break;
      case OpId_LessEqual:
        res = cmp_res <= 0;
        break;
      default:
        throw RuntimeError("unsupported compare op in CompareLocalConstJumpFalse", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  } else {
    Slot rhs = ConvertConstType(cons);
    switch (compareOp) {
      case OpId_Equal:
        res = lhs == rhs;
        break;
      case OpId_NotEqual:
        res = lhs != rhs;
        break;
      case OpId_GreaterThan:
        res = lhs > rhs;
        break;
      case OpId_LessThan:
        res = lhs < rhs;
        break;
      case OpId_GreaterEqual:
        res = lhs >= rhs;
        break;
      case OpId_LessEqual:
        res = lhs <= rhs;
        break;
      default:
        throw RuntimeError("unsupported compare op in CompareLocalConstJumpFalse", GetCurrentFileName(),
                           GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
  }

  if (!res) {
    if (E().jitRecording_ && E().jitRecorder_ != nullptr) {
      uint64_t abortKey = JitHotKey(E().frame_->code, static_cast<size_t>(E().jitRecorder_->startPc_));
      E().untraceable_.Insert(abortKey);
      E().hotCounters_.erase(abortKey);
      E().jitRecording_ = false;
      E().jitRecorder_->Abort();
    }
    E().frame_->pc = jumpTarget;
    E().AnchorIP();
  }
  LOG_D << "CompareLocalConstJumpFalse: code=" << codes_[E().frame_->code].name << ", op=" << compareOp
        << ", res=" << res << ", jumpTo=" << jumpTarget;
}

void VM::InstLoadLocalReturn(ssize_t offset) {
  // Trace hook: "return" event
  if (traceActive_) {
    CallTraceHook("return", LocalVars()[offset]);
  }

  auto &slot = LocalVars()[offset];
  if (slot.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[offset];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  Slot ret = slot;

  // Self-recursive return: push to CurrentStack() instead of prevFrame
  if (E().frame_->returnStack && !E().frame_->returnStack->empty()) {
    CurrentStack().EmplaceBack(std::move(ret));
    size_t retEntry = E().frame_->returnStack->back();
    E().frame_->returnStack->pop_back();
    if (retEntry >> 63) {
      for (size_t i = 0; i < E().frame_->numVars; ++i) {
        E().frame_->vars[E().frame_->numVars - 1 - i] = std::move(E().frame_->savedVars->back());
        E().frame_->savedVars->pop_back();
      }
    }
    E().frame_->pc = retEntry & ((1ULL << 63) - 1);
    E().AnchorIP();
    return;
  }

  // Module-level return (E().frameDepth_ == 1): push to CurrentStack for dispatch loop.
  if (E().frameDepth_ == 1) {
    CurrentStack().EmplaceBack(std::move(ret));
    E().moduleReturnedFlag_ = true;
    return;
  }

  auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
  prevFrame.slots.EmplaceBack(std::move(ret));
  if (E().openUpvalues_ != nullptr) {
    CloseUpvaluesForFrame(E().frame_);
  }
  PopFrame();
  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
  E().AnchorIP();
}

void VM::InstBinaryAddReturn(ssize_t offset) {
  InstBinaryAdd(offset);

  // Trace hook: "return" event - result is on stack after InstBinaryAdd
  if (traceActive_ && !CurrentStack().Empty()) {
    CallTraceHook("return", CurrentStack().Back());
  }

  // Self-recursive return: result already on CurrentStack()
  if (E().frame_->returnStack && !E().frame_->returnStack->empty()) {
    size_t retEntry = E().frame_->returnStack->back();
    E().frame_->returnStack->pop_back();
    if (retEntry >> 63) {
      for (size_t i = 0; i < E().frame_->numVars; ++i) {
        E().frame_->vars[E().frame_->numVars - 1 - i] = std::move(E().frame_->savedVars->back());
        E().frame_->savedVars->pop_back();
      }
    }
    E().frame_->pc = retEntry & ((1ULL << 63) - 1);
    E().AnchorIP();
    return;
  }

  // Module-level return (E().frameDepth_ == 1): result already on CurrentStack.
  // Set pc to instsCount so the dispatch loop's module_check breaks
  // out of the inner loop instead of continuing past the return.
  if (E().frameDepth_ == 1) {
    E().frame_->pc = E().frame_->instsCount;
    E().moduleReturnedFlag_ = true;
    return;
  }

  auto &prevFrame = E().frameStack_[E().frameDepth_ - 2];
  prevFrame.slots.EmplaceBack(std::move(CurrentStack().Back()));
  PopFrame();
  E().frame_ = &E().frameStack_[E().frameDepth_ - 1];
  E().AnchorIP();
}

// Increment local by constant (fused: LoadLocal + LoadConst + BinaryAdd + StoreLocal)
// Offset packed: (localIndex << 16) | constIndex
// Effect: vars[localIndex] += consts[constIndex]
static bool TryAppendUniqueString(GcString *target, std::string_view suffix) {
  if (target == nullptr || IsInterned(&target->header) || target->header.refcount != 1) {
    return false;
  }

  target->data.append(suffix.data(), suffix.size());
  target->codepointCount += CountCodepoints(suffix);
  return true;
}

void VM::InstIncLocal(ssize_t offset) {
  GcGuard _g;
  const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  auto &lhs = LocalVars()[localIndex];
  if (lhs.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[constIndex];
  // List append: arr += element → push arr, push element, BinaryAdd, pop result, store
  if (lhs.Type() == SlotObject && static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
    CurrentStack().PushBack(lhs);
    Slot rhs;
    rhs = Slot();
    if (cons.type == ConstType_int) {
      rhs = Slot::Int(cons.value.int_);
    } else if (cons.type == ConstType_float) {
      rhs = Slot::Float(cons.value.float_);
    } else if (cons.type == ConstType_str || cons.type == ConstType_fstr) {
      rhs = Slot::InternedString(stringPool_.Intern(cons.value.str));
    } else if (cons.type == ConstType_bool) {
      rhs = Slot::Bool(cons.value.bool_);
    } else if (cons.type == ConstType_list) {
      rhs = Slot::MakeObject(static_cast<Object *>(cons.value.addr));
    } else {
      throw RuntimeError("unsupported constant type for list append.", GetCurrentFileName(), GetCurrentLineno(),
                         GetCurrentColStart(), GetCurrentColLen());
    }
    CurrentStack().PushBack(std::move(rhs));
    InstBinaryAdd(0);
    lhs = std::move(CurrentStack().Back());
    CurrentStack().PopBack();
    SyncMutatedModuleLocal(localIndex, lhs);
    return;
  }
  if (lhs.Type() == SlotInt && cons.type == ConstType_int) {
    lhs = Slot::Int(AddWrap64(lhs.GetInt(), cons.value.int_));
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_float) {
    lhs = Slot::Float(lhs.GetFloat() + cons.value.float_);
  } else if (lhs.Type() == SlotInt && cons.type == ConstType_float) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) + cons.value.float_);
  } else if (lhs.Type() == SlotFloat && cons.type == ConstType_int) {
    lhs = Slot::Float(lhs.GetFloat() + static_cast<double>(cons.value.int_));
  } else if ((lhs.Type() == SlotString || cons.type == ConstType_str || cons.type == ConstType_fstr) &&
             cons.type != End) {
    // String concatenation: s = s + "str" - BOTH sides must be strings
    // (SPEC sec.4.2: no implicit concatenation).
    if (lhs.Type() != SlotString || !(cons.type == ConstType_str || cons.type == ConstType_fstr)) {
      throw TypeError(std::string("'") + GetSlotTypeStr(lhs) + "' and '" +
                        std::string(ToStr(static_cast<LtId>(cons.type))) +
                        "' cannot be added; use str(x) for explicit conversion",
                      GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
    }
    {
      const char *suffix = cons.value.str != nullptr ? cons.value.str : "";
      if (TryAppendUniqueString(lhs.GetString(), suffix)) {
        LOG_D << "IncLocal: local[" << localIndex << "] += const[" << constIndex << "] = " << ToString(lhs);
        SyncMutatedModuleLocal(localIndex, lhs);
        return;
      }
    }
    GcStrData result;
    result.reserve(GetSlotStrLen(lhs) + (cons.value.str ? strlen(cons.value.str) : 0));
    AppendSlotStr(lhs, result);
    if (cons.value.str) {
      result += cons.value.str;
    }
    lhs = Slot::String(stringPool_.StoreUnique(std::move(result)));
  } else {
    throw TypeError("IncLocal only supports int, float or string, but got {" + std::string(GetSlotTypeStr(lhs)) + ", " +
                      std::string(ToStr(static_cast<LtId>(cons.type))) + "}.",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(localIndex, lhs);
  LOG_D << "IncLocal: local[" << localIndex << "] += const[" << constIndex << "] = " << ToString(lhs);
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstIncLocalInt(ssize_t offset) {
  const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  auto &lhs = LocalVars()[localIndex];
  if (lhs.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[constIndex];
  // Inline Int47 decode when possible (branch-free); GetInt() covers the
  // heap-box fallback.
  int64_t cur = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
  Slot::StoreInt(lhs, AddWrap64(cur, cons.value.int_));
  SyncMutatedModuleLocal(localIndex, lhs);
  LOG_D << "IncLocalInt: local[" << localIndex << "] += const[" << constIndex << "] = " << ToString(lhs);
}
#pragma GCC diagnostic pop

void VM::InstIncLocalFloat(ssize_t offset) {
  const auto localIndex = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto constIndex = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  auto &lhs = LocalVars()[localIndex];
  if (lhs.Type() == SlotInvalid) {
    const auto &name = LocalSyms()[localIndex];
    throw NameError("variable '" + name + "' used before initialization.", GetCurrentFileName(), GetCurrentLineno(),
                    GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[constIndex];
  if (cons.type == ConstType_int) {
    lhs = Slot::Float(lhs.GetFloat() + static_cast<double>(cons.value.int_));
  } else {
    lhs = Slot::Float(lhs.GetFloat() + cons.value.float_);
  }
  SyncMutatedModuleLocal(localIndex, lhs);
  LOG_D << "IncLocalFloat: local[" << localIndex << "] += const[" << constIndex << "] = " << ToString(lhs);
}

// --- ArithLocal fused instructions ---
// Operate directly on vars[] slots, bypassing operand stack entirely.
// Each replaces: LoadLocal a + LoadLocal b + BinaryOp + StoreLocal a
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstArithAddLocal(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(b < LocalVars().size());
  auto &lhs = LocalVars()[a];
  auto &rhs = LocalVars()[b];

  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    // Inline Int47 decode when possible (branch-free); GetInt() covers the
    // heap-box fallback.
    int64_t l = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
    int64_t r = rhs.IsInlineInt() ? rhs.GetInlineInt() : rhs.GetInt();
    Slot::StoreInt(lhs, AddWrap64(l, r));
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(lhs.GetFloat() + rhs.GetFloat());
  } else if (lhs.Type() == SlotInt && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) + rhs.GetFloat());
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotInt) {
    lhs = Slot::Float(lhs.GetFloat() + static_cast<double>(rhs.GetInt()));
  } else if (lhs.Type() == SlotString || rhs.Type() == SlotString) {
    GcStrData result;
    result.reserve(GetSlotStrLen(lhs) + GetSlotStrLen(rhs));
    AppendSlotStr(lhs, result);
    AppendSlotStr(rhs, result);
    lhs = Slot::String(stringPool_.StoreUnique(std::move(result)));
  } else if (lhs.Type() == SlotObject && lhs.GetPtr() != nullptr &&
             static_cast<Object *>(lhs.GetPtr())->listData != nullptr) {
    // List + element/list: fall back to stack-based approach
    CurrentStack().EmplaceBack(std::move(lhs));
    CurrentStack().EmplaceBack(std::move(rhs));
    InstBinaryAdd(0);
    lhs = std::move(CurrentStack().Back());
    CurrentStack().PopBack();
  } else {
    throw TypeError("unsupported types for binary operation[+]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstArithSubLocal(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(b < LocalVars().size());
  auto &lhs = LocalVars()[a];
  auto &rhs = LocalVars()[b];

  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    // Inline Int47 decode when possible (branch-free); GetInt() covers the
    // heap-box fallback.
    int64_t l = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
    int64_t r = rhs.IsInlineInt() ? rhs.GetInlineInt() : rhs.GetInt();
    Slot::StoreInt(lhs, SubWrap64(l, r));
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(lhs.GetFloat() - rhs.GetFloat());
  } else if (lhs.Type() == SlotInt && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) - rhs.GetFloat());
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotInt) {
    lhs = Slot::Float(lhs.GetFloat() - static_cast<double>(rhs.GetInt()));
  } else {
    throw TypeError("unsupported types for binary operation[-]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstArithMulLocal(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(b < LocalVars().size());
  auto &lhs = LocalVars()[a];
  auto &rhs = LocalVars()[b];

  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    // Inline Int47 decode when possible (branch-free); GetInt() covers the
    // heap-box fallback. Unsigned mul: well-defined wraparound.
    int64_t l = lhs.IsInlineInt() ? lhs.GetInlineInt() : lhs.GetInt();
    int64_t r = rhs.IsInlineInt() ? rhs.GetInlineInt() : rhs.GetInt();
    Slot::StoreInt(lhs, MulWrap64(l, r));
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(lhs.GetFloat() * rhs.GetFloat());
  } else if (lhs.Type() == SlotInt && rhs.Type() == SlotFloat) {
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) * rhs.GetFloat());
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotInt) {
    lhs = Slot::Float(lhs.GetFloat() * static_cast<double>(rhs.GetInt()));
  } else {
    throw TypeError("unsupported types for binary operation[*]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstArithDivLocal(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto b = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(b < LocalVars().size());
  auto &lhs = LocalVars()[a];
  auto &rhs = LocalVars()[b];

  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[b] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  if (lhs.Type() == SlotInt && rhs.Type() == SlotInt) {
    if (rhs.GetInt() == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    Slot result;
    result = Slot::Float(static_cast<double>(lhs.GetInt()) / static_cast<double>(rhs.GetInt()));
    result = Slot::Float(static_cast<double>(lhs.GetInt()) / static_cast<double>(rhs.GetInt()));
    lhs = std::move(result);
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotFloat) {
    if (rhs.GetFloat() == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    lhs = Slot::Float(lhs.GetFloat() / rhs.GetFloat());
  } else if (lhs.Type() == SlotInt && rhs.Type() == SlotFloat) {
    if (rhs.GetFloat() == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    lhs = Slot::Float(static_cast<double>(lhs.GetInt()) / rhs.GetFloat());
  } else if (lhs.Type() == SlotFloat && rhs.Type() == SlotInt) {
    if (rhs.GetInt() == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    lhs = Slot::Float(lhs.GetFloat() / static_cast<double>(rhs.GetInt()));
  } else {
    throw TypeError("unsupported types for binary operation[/]: {" + ToString(lhs) + ", " + ToString(rhs) + "}",
                    GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  SyncMutatedModuleLocal(a, lhs);
}

// --- ArithConstLocal fused instructions ---
// Operate directly on vars[] slots, bypassing operand stack.
// Each replaces: LoadLocal a + LoadConst c + Binary{Sub,Mul,Div} + StoreLocal a

void VM::InstDecLocalInt(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  lhs = Slot::Int(SubWrap64(lhs.GetInt(), cons.value.int_));
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstDecLocalFloat(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  if (cons.type == ConstType_int) {
    lhs = Slot::Float(lhs.GetFloat() - static_cast<double>(cons.value.int_));
  } else {
    lhs = Slot::Float(lhs.GetFloat() - cons.value.float_);
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstMulLocalInt(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  lhs = Slot::Int(MulWrap64(lhs.GetInt(), cons.value.int_));
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstMulLocalFloat(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  if (cons.type == ConstType_int) {
    lhs = Slot::Float(lhs.GetFloat() * static_cast<double>(cons.value.int_));
  } else {
    lhs = Slot::Float(lhs.GetFloat() * cons.value.float_);
  }
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstDivLocalInt(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  double divisor;
  if (cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    divisor = static_cast<double>(cons.value.int_);
  } else {
    if (cons.value.float_ == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    divisor = cons.value.float_;
  }
  // '/' is true division: the result is always a float, so an int-annotated
  // local transitions to float after the FIRST fused division. Dispatch on
  // the runtime slot type - unconditionally calling GetInt() would read the
  // NaN-boxed raw bits of the stored float as an integer and compound garbage
  // across iterations.
  double numerator;
  if (lhs.IsDouble()) {
    numerator = lhs.GetFloat();
  } else if (lhs.IsInt()) {
    numerator = static_cast<double>(lhs.GetInt());
  } else {
    throw TypeError("division only supports int or float, got: " + ToString(lhs), GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  lhs = Slot::Float(numerator / divisor);
  SyncMutatedModuleLocal(a, lhs);
}

void VM::InstDivLocalFloat(ssize_t offset) {
  const auto a = static_cast<size_t>(static_cast<uint64_t>(offset) >> 16);
  const auto c = static_cast<size_t>(static_cast<uint64_t>(offset) & 0xFFFFULL);
  CHECK_IF_FAIL(a < LocalVars().size());
  CHECK_IF_FAIL(c < consts().size());
  auto &lhs = LocalVars()[a];
  if (lhs.Type() == SlotInvalid) {
    throw NameError("variable '" + LocalSyms()[a] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  const auto &cons = consts()[c];
  double divisor;
  if (cons.type == ConstType_int) {
    if (cons.value.int_ == 0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    divisor = static_cast<double>(cons.value.int_);
  } else {
    if (cons.value.float_ == 0.0) {
      throw ZeroDivisionError("division by zero", GetCurrentFileName(), GetCurrentLineno(), GetCurrentColStart(),
                              GetCurrentColLen());
    }
    divisor = cons.value.float_;
  }
  // Dispatch on the runtime slot type: a float-annotated local can hold an
  // int (e.g. assigned a literal before the loop), and GetFloat() on an int
  // slot reads the NaN-boxed raw bits as a double.
  double numerator;
  if (lhs.IsDouble()) {
    numerator = lhs.GetFloat();
  } else if (lhs.IsInt()) {
    numerator = static_cast<double>(lhs.GetInt());
  } else {
    throw TypeError("division only supports int or float, got: " + ToString(lhs), GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  lhs = Slot::Float(numerator / divisor);
  SyncMutatedModuleLocal(a, lhs);
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstCompareLocalLocalJumpFalse(ssize_t offset) {
  const auto packed = static_cast<uint64_t>(offset);
  const auto compareOp = static_cast<ssize_t>(packed >> 56);
  const auto aIdx = static_cast<size_t>((packed >> 40) & 0xFFFFULL);
  const auto bIdx = static_cast<size_t>((packed >> 24) & 0xFFFFULL);
  const auto jumpTarget = static_cast<ssize_t>(packed & 0xFFFFFFULL);
  CHECK_IF_FAIL(aIdx < LocalVars().size());
  CHECK_IF_FAIL(bIdx < LocalVars().size());
  const auto &lhs = LocalVars()[aIdx];
  const auto &rhs = LocalVars()[bIdx];

  if (lhs.Type() == SlotInvalid) {
    CHECK_IF_FAIL(aIdx < LocalSyms().size());
    throw NameError("variable '" + LocalSyms()[aIdx] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }
  if (rhs.Type() == SlotInvalid) {
    CHECK_IF_FAIL(bIdx < LocalSyms().size());
    throw NameError("variable '" + LocalSyms()[bIdx] + "' used before initialization.", GetCurrentFileName(),
                    GetCurrentLineno(), GetCurrentColStart(), GetCurrentColLen());
  }

  bool res = CompareSlots(lhs, rhs, compareOp);

  if (!res) {
    if (E().jitRecording_ && E().jitRecorder_ != nullptr) {
      uint64_t abortKey = JitHotKey(E().frame_->code, static_cast<size_t>(E().jitRecorder_->startPc_));
      E().untraceable_.Insert(abortKey);
      E().hotCounters_.erase(abortKey);
      E().jitRecording_ = false;
      E().jitRecorder_->Abort();
    }
    E().frame_->pc = jumpTarget;
    E().AnchorIP();
  }
  LOG_D << "CompareLocalLocalJumpFalse: op=" << compareOp << ", res=" << res << ", jumpTo=" << jumpTarget;
}
#pragma GCC diagnostic pop

void VM::InstTailCallSelf(ssize_t offset) {
  const size_t argc = static_cast<size_t>(offset);
  if (argc > E().frame_->numVars) {
    throw RuntimeError("tail call with more arguments than local variables.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  auto &callerStack = CurrentStack();
  if (callerStack.Size() < argc) {
    throw RuntimeError("tail call not enough arguments on stack.", GetCurrentFileName(), GetCurrentLineno(),
                       GetCurrentColStart(), GetCurrentColLen());
  }
  const auto argStartIndex = callerStack.Size() - argc;
  for (size_t i = 0; i < argc; ++i) {
    E().frame_->vars[i] = std::move(callerStack[argStartIndex + i]);
  }
  callerStack.Resize(argStartIndex);
  // Reset remaining vars (past argc) to uninitialized
  for (size_t i = argc; i < E().frame_->numVars; ++i) {
    E().frame_->vars[i] = Slot();
  }
  // Jump to start of function - no returnStack push means this is a true tail call.
  // Non-tail self-recursive calls in the same chain keep their returnStack entries.
  if (traceActive_) {
    E().lastTraceLineno_ = 0;
    CallTraceHook("call", Slot::String(InternString(code().name.c_str())));
  }
  E().frame_->pc = 0;
  E().AnchorIP();
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
void __attribute__((always_inline)) VM::InstStoreLocalFast(ssize_t offset) {
  CHECK_IF_FAIL(offset >= 0 && static_cast<size_t>(offset) < LocalVars().size());
  LocalVars()[offset] = std::move(CurrentStack().Back());
  CurrentStack().PopBack();
}
#pragma GCC diagnostic pop

}  // namespace vm
}  // namespace lang
