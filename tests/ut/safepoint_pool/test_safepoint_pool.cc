// GC safepoint coverage for pool-thread executors: ALang code driven on
// non-scheduler threads via CallFunctionAndReturn (the module-API host /
// callback path, historically http chunk callbacks on BlockingWorkQueue
// threads). No in-tree module currently executes ALang on a pool thread (all
// completions are marshalled back to the event loop), so this UT constructs
// the scenario directly through the SafepointPoolTestAccess seam.
//
// Two probes:
//   1. TestFreshExecCallReturns: the FIRST call on a fresh pool exec must
//      return. A fresh VMExec starts with an empty frame stack, so the called
//      function's frame sits at depth 1 and its InstReturnVal takes the
//      module-return branch (no pop); the nested dispatch loop's outer
//      condition (frameDepth_ > savedFrameDepth) then never terminates.
//   2. TestPoolMutationDuringMark: pool execs mutating a shared module-global
//      list must be fenced by the GC safepoint barrier. The main thread churns
//      allocations (forced GC via AL_GC_THRESHOLD=1 set in main) while pool
//      threads append to the same list from CallFunctionAndReturn. Without
//      pool membership in the safepoint quorum, the marker iterates the list's
//      buffer concurrently with push_back reallocations (use-after-free under
//      ASan, torn Slot reads in release builds).
//
// The churn loop re-creates the shared list periodically so its vector is in
// a growth (realloc-heavy) phase most of the time - the realloc is what turns
// the mark/mutate race into a hard use-after-free instead of a benign miss.
//
// Written in C++ (not ALang) because it must drive raw OS threads executing
// bytecode through the VM internals - unrepresentable in ALang tests.

#include "vm/vm.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#include "compiler/compiler.h"
#include "lexer/lexer.h"
#include "parser/parser.h"

#if defined(_WIN32) && defined(GetObject)
// wingdi.h maps GetObject to GetObjectA/W and this test reads a module
// namespace through Slot::GetObject. The executor chain includes windows.h
// after slot.h on this TU, so drop the macro again here; nothing in the
// test calls the Win32 GetObject entry point.
#undef GetObject
#endif

using lang::compiler::Code;
using lang::compiler::Compiler;
using lang::lexer::Lexer;
using lang::parser::Parser;
using lang::vm::Object;
using lang::vm::Slot;
using lang::vm::SlotInt;
using lang::vm::VM;

namespace {

// Portability helper: MSVC has no POSIX setenv.
void SetEnvVar(const char *name, const char *value) {
#ifdef _WIN32
  _putenv_s(name, value);
#else
  setenv(name, value, 1);
#endif
}

}  // namespace

namespace lang {
namespace vm {
// Friend seam declared in vm.h. Defined here (and only here).
struct SafepointPoolTestAccess {
  static void EnsurePoolExec(VM &vm) { vm.EnsureExecBound(); }

  // Host handshake: pairs with the release store in Run() that publishes the
  // module namespace, scheduler and mainCoro_.
  static bool RunReady(VM &vm) { return vm.runReady_.load(std::memory_order_acquire); }

  // The entry module's namespace object (moduleCache_[0], populated at the
  // very start of Run()). Passing it as the call's moduleObject makes the
  // callback resolve module globals (gShared) through the same attrs table
  // the main thread's module frame uses.
  static Object *EntryModuleObject(VM &vm) {
    auto it = vm.moduleCache_.find(0);
    if (it == vm.moduleCache_.end() || it->second.Type() != lang::vm::SlotObject) {
      return nullptr;
    }
    return it->second.GetObject();
  }

  static size_t FindCodeIndex(VM &vm, const std::string &name) {
    for (size_t i = 0; i < vm.codes_.size(); ++i) {
      if (vm.codes_[i].name == name) {
        return i;
      }
    }
    return static_cast<size_t>(-1);
  }

  static Slot CallPool(VM &vm, size_t codeIndex, Object *moduleObject, const std::vector<Slot> &args) {
    // No closure anchor: the pooled programs are plain module functions with
    // no own-name reads, and there is no callable slot at this seam.
    return vm.CallFunctionAndReturn(codeIndex, moduleObject, nullptr, args, Slot());
  }

  // Promotion introspection: the executor count the barrier arithmetic uses
  // (totalWorkers_) and the form flags, read through the friend seam.
  static int TotalWorkers(VM &vm) { return vm.sched_ != nullptr ? vm.sched_->totalWorkers_ : -1; }
  static bool Parallel(VM &vm) { return vm.mnParallel_; }
  static bool Lazy(VM &vm) { return vm.mnLazy_; }

  // The module-API "run this function to completion" entry (child coroutine,
  // blocking natives allowed). Public on VM; routed through the seam for
  // uniformity.
  static Slot RunToCompletion(VM &vm, size_t codeIndex, Object *moduleObject, const std::vector<Slot> &args) {
    return vm.RunFunctionToCompletion(codeIndex, moduleObject, nullptr, args);
  }

  // Quorum handoffs raised by a pool participant, cumulative over the VM's
  // lifetime: Run() rebuilds the scheduler on every call, so the per-run
  // barrier state is gone once Run() has returned.
  static long long PoolHandoffs(VM &vm) { return vm.poolHandoffCount_.load(std::memory_order_relaxed); }
};
}  // namespace vm
}  // namespace lang

using lang::vm::SafepointPoolTestAccess;

// Owns the compile pipeline: the parser's expression pool backs identifier
// strings that survive into Compiler::codes(), so the Parser must outlive the
// VM construction (same lifetime shape as the cli runner). Member order
// guarantees reverse destruction.
struct CompiledProgram {
  Lexer lexer;
  Parser parser;
  Compiler compiler;

  explicit CompiledProgram(const char *source) : lexer(source), parser(&lexer), compiler(&parser) {
    Compiler::SetBytecodeCacheEnabled(false);
    parser.ParseCode();
    compiler.Compile();
  }

  const lang::vm::StableVector<Code> &codes() const { return compiler.codes(); }
};

// Probe 1: a plain function call on a fresh pool exec must complete. The
// watchdog thread detects the dispatch-loop spin (the call never returns)
// without hanging the whole UT: the spin thread is detached and the assert
// aborts the process.
static void TestFreshExecCallReturns() {
  CompiledProgram prog(R"AL(
function ProbeFn(x) {
    return x + 1
}
)AL");
  VM vm(std::vector<Code>(prog.codes().begin(), prog.codes().end()), "<safepoint-pool-ut>");
  size_t fnIdx = SafepointPoolTestAccess::FindCodeIndex(vm, "ProbeFn");
  assert(fnIdx != static_cast<size_t>(-1));

  std::atomic<bool> done{false};
  std::thread pooler([&]() {
    SafepointPoolTestAccess::EnsurePoolExec(vm);
    Slot r = SafepointPoolTestAccess::CallPool(vm, fnIdx, nullptr, {Slot::Int(41)});
    assert(r.Type() == SlotInt && r.GetInt() == 42);
    done.store(true, std::memory_order_release);
  });

  // Watchdog: bounded wait (keep the whole UT under the runner's 10s budget).
  for (int waitedMs = 0; waitedMs < 2500 && !done.load(std::memory_order_acquire); waitedMs += 10) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  if (!done.load(std::memory_order_acquire)) {
    pooler.detach();
    std::fprintf(stderr, "FAIL: fresh-exec CallFunctionAndReturn never returned (nested dispatch-loop spin)\n");
    assert(false && "fresh-exec call spins in the nested dispatch loop");
  }
  pooler.join();
  std::printf("  PASS: fresh-exec call returns\n");
}

// Probe 2: pool execs appending to module-reachable lists while the main
// thread forces GC rounds. Any pool mutation not fenced by the safepoint
// barrier races the marker over the list's reallocated buffer. Each pool
// thread appends to its OWN list (gLists[t]): concurrent push_back from
// multiple OS threads into one C++ vector is an allocator-level race and
// not an ALang semantic - the real defect shape is a single pool thread
// mutating a container (its connection buffer, its callback state) while
// the collector marks it. The main-thread churn list (gShared) keeps the
// mark phase long. Parameterized over the scheduler mode: parallel
// (workers + main) and single worker (main alone in the quorum, the
// unified-barrier path).
static void PoolChurnProbe(const char *label, int maxProcs, int poolThreads, int churnIters) {
  SetEnvVar("AL_CO_MAXPROCS", std::to_string(maxProcs).c_str());
  std::string source = R"AL(
gShared = []
gLists = [[], [], [], []]

function PoolCallback(t, i) {
    gLists[t].append([i, %"p{i}"])
    return i
}

n = 0
while n < )AL";
  source += std::to_string(churnIters);
  source += R"AL( {
    gShared.append([n, %"c{n}"])
    if gShared.len > 4096 {
        gShared = []
    }
    n = n + 1
}
)AL";
  CompiledProgram prog(source.c_str());
  VM vm(std::vector<Code>(prog.codes().begin(), prog.codes().end()), "<safepoint-pool-ut>");
  size_t cbIdx = SafepointPoolTestAccess::FindCodeIndex(vm, "PoolCallback");
  assert(cbIdx != static_cast<size_t>(-1));

  std::atomic<bool> stop{false};
  std::atomic<int> callbacksDone{0};
  // Host contract: the pool threads must finish their ALang execution before
  // Run() returns - Run()'s epilogue tears the scheduler down
  // (MnShutdownWorkers deletes sched_), and an in-flight pool call racing
  // that delete is a use-after-free BY CONTRACT, not a VM defect. The churn
  // loop is sized to outlast the pool threads' fixed callback budget, so
  // they exit on their own before the main module completes.
  constexpr int64_t kCallbacksPerThread = 15000;
  std::vector<std::thread> poolers;
  for (int t = 0; t < poolThreads; ++t) {
    poolers.emplace_back([&, t]() {
      SafepointPoolTestAccess::EnsurePoolExec(vm);
      // Startup handshake: wait until Run() has published the entry module
      // (runReady_ release-stores after the module frame, namespace and
      // scheduler are all in place - the acquire load establishes the
      // happens-before edge for reading them from here).
      while (!stop.load(std::memory_order_acquire) && !SafepointPoolTestAccess::RunReady(vm)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      Object *mod = SafepointPoolTestAccess::EntryModuleObject(vm);
      if (mod == nullptr) {
        assert(false && "entry module object not available");
      }
      int64_t i = 0;
      bool ready = false;
      // The mainCoro_ handshake only covers frame construction; the module's
      // first instructions (gShared = []) may not have run yet. A callback
      // racing that store sees NameError - a probe startup artifact, not the
      // defect under test - so retry until the module is initialized.
      for (int attempt = 0; attempt < 5000 && !stop.load(std::memory_order_acquire); ++attempt) {
        try {
          Slot r = SafepointPoolTestAccess::CallPool(vm, cbIdx, mod, {Slot::Int(t), Slot::Int(0)});
          assert(r.Type() == SlotInt && r.GetInt() == 0);
          ready = true;
          break;
        } catch (lang::vm::NameError &) {
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
      }
      assert(ready && "module globals never became visible to the pool exec");
      while (!stop.load(std::memory_order_acquire) && i < kCallbacksPerThread) {
        Slot r = SafepointPoolTestAccess::CallPool(vm, cbIdx, mod, {Slot::Int(t), Slot::Int(i)});
        assert(r.Type() == SlotInt && r.GetInt() == i);
        ++i;
        callbacksDone.fetch_add(1, std::memory_order_relaxed);
        // Jitter so the pool appends land at varied phases of each mark.
        if ((i & 7) == static_cast<int64_t>(t)) {
          std::this_thread::sleep_for(std::chrono::microseconds(40));
        }
      }
    });
  }

  auto t0 = std::chrono::steady_clock::now();
  vm.Run();
  auto runMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();

  stop.store(true, std::memory_order_release);
  for (auto &t : poolers) {
    t.join();
  }
  std::printf("  PASS: %s churn run %lld ms, pool callbacks %d (no crash/UAF during mark)\n", label, (long long)runMs,
              callbacksDone.load(std::memory_order_relaxed));
  assert(callbacksDone.load(std::memory_order_relaxed) > 100 && "pool callbacks made progress");
}

// Probe 3: a pool exec driving a child coroutine to completion
// (VM::RunFunctionToCompletion - spawns a fresh child coroutine and runs it
// to completion, blocking natives allowed). The pool thread must park while the coordinator
// (single worker, via the external-submit mailbox) or the scheduler workers
// (parallel) advance the child; before the rework the pool caller fell into
// the coordinator's nested pump (readyQueue_ iteration, event-loop pumping)
// on a non-coordinator thread and polluted the safepoint count.
static void TestPoolRunToCompletion(const char *label, int maxProcs) {
  SetEnvVar("AL_CO_MAXPROCS", std::to_string(maxProcs).c_str());
  std::string source = R"AL(
gShared = []

function SlowSum(n) {
    acc = 0
    i = 0
    while i < n {
        acc = acc + i
        i = i + 1
    }
    return acc
}

k = 0
while k < 180000 {
    gShared.append([k, %"c{k}"])
    if gShared.len > 4096 {
        gShared = []
    }
    k = k + 1
}
)AL";
  CompiledProgram prog(source.c_str());
  VM vm(std::vector<Code>(prog.codes().begin(), prog.codes().end()), "<safepoint-pool-ut>");
  size_t sumIdx = SafepointPoolTestAccess::FindCodeIndex(vm, "SlowSum");
  assert(sumIdx != static_cast<size_t>(-1));

  std::atomic<bool> stop{false};
  std::atomic<int> drivesDone{0};
  std::thread pooler([&]() {
    SafepointPoolTestAccess::EnsurePoolExec(vm);
    while (!stop.load(std::memory_order_acquire) && !SafepointPoolTestAccess::RunReady(vm)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Object *mod = SafepointPoolTestAccess::EntryModuleObject(vm);
    assert(mod != nullptr && "entry module object not available");
    for (int round = 0; round < 2 && !stop.load(std::memory_order_acquire); ++round) {
      const int64_t n = 20000;
      Slot r = SafepointPoolTestAccess::RunToCompletion(vm, sumIdx, mod, {Slot::Int(n)});
      const int64_t want = (n - 1) * n / 2;
      assert(r.Type() == SlotInt && r.GetInt() == want);
      drivesDone.fetch_add(1, std::memory_order_relaxed);
    }
  });

  vm.Run();
  pooler.join();
  assert(drivesDone.load(std::memory_order_relaxed) == 2 && "pool RunFunctionToCompletion drives completed");
  std::printf("  PASS: %s pool RunFunctionToCompletion x2\n", label);
}

// Probe: lazy promotion (the DEFAULT form). AL_CO_MN=1 starts single; the
// first `co` spawn promotes to the ceiling mid-Run. The spawned coroutine's
// result must be exact (the script's own asserts run inside the child), the
// post-promotion executor count must equal the ceiling, and the churn
// volume must not wedge the barrier (a quorum arithmetic mistake would
// stall every later round).
static void LazyPromotionProbe(const char *label, int ceiling) {
  SetEnvVar("AL_CO_MN", "1");
  SetEnvVar("AL_CO_MAXPROCS", std::to_string(ceiling).c_str());
  std::string source = R"AL(
function Spin(n) {
    acc = 0
    i = 0
    while i < n {
        acc = acc + i % 7
        i = i + 1
    }
    return acc
}
gOut = []
h = co Spin(200000)
pre = []
k = 0
while k < 20000 {
    pre.append([k, %"x{k}"])
    if pre.len > 32 {
        pre = []
    }
    k = k + 1
}
gOut.append(h.wait(30000))
gOut.append(Spin(1000))
)AL";
  CompiledProgram prog(source.c_str());
  VM vm(std::vector<Code>(prog.codes().begin(), prog.codes().end()), "<mn-promotion-ut>");
  // MnConfigure runs at Run() start, so the pre-Run state is the class
  // default, and Run()'s epilogue tears the scheduler down - the promotion
  // is only observable BEHAVIORALLY: the script's internal asserts (the
  // spawned coroutine's Spin result, the post-promotion direct call) throw
  // out of Run() on any mismatch, and a wedged promotion (a quorum
  // arithmetic mistake in the executor-count bump) hangs the churn's
  // rounds. The probe passes when Run() completes cleanly.
  vm.Run();
  std::printf("  PASS: %s lazy promotion (ceiling=%d)\n", label, ceiling);
}

// Probe: a pool arrival completes the GC safepoint quorum while the only
// executor sits in a registered native wait. The wait-point protocol counts
// that executor as arrived-equivalent, so no parked executor exists to claim
// the quorum handoff: the pool member must sleep until the executor's wait
// ends, and the executor then arrives and runs the round. A member that
// stayed awake on the handoff flag looped with the scheduler lock held, the
// executor lost the mutex at the end of its wait, and the barrier held
// forever; the sysmon's GC nudge queued on the same lock, so the watchdog
// stayed silent as well.
//
// The executor's wait is the registered-wait form of the main-stall
// simulation knob (native_wait.h): a one-shot at the first drive-loop top of
// the process whose settings are read once, so main() arms the knob and
// this probe runs before every other probe. The watcher thread turns a
// wedged barrier into a FAIL instead of a hung suite.
//
// Host contract (same as the churn probes): the pool thread stops issuing
// calls well before the executor's wait ends, so no call is in flight when
// Run() returns.
static void TestPoolHandoffWithExecutorInNativeWait() {
  SetEnvVar("AL_CO_MAXPROCS", "1");
  // The callback reads no module global: the executor stalls before the
  // module body has run its first store, and a global read would throw.
  // The module body only keeps Run() busy past the pool thread's release.
  std::string source = R"AL(
function PoolAlloc(i) {
    return [i, %"a{i}"].len
}

k = 0
while k < 400000 {
    k = k + 1
}
)AL";
  CompiledProgram prog(source.c_str());
  VM vm(std::vector<Code>(prog.codes().begin(), prog.codes().end()), "<safepoint-pool-ut>");
  size_t cbIdx = SafepointPoolTestAccess::FindCodeIndex(vm, "PoolAlloc");
  assert(cbIdx != static_cast<size_t>(-1));

  constexpr int kExecutorStallMs = 1000;
  constexpr int kPoolWindowMs = 600;
  std::atomic<bool> stop{false};
  std::atomic<bool> probeDone{false};
  std::atomic<int> callbacksDone{0};
  std::thread pooler([&]() {
    SafepointPoolTestAccess::EnsurePoolExec(vm);
    const auto started = std::chrono::steady_clock::now();
    while (!stop.load(std::memory_order_acquire) && !SafepointPoolTestAccess::RunReady(vm)) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Object *mod = SafepointPoolTestAccess::EntryModuleObject(vm);
    assert(mod != nullptr && "entry module object not available");
    int64_t i = 0;
    while (!stop.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() - started < std::chrono::milliseconds(kPoolWindowMs)) {
      // Every call allocates a list and a string; with AL_GC_THRESHOLD=1 the
      // first allocation requests a round, and a later cadence check arrives
      // at the barrier with the executor already counted through its
      // registered wait - the arrival completes the quorum.
      Slot r = SafepointPoolTestAccess::CallPool(vm, cbIdx, mod, {Slot::Int(i)});
      assert(r.Type() == SlotInt && r.GetInt() == 2);
      ++i;
      callbacksDone.fetch_add(1, std::memory_order_relaxed);
      std::this_thread::sleep_for(std::chrono::microseconds(250));
    }
  });
  std::thread watcher([&]() {
    for (int waitedMs = 0; waitedMs < 15000 && !probeDone.load(std::memory_order_acquire); waitedMs += 10) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!probeDone.load(std::memory_order_acquire)) {
      std::fprintf(stderr, "FAIL: pool quorum handoff wedged the GC barrier (handoffs %lld, callbacks %d)\n",
                   SafepointPoolTestAccess::PoolHandoffs(vm), callbacksDone.load(std::memory_order_relaxed));
      std::fflush(stderr);
      assert(false && "pool quorum handoff wedged the GC barrier");
    }
  });

  vm.Run();
  stop.store(true, std::memory_order_release);
  pooler.join();
  probeDone.store(true, std::memory_order_release);
  watcher.join();
  const long long handoffs = SafepointPoolTestAccess::PoolHandoffs(vm);
  assert(callbacksDone.load(std::memory_order_relaxed) > 0 && "pool callbacks made progress");
  assert(handoffs >= 1 && "the pool arrival never completed the quorum");
  std::printf("  PASS: pool quorum handoff with the executor in a registered wait (handoffs %lld, callbacks %d)\n",
              handoffs, callbacksDone.load(std::memory_order_relaxed));
}

int main() {
  // Must precede any VM/GcCollector construction: the collector reads its
  // threshold once at singleton init, and MnConfigure (inside Run()) reads
  // the scheduler knobs. AL_CO_MAXPROCS is re-set per probe (MnConfigure
  // reads it fresh on every Run()).
  SetEnvVar("AL_GC_THRESHOLD", "1");
  // The pool probes pin the EAGER form (AL_CO_MN=2): their scripts are
  // spawn-less, and the lazy default would leave them single-executor.
  SetEnvVar("AL_CO_MN", "2");
  SetEnvVar("AL_CO_MAXPROCS", "4");
  // The main-stall knob is read once, at the first drive-loop top of the
  // process: arm it before any probe runs so the registered-wait handoff
  // probe owns the one-shot stall.
  SetEnvVar("AL_VM_MAIN_STALL_SIM_MS", "1000");
  SetEnvVar("AL_VM_MAIN_STALL_SIM_WAIT", "1");

  std::printf("TestPoolHandoffWithExecutorInNativeWait ...\n");
  TestPoolHandoffWithExecutorInNativeWait();
  SetEnvVar("AL_VM_MAIN_STALL_SIM_MS", "0");
  SetEnvVar("AL_VM_MAIN_STALL_SIM_WAIT", "0");
  std::printf("TestLazyPromotion ...\n");
  LazyPromotionProbe("lazy(ceiling=4)", 4);
  std::printf("TestFreshExecCallReturns ...\n");
  TestFreshExecCallReturns();
  std::printf("TestPoolMutationDuringMarkParallel ...\n");
  PoolChurnProbe("parallel(maxprocs=4)", 4, 3, 500000);
  std::printf("TestPoolMutationDuringMarkSingleWorker ...\n");
  PoolChurnProbe("single-worker(maxprocs=1)", 1, 2, 450000);
  std::printf("TestPoolRunToCompletionParallel ...\n");
  TestPoolRunToCompletion("parallel(maxprocs=4)", 4);
  std::printf("TestPoolRunToCompletionSingleWorker ...\n");
  TestPoolRunToCompletion("single-worker(maxprocs=1)", 1);
  std::printf("all safepoint pool probes passed\n");
  return 0;
}
