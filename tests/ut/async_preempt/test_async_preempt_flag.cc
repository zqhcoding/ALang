// Async-preempt channel coverage: the per-executor preempt flag is the
// cross-thread preemption transport (the sysmon/watchdog set it from the
// outside; the owning thread consumes it at the slice-cadence check and
// ends its slice). It is the ONLY preempt channel on Windows - no signal
// equivalent of pthread_kill(SIGURG) exists there - so the channel must be
// observable without signal delivery at all.
//
// Three probes, driven from an observer thread while the VM thread spins an
// interpreted loop (a live slice on the coordinator executor):
//   1. Consumption: setting a live executor's flag ends at its cadence
//      check - the flag returns to zero within a bounded deadline.
//   2. Broadcast: SignalAllWorkersPreempt marks every registered executor
//      (coordinator exec + all scheduler/pool execs); a tight set/read loop
//      observes at least one flagged (set, not-yet-consumed) executor.
//   3. Liveness: the spun program still completes with the correct result -
//      preemption yields the slice, the scheduler reschedules, no progress
//      is lost.
//
// Written in C++ (not ALang) because it must inspect VMExec internals and
// call VM broadcast from a non-VM thread while Run() blocks on the main
// thread - unrepresentable in ALang tests.

#include "vm/vm_exec.h"
#include "vm/vm.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "compiler/compiler.h"
#include "lexer/lexer.h"
#include "parser/parser.h"

using lang::vm::VM;
using lang::vm::VMExec;

namespace {

// Portability helper: MSVC has no POSIX setenv.
void SetEnvVar(const char *name, const char *value) {
#ifdef _WIN32
  (void)_putenv_s(name, value);
#else
  setenv(name, value, 1);
#endif
}

}  // namespace

namespace lang {
namespace vm {
// Test seam declared (friended) in vm.h; defined only here. Defined inside
// lang::vm so the friend declaration names THIS type (an anonymous-namespace
// struct would be a different type and the friendship would not apply).
struct AsyncPreemptTestAccess {
  static VMExec *MainExec(VM &vm) { return vm.execCtx_; }
  static std::vector<VMExec *> RegisteredExecs(VM &vm) { return vm.RegisteredExecs(); }
  static void SignalAll(VM &vm) { vm.SignalAllWorkersPreempt(); }
};
}  // namespace vm
}  // namespace lang

namespace {
using lang::vm::AsyncPreemptTestAccess;

// Deadline-bounded wait for a predicate over steady-clock; bails out
// immediately when the VM run finishes (the observer must stop touching
// the scheduler after Run's teardown).
template <typename Pred>
bool WaitFor(Pred pred, int deadlineMs, const std::atomic<bool> &vmDone) {
  const auto start = std::chrono::steady_clock::now();
  while (true) {
    if (pred()) {
      return true;
    }
    if (vmDone.load(std::memory_order_acquire)) {
      return false;
    }
    if (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() >
        deadlineMs) {
      return false;
    }
    std::this_thread::yield();
  }
}

// Single-function-mode source: the VM auto-calls the defined function with
// Run's arguments (the embed `compile` + `Run(args)` contract), so the spin
// result comes back as the Run result slot.
// The iteration count is sized to keep a live slice for the probe window
// (microseconds) while the whole run stays well inside the suite's 10s
// per-UT budget - the memdbg node ledger charges every slot destroy, which
// dominates the spin cost.
constexpr const char *kSpinSource =
  "function spin(n) {\n"
  "  i = 0\n"
  "  s = 0\n"
  "  while i < n {\n"
  "    s = s + i\n"
  "    i = i + 1\n"
  "  }\n"
  "  return s\n"
  "}\n";
constexpr long long kSpinN = 20000000LL;
constexpr long long kSpinSum = 199999990000000LL;  // sum(0..19999999)

// Probe 1: flag a live-slice executor and require consumption (flag back to
// zero) at its cadence check within the deadline.
bool TestFlagConsumption(VM &vm, const std::atomic<bool> &vmDone) {
  VMExec *mainExec = AsyncPreemptTestAccess::MainExec(vm);
  // A live slice on the coordinator executor: the VM thread is spinning.
  if (!WaitFor([&]() { return mainExec->sliceStartUs_.load(std::memory_order_relaxed) != 0; }, 5000, vmDone)) {
    std::fprintf(stderr, "no live slice on the coordinator executor\n");
    return false;
  }
  if (mainExec->asyncPreempt_.load(std::memory_order_relaxed) != 0) {
    std::fprintf(stderr, "idle executor flag must start at zero\n");
    return false;
  }
  mainExec->asyncPreempt_.store(1, std::memory_order_relaxed);
  // The spinning thread hits the cadence check within microseconds; the
  // deadline is generous for loaded/instrumented hosts.
  if (!WaitFor([&]() { return mainExec->asyncPreempt_.load(std::memory_order_relaxed) == 0; }, 5000, vmDone)) {
    std::fprintf(stderr, "flagged executor never consumed the preempt flag at a cadence check\n");
    return false;
  }
  return true;
}

// Probe 2: the broadcast path flags registered executors; a set/read loop
// must observe at least one set (not-yet-consumed) flag. Every round gates
// on a LIVE SLICE first (sliceStartUs_ cleared at slice end): the broadcast
// walks the scheduler's executor registry, whose teardown begins in Run's
// epilogue - probing only while the VM thread is provably inside a slice
// keeps every access inside the run. The loop budget (60 rounds, 5ms apart)
// ends deep inside the multi-second spin, far from the epilogue window.
bool TestBroadcastFlagsExecs(VM &vm, const std::atomic<bool> &vmDone) {
  bool sawFlagged = false;
  VMExec *mainExec = AsyncPreemptTestAccess::MainExec(vm);
  for (int round = 0; round < 60 && !sawFlagged; ++round) {
    if (vmDone.load(std::memory_order_acquire)) {
      break;
    }
    if (mainExec->sliceStartUs_.load(std::memory_order_acquire) == 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      continue;
    }
    AsyncPreemptTestAccess::SignalAll(vm);
    if (mainExec->asyncPreempt_.load(std::memory_order_relaxed) != 0) {
      sawFlagged = true;
      break;
    }
    for (VMExec *e : AsyncPreemptTestAccess::RegisteredExecs(vm)) {
      if (e->asyncPreempt_.load(std::memory_order_relaxed) != 0) {
        sawFlagged = true;
        break;
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  if (!sawFlagged) {
    std::fprintf(stderr, "broadcast never observed a flagged (set, unconsumed) executor\n");
    return false;
  }
  return true;
}

int RunAllProbes() {
  // Single-worker mode keeps the spinning slice on the coordinator executor
  // (the test targets execCtx_ deterministically); workers are irrelevant to
  // the channel contract the probes pin.
  SetEnvVar("AL_CO_MAXPROCS", "1");

  auto *lexer = new lang::lexer::Lexer(kSpinSource);
  auto *parser = new lang::parser::Parser(lexer);
  parser->ParseCode();
  auto *compiler = new lang::compiler::Compiler(parser, true, false);
  compiler->Compile();
  VM *vm = new VM(compiler, true);

  // Run() must execute on the constructing thread (the VM records it as the
  // coordinator), so the probes run on an observer thread and stop touching
  // the VM scheduler the moment Run() returns (its epilogue tears sched_
  // down). Probe outcomes are published through atomics.
  std::atomic<bool> vmDone{false};
  std::atomic<bool> consumptionOk{false};
  std::atomic<bool> broadcastOk{false};
  std::thread observer([&]() {
    consumptionOk.store(TestFlagConsumption(*vm, vmDone), std::memory_order_relaxed);
    if (consumptionOk.load(std::memory_order_relaxed)) {
      broadcastOk.store(TestBroadcastFlagsExecs(*vm, vmDone), std::memory_order_relaxed);
    }
  });

  std::vector<lang::vm::Argument> args;
  args.emplace_back(lang::vm::Slot::Int(kSpinN));
  lang::vm::Result res = vm->Run(args);
  vmDone.store(true, std::memory_order_release);
  observer.join();

  // The spin sum lies outside the inline integer range, so the result slot
  // references a heap box owned by this VM's collector. Read the value and
  // release the slot before the VM is destroyed: a slot destroyed after its
  // VM is gone would decrement the reference count of freed memory.
  const long long spinResult = res.GetInt();
  res = lang::vm::Slot::Void();
  bool ok = consumptionOk.load(std::memory_order_relaxed) && broadcastOk.load(std::memory_order_relaxed);
  if (spinResult != kSpinSum) {
    std::fprintf(stderr, "spun program produced wrong result\n");
    ok = false;
  }
  delete vm;
  // The compiler/parser/lexer are owned by nobody after VM construction in
  // this probe harness (same ownership shape as the embed path).
  delete compiler;
  delete parser;
  delete lexer;
  if (!ok) {
    return 1;
  }
  std::printf("  PASS: async_preempt flag channel (consumption + broadcast)\n");
  return 0;
}

}  // namespace

int main() { return RunAllProbes(); }
