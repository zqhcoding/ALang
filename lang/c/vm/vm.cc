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
#include "vm/gc_children.h"
#include "vm/crash_dump.h"
#include "vm/core/io/terminal.h"
#include "core/io/io_internal.h"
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
#include <set>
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
#include "jit/jit_stats.h"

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
    if (uv->stackPtr != nullptr && uv->closeState.load(std::memory_order_acquire) != kUvClosed) {
      uv->CloseNow();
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
  jit::JitStatsInitFromEnv();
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
  // This thread is the coordinator: bind it for the native wait-point
  // primitives (module code running on the main thread wraps blocking
  // syscalls; workers and pool execs bind through BindExec).
  t_boundVm = this;
  RecordNativeStackFloor(E());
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
  jit::JitStatsInitFromEnv();
  // Capture-only native-site evidence for operator new failures (see
  // crash_dump.h): an opaque std::bad_alloc escaping a worker currently
  // dies at the scheduler fatal with no site attribution.
  lang::vm::InstallAllocFailureHandler();
  maxFrameDepth_ = static_cast<size_t>(ResolveEnvLimit("AL_RECURSION_LIMIT", kDefaultMaxRecursionDepth));
  maxWaitDriveDepth_ = static_cast<size_t>(ResolveEnvLimit("AL_CO_WAIT_CHAIN_DEPTH", kDefaultMaxWaitDriveDepth));
  // See the Compiler-ctor comment: the constructing thread is the main
  // thread; recording it here avoids a race with pre-Run pool-exec binding.
  mainThreadId_ = std::this_thread::get_id();
  // This thread is the coordinator: bind it for the native wait-point
  // primitives (module code running on the main thread wraps blocking
  // syscalls; workers and pool execs bind through BindExec).
  t_boundVm = this;
  RecordNativeStackFloor(E());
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
  // Free raw stdout resume states the drain callback left behind: writers
  // woken from an EAGAIN park but never re-scheduled before shutdown (main
  // finished first) hold their state only through the pending-resume
  // registry - the wrapper that owned it was deleted at the unwrap in
  // StdoutWritableCallback. Must run before the GC heap walk so a state that
  // is ALSO still wrapped on its frame is freed exactly once (the walk only
  // frees wrapped entries).
  std::vector<StdoutWriteState *> staleResumeStates;
  {
    std::lock_guard<std::mutex> lock(stdoutStateMutex_);
    staleResumeStates.swap(pendingStdoutResumeStates_);
  }
  for (auto *st : staleResumeStates) {
    // Validate against the lifecycle audit before freeing: a state already
    // freed on another path (or a pointer never allocated by the state's
    // allocator) reaching this registry must not abort the process inside
    // libmalloc - skip it, report it, and let the flushed audit ring name
    // the path that freed it.
    if (!StdoutStateAuditIsLive(st)) {
      StdoutStateAuditReportStale(st, "teardown-stale-resume");
      continue;
    }
    StdoutStateAuditFree(st, "teardown-stale-resume");
    delete st;
  }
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
    if (hf->coroNativeContext.load(std::memory_order_relaxed) == nullptr) {
      return;
    }
    // Only free if CoroBlock wrapped it in an entry (coroNativeContextWrapped
    // flag set). Raw contexts (no cleanup registered, or already unwrapped by
    // CoroUnblock) are left alone - their native module owns them.
    if (hf->coroNativeContextWrapped.load(std::memory_order_relaxed)) {
      auto *entry = static_cast<CoroNativeContextEntry *>(hf->coroNativeContext.load(std::memory_order_relaxed));
      if (entry->cleanup != nullptr) {
        // Teardown path (same containment contract as RunExitHandlers): a
        // throwing module cleanup is reported and must not abort the
        // release sweep it runs inside.
        LangParkInfo info{};
        info.structSize = sizeof(LangParkInfo);
        info.ctx = entry->ctx;
        info.reason = LANG_PARK_RELEASE_SHUTDOWN;
        try {
          entry->cleanup(entry->ownerApi, &info);
        } catch (const std::exception &e) {
          std::fprintf(stderr, "[FATAL] coroutine native cleanup failed: %s\n", e.what());
        } catch (...) {
          std::fprintf(stderr, "[FATAL] coroutine native cleanup failed: unknown error\n");
        }
      }
      delete entry;
      hf->coroNativeContext.store(nullptr, std::memory_order_relaxed);
      hf->coroNativeContextWrapped.store(false, std::memory_order_relaxed);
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
      LangParkInfo info{};
      info.structSize = sizeof(LangParkInfo);
      info.ctx = entry->ctx;
      info.reason = LANG_PARK_RELEASE_SHUTDOWN;
      try {
        entry->cleanup(entry->ownerApi, &info);
      } catch (const std::exception &e) {
        std::fprintf(stderr, "[FATAL] coroutine native cleanup failed: %s\n", e.what());
      } catch (...) {
        std::fprintf(stderr, "[FATAL] coroutine native cleanup failed: unknown error\n");
      }
    }
    delete entry;
  }
  // The shutdown sweep is the last owner of stdout resume states. The audit
  // flush stays silent on disk for clean runs (an anomalous teardown already
  // flushed through the skip path); a forensics session forces the full
  // per-run flush with AL_STDOUT_AUDIT=1.
  if (std::getenv("AL_STDOUT_AUDIT") != nullptr) {
    StdoutStateAuditFlush("teardown-end");
  }
}

VMExec::~VMExec() {
  // Per-executor JIT state: traces cached by this executor's recordings and
  // the recorder itself. Worker execs (MnWorkerLoop) and pool execs
  // (EnsureExecBound) are deleted without any other JIT cleanup, so this
  // destructor is their only release path; the main thread's execDefault_
  // reaches here with the fields already nulled by ~VM/EmergencyReleaseAll.
  jitTraceCache_.ForEach([](const uint64_t &key, jit::Trace *&trace) { delete trace; });
  jitTraceCache_.Clear();
  delete jitRecorder_;
  jitRecorder_ = nullptr;
}

void VM::EmergencyReleaseAll() {
  // Idempotent worker shutdown for exit()-from-ALang paths that skip ~VM:
  // workers must not be mid-slice while the wholesale heap release below
  // runs (same exit-time dead-object family as in ~VM).
  MnShutdownWorkers(false);
#ifdef _WIN32
  // Join the pipe-stdin reader thread FIRST: it touches stdinMutex_-guarded
  // queue state and posts to the event loop, none of which may outlive this.
  StopStdinPipeReader();
#endif
  // Shutdown stdout flush FIRST: parked writers' remainders must be pushed
  // and fd 1 restored to blocking before anything frees the park registry
  // (see RestoreStdoutAtExit - the blocking restore is what keeps the kernel
  // from discarding a just-completed nonblocking write's tail at exit).
  RestoreStdoutAtExit();
  // Detached module background threads (async connect/DNS/work-queue
  // completions) may still be mid-flight: from here on they must not touch
  // the api structs or the event loop.
  MarkModuleShutdownLatch();
  // Modules release their process-wide resources before any GC object is freed.
  RunShutdownCallbacks();
  ReapManagedProcesses();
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
    f.traceLocalHook = Slot();
  }
  moduleVarsMirror_.clear();
  moduleCache_.clear();
  E().openUpvalues_ = nullptr;
  E().exceptionHandlers_.clear();
  E().thrownValue_ = Slot();
  E().transportedException_ = Exception();
  E().coroExceptionValue_ = Slot();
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
  currentForDump_ = nullptr;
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
    // entry.api is the Public() view: it aliases the first member of the
    // owning ModuleApiState allocation, so it must be deleted through that
    // owner type to pair with the new that created it.
    delete ModuleApiState::From(entry.api);
  }
  nativeModuleCache_.clear();
}

VM::~VM() {
  // Unbind this thread first: after the destructor runs, a stale coordinator
  // binding would let a later native wait point resolve a dead scheduler.
  if (t_boundVm == this) {
    t_boundVm = nullptr;
  }
  // Host-teardown gate first: this VM's slot releases (and any finalizer
  // cascades) must not touch the collector's thread-local batches, whose
  // destructors may already have run by the time exit()-window destruction
  // reaches us (the gc-cycle embed teardown crash family).
  GcCollector::instance().SetEmbedTeardown();
  // Embedded-host opt-in crash forensics (AL_CRASH_FORENSICS=1).
  lang::vm::InstallEmbeddedForensics();
  // Stop and join the M:N workers BEFORE any heap teardown: a worker still
  // running a slice (a TimerLoop iteration mid-for-in, say) touches objects
  // ReleaseAll frees below - the exit-time dead-object unref family. The
  // call is idempotent (no-op when the panic path already shut them down;
  // no-op when M:N never started).
  MnShutdownWorkers(false);
#ifdef _WIN32
  // Join the pipe-stdin reader thread FIRST: it touches stdinMutex_-guarded
  // queue state and posts to the event loop, none of which may outlive this.
  StopStdinPipeReader();
#endif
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
  // Modules release their process-wide resources before any GC object is freed.
  RunShutdownCallbacks();
  // Closing the guardian channel ends the guardian: it kills whatever is
  // still registered, which is the last line of defense for a child a
  // finalizer failed to stop.
#if !defined(_WIN32)
  ShutdownProcessGuardian();
#endif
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
  // Frame-leak scan (AL_FRAME_LEAK_SCAN=1): pick a completed coroutine frame
  // that survived the run (refcount still positive) and run the dead-object
  // holder census on it - the raw-pointer locator the SLABDEAD bust uses,
  // pointed at a LIVE object. Names every C++/slab holder of the frame.
  if (std::getenv("AL_FRAME_LEAK_SCAN") != nullptr) {
    size_t leakedFrames = 0;
    GcHeader *leakVictim = nullptr;
    int leakResidual = 0;
    GcCollector::instance().ForEachObject([&](GcHeader *h) {
      if (h->type != GcType_HeapFrame) {
        return;
      }
      auto *hf = reinterpret_cast<HeapFrame *>(h);
      const int rc = hf->refcount.load(std::memory_order_relaxed) & ~kInternedFlag;
      if (hf->state == CORO_DONE && hf->finishBookkeeping.load(std::memory_order_relaxed) && rc > 0) {
        ++leakedFrames;
        if (leakVictim == nullptr) {
          leakVictim = h;
          leakResidual = rc;
        }
      }
    });
    std::fprintf(stderr, "[FRAMELEAK] leaked done frames total=%zu\n", leakedFrames);
    if (leakVictim != nullptr) {
      std::fprintf(stderr, "[FRAMELEAK] scanning holders of leaked done frame %p rc=%d\n", (void *)leakVictim,
                   leakResidual);
      auto *leakHf = reinterpret_cast<HeapFrame *>(leakVictim);
      auto inQueue = [&](const auto &q, const char *name) {
        const size_t n = std::count(q.begin(), q.end(), leakHf);
        if (n > 0) {
          std::fprintf(stderr, "[FRAMELEAK]   in %s: %zu entr%s (queue len %zu)\n", name, n, n == 1 ? "y" : "ies",
                       q.size());
        }
      };
      inQueue(readyQueue_, "readyQueue_");
      inQueue(stdinBlockedCoros_, "stdinBlockedCoros_");
      inQueue(stdoutBlockedCoros_, "stdoutBlockedCoros_");
      if (sched_ != nullptr) {
        std::lock_guard<std::mutex> lock(sched_->mu_);
        inQueue(sched_->globalQueue_, "globalQueue_");
        for (size_t qi = 0; qi < sched_->localQueues_.size(); ++qi) {
          inQueue(sched_->localQueues_[qi], "localQueues_[]");
        }
        {
          const size_t n = std::count(sched_->inFlightDrives_.begin(), sched_->inFlightDrives_.end(), leakHf);
          if (n > 0) {
            std::fprintf(stderr, "[FRAMELEAK]   in inFlightDrives_: %zu entries (len %zu)\n", n,
                         sched_->inFlightDrives_.size());
          }
        }
      }
      {
        std::lock_guard<std::mutex> lock(externalSubmitMutex_);
        inQueue(externalSubmitCoros_, "externalSubmitCoros_");
      }
      {
        std::lock_guard<std::mutex> lock(parkedCorosMutex_);
        inQueue(nativeParkedCoros_, "nativeParkedCoros_");
      }
      {
        std::lock_guard<std::mutex> lock(pendingWakesMutex_);
        inQueue(pendingWakes_, "pendingWakes_");
      }
      // GC-object slot holders: walk every heap object's child slots and
      // count direct references to the leaked frame.
      size_t slotHolders = 0;
      GcCollector::instance().ForEachObject([&](GcHeader *h) {
        ForEachGcChild(
          this, h,
          [&](const Slot &s) {
            if (s.GcPtr() == leakHf) {
              ++slotHolders;
              if (h->type == GcType_Object) {
                std::fprintf(stderr, "[FRAMELEAK]   slot holder: %p type=%d cls=%s\n", (void *)h,
                             static_cast<int>(h->type), reinterpret_cast<Object *>(h)->className.c_str());
              } else {
                std::fprintf(stderr, "[FRAMELEAK]   slot holder: %p type=%d\n", (void *)h, static_cast<int>(h->type));
              }
            }
          },
          [&](GcHeader *ch, bool) {
            if (ch == leakHf) {
              ++slotHolders;
              std::fprintf(stderr, "[FRAMELEAK]   header holder: %p type=%d\n", (void *)h, static_cast<int>(h->type));
            }
          });
      });
      std::fprintf(stderr, "[FRAMELEAK]   gc-object slot holders total=%zu\n", slotHolders);
      {
        auto *vhf = reinterpret_cast<HeapFrame *>(leakVictim);
        for (size_t fi = 0; fi < vhf->stack.size() && fi < 4; ++fi) {
          auto &f = vhf->stack[fi];
          for (size_t vi = 0; vi < f.vars.size(); ++vi) {
            if (f.vars[vi].GcPtr() != nullptr && f.vars[vi].GcPtr() != leakVictim) {
              std::fprintf(stderr, "[FRAMELEAK]   victim stack[%zu].vars[%zu] -> %p (heapframe? %d)\n", fi, vi,
                           (void *)f.vars[vi].GcPtr(), f.vars[vi].GcPtr()->type == GcType_HeapFrame ? 1 : 0);
            }
          }
        }
      }
      VM::DumpDeadObjectHolders(leakVictim);
    } else {
      std::fprintf(stderr, "[FRAMELEAK] no leaked done frame found\n");
    }
  }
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
    f.traceLocalHook = Slot();
  }
  moduleVarsMirror_.clear();
  moduleCache_.clear();
  E().openUpvalues_ = nullptr;  // Upvalue objects are owned by upvaluePool_
  E().exceptionHandlers_.clear();
  E().thrownValue_ = Slot();
  E().transportedException_ = Exception();
  E().coroExceptionValue_ = Slot();
  traceHook_ = Slot();  // May hold a CallableExt; clear before final sweep
  stringPool_.Clear();
  CleanupCoroNativeContexts();
  // Leak canary: capture the native-held registry BEFORE the clears below -
  // this is the last window with per-object C++ attribution (the census in
  // ReleaseAll runs after the clears).
  GcCollector::instance().CaptureLeakCanaryNativeHeld();
  ClearCallResultRetainers();  // Clear thread-local retainer set before ReleaseAll
  ClearNativeHeldRefs();       // Drop native-holder sweep visibility before ReleaseAll
  ClearNativeHeldCallables();  // Drop native-held closure roots before ReleaseAll
  // Free pool-thread execs (EnsureExecBound): EmergencyReleaseAll (the
  // exit()/std::exit path) does the same, but the normal ~VM path never ran
  // it, leaking every pool exec's frame stack on a clean teardown. The
  // module-API host contract guarantees no host thread executes ALang past
  // Run()'s return, so the execs are idle here; GC objects their frames may
  // still reference are freed unconditionally by ReleaseAll below.
  for (auto *pe : poolExecs_) {
    delete pe;
  }
  poolExecs_.clear();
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
    // Same owner-type delete as above: entry.api aliases the first member of
    // its owning ModuleApiState allocation.
    delete ModuleApiState::From(entry.api);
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
  currentForDump_ = nullptr;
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
VM *VM::currentForDump_ = nullptr;
thread_local VMExec *VM::t_exec = nullptr;
thread_local VM *VM::t_boundVm = nullptr;

// Async preemption: the per-executor flag set by the SIGURG handler and
// consumed by RunCoroSlice's slice-cadence check. Both routes land on the
// owning thread's executor flag (E() resolves per-thread: t_exec for bound
// workers/pool threads, execCtx_ for the coordinator whose t_exec stays
// null), so a broadcaster can reach every executor cross-thread and the
// per-thread read-modify-write stays confined to the owning thread. The
// atomic ops are async-signal-safe for the SIGURG handler route; the stores
// are relaxed because the consuming thread is the flag's only reader.

void VM::FlagThreadAsyncPreempt() {
  VM *vm = t_boundVm;
  if (vm != nullptr) {
    vm->E().asyncPreempt_.store(1, std::memory_order_relaxed);
  }
}

bool VM::ConsumeThreadAsyncPreempt() {
  VM *vm = t_boundVm;
  if (vm == nullptr) {
    return false;
  }
  return vm->E().asyncPreempt_.exchange(0, std::memory_order_relaxed) != 0;
}

// Hook slot defined in module_api.cc (LangModuleApi::SetWindowResizeHook).
// A module registers here to receive console window-resize records instead
// of losing them to the drain below. Declared at lang::vm scope (outside the
// anonymous namespace below) so it links against the external definition.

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

void VM::RevokeExitHandlersForNs(Object *ns, uint64_t maxGen) {
  if (ns == nullptr) {
    return;
  }
  exitHandlers_.erase(
    std::remove_if(exitHandlers_.begin(), exitHandlers_.end(),
                   [ns, maxGen](const ExitHandlerEntry &e) { return e.ownerNs == ns && e.nsGen <= maxGen; }),
    exitHandlers_.end());
}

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
    const Slot &handlerSlot = it->fn;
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
      // The frame carries the running closure's identity (an independent
      // reference): an own-name read inside the body compiles to LoadSelf,
      // which reads the running closure off this field.
      callable->retain();
      funcFrame.retainedCallable = Slot::Function(callable);
      funcFrame.vars.assign(callCode.symbols.size(), Slot());

      hf->ForceState(CORO_READY);
      hf->stack.push_back(std::move(root));
      hf->stack.push_back(std::move(funcFrame));
      hf->stack.resize(32);
      hf->stackDepth = 2;
      if (memdbg::MemDebugOn()) {
        hf->suspendPc = hf->stack[hf->stackDepth - 1].pc;
        hf->suspendCode = hf->stack[hf->stackDepth - 1].code;
      }

      // readyQueue_ ownership ref (RunCoroUntilDone's cleanup releases it).
      // queuePinned marks it as the entry backing so a re-enqueue never
      // stacks a second reference.
      GcRef(reinterpret_cast<GcHeader *>(hf));
      hf->queuePinned.store(true, std::memory_order_relaxed);
      readyQueue_.push_back(hf);

      LOG_D << "RunExitHandlers: codeIndex=" << codeIndex << ", name=" << callCode.name;
      // Gated mode: cap each handler's wall time (a handler parked on
      // waitSignal(-1) must not hang the exit path). The budget machinery
      // soft-delivers BudgetExceededError into the handler coroutine, the
      // fault ends it, and the loop moves to the next handler.
      const bool handlerBudget = CapabilityGateEnabled();
      const auto savedDeadline = runBudgetDeadline_.load(std::memory_order_relaxed);
      const bool savedHard = timeoutHard_;
      if (handlerBudget) {
        timeoutHard_ = false;
        runBudgetDeadline_.store(std::chrono::steady_clock::now() + std::chrono::milliseconds(kExitHandlerBudgetMs),
                                 std::memory_order_relaxed);
      }
      RunCoroUntilDone(hf);
      if (handlerBudget) {
        runBudgetDeadline_.store(savedDeadline, std::memory_order_relaxed);
        timeoutHard_ = savedHard;
        if (hf->faulted) {
          EmitEvent("exit_handler_timeout",
                    "{\"handler\":\"" + callCode.name + "\",\"limitMs\":" + std::to_string(kExitHandlerBudgetMs) + "}");
          std::cerr << "exit handler '" << callCode.name
                    << "' exceeded the gated-mode wall-clock budget and was cut off" << std::endl;
        }
      }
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
  const bool haveNames = names != nullptr && !names->empty();
  // Eval-frame local stores (import bindings compile to StoreLocal on the
  // eval frame - the compiler pre-registers the module name as a local) never
  // pass through the names dict. Collect the frame's symbol-bound vars so the
  // binding survives the frame pop; without this the next eval cannot resolve
  // the imported module name.
  std::vector<std::pair<const std::string *, Slot *>> varPairs;
  if (E().frame_ != nullptr) {
    const Code &evalCode = codes_[E().frame_->code];
    auto &evalVars = E().frame_->vars;
    for (size_t i = 0; i < evalCode.symbols.size() && i < evalVars.size(); ++i) {
      Slot &slot = evalVars[i];
      if (slot.Type() == SlotInvalid || slot.Type() == SlotVoid || slot.Type() == SlotEnd) {
        continue;
      }
      varPairs.emplace_back(&evalCode.symbols[i], &slot);
    }
  }
  if (!haveNames && varPairs.empty()) {
    return;
  }
  // Sync target: the eval call site's frame. Its reads resolve against its
  // own code symbols + vars and its module context's namespace attrs
  // (FindLoadedName / InstLoadGlobal) - the old fixed codes_[0] target made
  // an eval inside an imported module read that module's namespace while
  // writing the entry module's globals.
  const ssize_t siteDepth = savedDepth > 0 ? static_cast<ssize_t>(savedDepth) - 1 : 0;
  Frame &siteFrame = E().frameStack_[siteDepth];
  Code &siteCode = codes_[siteFrame.code];
  auto syncOne = [&](const std::string &name, Slot &slot) {
    // Values cross by reference: interning here rebuilt every user container
    // string through c_str(), truncating embedded NULs and merging NUL-prefixed
    // dict keys - the caller's data must not be rewritten.
    ssize_t idx;
    auto idxIter = siteCode.symbolIndex.find(name);
    if (idxIter == siteCode.symbolIndex.end()) {
      // Name unknown at the call site. The next eval's compiler seeds its
      // symbol pool from the entry module's table, so unknown names must
      // extend codes_[0] to stay visible across evals. With a module
      // context at the site, the module's own table and namespace attrs
      // also get the value (its reads resolve there).
      ssize_t entryIdx;
      auto entryIter = codes_[0].symbolIndex.find(name);
      if (entryIter == codes_[0].symbolIndex.end()) {
        entryIdx = static_cast<ssize_t>(codes_[0].symbols.size());
        codes_[0].symbols.emplace_back(name);
        codes_[0].symbolIndex[name] = entryIdx;
        E().frameStack_[0].SymbolIndex()[name] = entryIdx;
        InternCodeSymbols(0);
      } else {
        entryIdx = entryIter->second;
      }
      auto &entryVars = E().frameStack_[0].vars;
      if (static_cast<size_t>(entryIdx) >= entryVars.size()) {
        entryVars.resize(entryIdx + 1);
      }
      entryVars[static_cast<size_t>(entryIdx)] = slot;
      if (siteFrame.moduleObject != nullptr && siteFrame.code != 0) {
        const size_t modIdx = siteFrame.moduleObject->classCodeIndex;
        if (modIdx < codes_.size() && codes_[modIdx].symbolIndex.find(name) == codes_[modIdx].symbolIndex.end()) {
          codes_[modIdx].symbols.emplace_back(name);
          codes_[modIdx].symbolIndex[name] = static_cast<ssize_t>(codes_[modIdx].symbols.size()) - 1;
          InternCodeSymbols(modIdx);
        }
        auto globalLock = LockGlobalVars();
        siteFrame.moduleObject->attrs.Insert(InternName(name), slot);
      }
      return;
    }
    idx = idxIter->second;
    if (static_cast<size_t>(idx) >= siteFrame.vars.size()) {
      siteFrame.vars.resize(idx + 1);
    }
    siteFrame.vars[static_cast<size_t>(idx)] = slot;
    if (siteFrame.moduleObject != nullptr) {
      // Write the site's namespace attrs directly: SyncModuleAttr
      // self-guards on the CURRENT frame's module context, which is the
      // eval frame (no module context) and would silently drop the write.
      auto globalLock = LockGlobalVars();
      siteFrame.moduleObject->attrs.Insert(InternName(name), slot);
    }
  };
  if (haveNames) {
    for (auto &kv : *names) {
      syncOne(kv.first, kv.second);
    }
    E().frame_->names.reset();
  }
  for (auto &p : varPairs) {
    syncOne(*p.first, *p.second);
  }
}

void VM::SyncNamesToDict(Object *dict) {
  if (E().frame_ == nullptr || E().frame_->names == nullptr || E().frame_->names->empty() || dict == nullptr ||
      dict->dictData == nullptr) {
    return;
  }
  for (auto &kv : *E().frame_->names) {
    Slot &slot = kv.second;
    // Values cross faithfully (no intern rewrite: c_str() truncated embedded
    // NULs in user-visible results).
    Slot key = Slot::InternedString(stringPool_.Intern(kv.first));
    dict->dictData->entries[key] = slot;
  }
  E().frame_->names.reset();
}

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
    // Block-scoped slots stay frame-local in BOTH directions: their binding
    // never syncs into the namespace (see InstStoreLocal), so an attrs entry
    // under the same name belongs to a DIFFERENT (root-level) binding -
    // back-filling it here would clobber the block-owned slot mid-flight
    // (a catch variable replacing its exception with a same-name module
    // global, a loop element losing its iteration value).
    if (moduleCode.blockScopedSyms.count(static_cast<ssize_t>(i)) > 0) {
      continue;
    }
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
    std::fprintf(stderr, "[COROTRACE] sync-root hf=%p id=%llu tid=%llx site=%s ticker=%lld\n", (void *)hf,
                 (unsigned long long)hf->logCoroId, (unsigned long long)HeapFrame::TraceTid(), site,
                 (long long)tickerVal);
  }
}

void VM::SyncModuleAttr(const std::string &name, const Slot &slot) {
  if (E().frame_->moduleObject == nullptr) {
    return;
  }
  auto globalLock = LockGlobalVars();
  uint32_t nameId = InternName(name);
  // Hot-reload body re-run: a store to a name the namespace already holds
  // keeps the existing value; the reload driver re-binds callables after the
  // body retires.
  if (E().frame_->reloadPreserveState && E().frame_->moduleObject->attrs.Find(nameId) != nullptr) {
    return;
  }
  E().frame_->moduleObject->attrs.Insert(nameId, slot);
}

// True when `classCodeIndex` or one of its base classes is `target`. The same
// bounded breadth-first walk the parameter class check uses.
static bool ClassChainContains(const StableVector<Code> &codes, size_t classCodeIndex, size_t target) {
  std::vector<size_t> toVisit{classCodeIndex};
  std::set<size_t> visited;
  for (size_t qi = 0; qi < toVisit.size() && qi < 64; ++qi) {
    const size_t cur = toVisit[qi];
    if (cur >= codes.size() || !visited.insert(cur).second) {
      continue;
    }
    if (cur == target) {
      return true;
    }
    for (size_t baseIdx : codes[cur].baseClassCodeIndexes) {
      toVisit.push_back(baseIdx);
    }
  }
  return false;
}

// True when the current frame owns the target object: same module namespace,
// the method receiver itself (this), or an instance of the class the running
// method belongs to. Mirrors the allow-list of the attribute instructions so
// reflection builtins agree on privacy.
bool VM::IsInternalObjectAccess(Object *obj) {
  if (obj == nullptr) {
    return false;
  }
  if (E().frame_->moduleObject == obj) {
    return true;  // Same module, internal access allowed
  }
  // Slot 0 is the receiver only in a class method; in a plain function it is
  // the first parameter, which owns nothing.
  const size_t methodClass = codes_[E().frame_->code].parentClassCodeIndex;
  if (methodClass > 0 && methodClass < codes_.size()) {
    if (!LocalVars().empty() && LocalVars()[0].Type() == SlotObject) {
      Object *thisObj = static_cast<Object *>(LocalVars()[0].GetPtr());
      if (thisObj == obj) {
        return true;  // Same object (this._attr), internal access allowed
      }
    }
    // A method may reach the private members of any instance whose class chain
    // contains the method's own class: sibling instances of the same class from
    // its methods, and subclass instances from a base-class method. A
    // base-class instance reached from a subclass method is not on that chain.
    if (obj->classCodeIndex < codes_.size()) {
      return ClassChainContains(codes_, obj->classCodeIndex, methodClass);
    }
  }
  return false;
}

// True when the header is a module namespace object (its class code is a
// CodeModule) - the identification the cycle collector's island verdict
// breadcrumbs use to name which module graphs an island contains.
bool VM::IsModuleNamespace(const GcHeader *h) const {
  if (h == nullptr || h->type != GcType_Object) {
    return false;
  }
  const auto *o = reinterpret_cast<const Object *>(h);
  return o->classCodeIndex < codes_.size() && codes_[o->classCodeIndex].type == CodeModule;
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
    if (uv->stackPtr == stackPtr && uv->closeState.load(std::memory_order_relaxed) == kUvOpen) {
      return uv;
    }
  }
  Upvalue *uv = upvaluePool_.NewUpvalue();
  uv->stackPtr = stackPtr;
  uv->closeState.store(kUvOpen, std::memory_order_relaxed);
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
  uv->heapValue = source;
  // Publish closed AFTER the value lands (a GC tracer acquire-loads the
  // state: closed traces heapValue, open/closing traces stackPtr - which
  // is null for cell captures and must never be dereferenced).
  uv->closeState.store(kUvClosed, std::memory_order_release);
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

// Closes the single open upvalue aliasing one frame slot (dedupe guarantees
// at most one open upvalue per stack address). Used by the per-iteration
// loop binding isolation: closing at the iteration boundary freezes the
// iteration's final value into the upvalue's heap storage, so the next
// iteration's captures create a fresh upvalue (per-iteration binding
// semantics).
void VM::CloseUpvalueForSlot(Slot *stackPtr) {
  Upvalue *uv = E().openUpvalues_;
  Upvalue *prev = nullptr;
  while (uv != nullptr) {
    Upvalue *next = uv->next;
    if (uv->stackPtr == stackPtr && uv->closeState.load(std::memory_order_relaxed) == kUvOpen) {
      uv->CloseNow();
      uv->next = nullptr;
      if (prev == nullptr) {
        E().openUpvalues_ = next;
      } else {
        prev->next = next;
      }
      uv->release();
      break;
    }
    prev = uv;
    uv = next;
  }
}

void VM::CloseUpvaluesForFrame(Frame *frame) {
  Slot *varsStart = frame->vars.data();
  Slot *varsEnd = varsStart + frame->vars.size();
  Upvalue *uv = E().openUpvalues_;
  Upvalue *prev = nullptr;
  while (uv != nullptr) {
    Upvalue *next = uv->next;
    if (uv->stackPtr >= varsStart && uv->stackPtr < varsEnd) {
      // Concurrent-safe materialize (pin drain + publish, see Upvalue::CloseNow).
      uv->CloseNow();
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

void VM::InitEventLoop() {
  eventLoop_ = lang::NewEventLoop();
  lang::SetDefaultEventLoop(eventLoop_);
#ifdef _WIN32
  // The loop owned by this VM is the one the resize sweep drains against
  // (see gResizeSweepVm): RunEventLoop always runs on this VM's loop. The
  // registry itself is Windows-only (console resize records do not exist on
  // POSIX - the kernel delivers SIGWINCH directly).
  SetResizeSweepVm(this);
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
// Push a new frame for block.
// The code of block can be accessed by offset.

}  // namespace vm
}  // namespace lang
