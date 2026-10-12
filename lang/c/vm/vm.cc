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
#include "vm/core/io/terminal.h"
#include "core/builtin/builtin_internal.h"
#include "core/coro/coro_internal.h"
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
}  // namespace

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
ssize_t kListMaxElements = 1000000;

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
inline bool EnableDummyRun() {
  static const char dummyRunEnvName[] = "AL_GRAPH_DUMMY_RUN";
  static const char *dummyRunCStr = std::getenv(dummyRunEnvName);
  static const bool dummyRunGraph = (dummyRunCStr != nullptr) && (std::string_view(dummyRunCStr) == "on");
  return dummyRunGraph;
}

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

    // Remap methodTable (values are code indices, module-local to absolute)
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

}  // namespace vm
}  // namespace lang
