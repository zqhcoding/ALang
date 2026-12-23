// Unit tests for the embedder-facing verification runtime controls: the
// virtual clock (SetVirtualClock / AdvanceTime), the host-driven random seed
// (SetRandomSeed) and the deterministic-runtime flag. The al verify control
// channel drives the same surface from the CLI; these tests exercise the C++
// host API directly, which is the primary interface for verification hosts.
//
// Contract: with a virtual clock installed, language time reads report the
// injected readings, unadvanced time does not elapse on its own (a sleep
// parks until the host advances past its deadline and never real-sleeps),
// AdvanceTime shifts both clocks by the advanced amount, and a seeded VM
// produces a reproducible math.random sequence. A VM without those controls
// keeps the default wall-clock and unseeded behavior.
//
// Each scenario runs in a forked child (the embed contract is one VM per
// process, the shape the gc_cycle_embed guard established), so a VM's
// teardown can never poison a later scenario. POSIX only: the Windows UT
// round skips this suite.

#include "compiler/compiler.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include "vm/vm.h"

#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
static void SetEnvDefault(const char *k, const char *v) { _putenv_s(k, v); }
#else
static void SetEnvDefault(const char *k, const char *v) { setenv(k, v, 0); }
#endif

namespace {

const int64_t kWallEpochNs = 1734912000LL * 1000000000LL + 500000000LL;
const int64_t kMonoBaseNs = 987654321000000LL;

std::unique_ptr<lang::vm::VM> CompileProgram(const char *source) {
  lang::lexer::Lexer lexer(source);
  lang::parser::Parser parser(&lexer);
  parser.ParseCode();
  lang::compiler::Compiler compiler(&parser, true, false);
  compiler.Compile();
  return std::unique_ptr<lang::vm::VM>(new lang::vm::VM(&compiler, true));
}

std::unique_ptr<lang::vm::VM> ClockVm(const char *source) {
  auto vm = CompileProgram(source);
  vm->SetDeterministicRuntime(true);
  vm->SetVirtualClock(kWallEpochNs, kMonoBaseNs);
  return vm;
}

void TestVirtualWallReading() {
  auto vm = ClockVm("import time\n\nfunction probe() { return time.timeNs() }");
  const lang::vm::Slot res = vm->Run({});
  assert(res.Type() == lang::vm::SlotInt);
  assert(res.GetInt() == kWallEpochNs);
  std::printf("  PASS: wall read reports the injected epoch\n");
}

void TestVirtualMonoReading() {
  auto vm = ClockVm("import time\n\nfunction probe() { return time.monotonicNs() }");
  const lang::vm::Slot res = vm->Run({});
  assert(res.Type() == lang::vm::SlotInt);
  assert(res.GetInt() == kMonoBaseNs);
  std::printf("  PASS: monotonic read reports the injected base\n");
}

void TestAdvanceShiftsReadings() {
  auto vm = ClockVm("import time\n\nfunction probe() { return time.timeNs() }");
  vm->AdvanceTime(1500);
  const lang::vm::Slot res = vm->Run({});
  assert(res.GetInt() == kWallEpochNs + 1500LL * 1000000LL);
  std::printf("  PASS: AdvanceTime shifts the wall reading\n");
}

void TestVirtualSleepNeedsHostAdvance() {
  std::atomic<bool> done{false};
  std::atomic<lang::vm::VM *> sharedVm{nullptr};
  lang::vm::Slot result;
  const auto start = std::chrono::steady_clock::now();
  // Construct AND run on the same thread: VM::Run must be called from the
  // thread that constructed the VM (the wait-drive guard captures the
  // per-thread native-stack floor at construction and at exec binding).
  // The host thread only drives the clock.
  std::thread worker([&] {
    auto vm = ClockVm("import time\n\nfunction probe() { time.sleep(5) return 7 }");
    sharedVm.store(vm.get(), std::memory_order_release);
    result = vm->Run({});
    done = true;
  });
  while (sharedVm.load(std::memory_order_acquire) == nullptr) {
    std::this_thread::yield();
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  assert(!done.load());
  sharedVm.load(std::memory_order_acquire)->AdvanceTime(5000);
  worker.join();
  const auto elapsedMs =
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
  assert(done.load());
  assert(result.Type() == lang::vm::SlotInt);
  assert(result.GetInt() == 7);
  assert(elapsedMs < 2000);
  std::printf("  PASS: virtual sleep parks until the host advances (real %lldms)\n", static_cast<long long>(elapsedMs));
}

void TestSeededRandomReproducible() {
  const char *source =
    "import math\n\nfunction probe() { v = 0 for i : range(8) { v = (v * 31 + int(math.random() * 1000)) % "
    "1000000007 } return v }";
  auto a = ClockVm(source);
  a->SetRandomSeed(42);
  const lang::vm::Slot ra = a->Run({});
  auto b = ClockVm(source);
  b->SetRandomSeed(42);
  const lang::vm::Slot rb = b->Run({});
  auto c = ClockVm(source);
  c->SetRandomSeed(43);
  const lang::vm::Slot rc = c->Run({});
  assert(ra.Type() == lang::vm::SlotInt);
  assert(ra.GetInt() == rb.GetInt());
  assert(ra.GetInt() != rc.GetInt());
  std::printf("  PASS: the host seed drives a reproducible random sequence\n");
}

void TestDefaultRunUnaffected() {
  // No verification controls installed: the wall clock tracks the real time
  // and the unseeded random draw still works.
  auto vm = CompileProgram("import time\n\nfunction probe() { return time.timeNs() }");
  const lang::vm::Slot res = vm->Run({});
  const int64_t realNowNs = static_cast<int64_t>(
    std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
  const int64_t delta = res.GetInt() - realNowNs;
  assert(delta > -60000000000LL && delta < 60000000000LL);
  auto rvm = CompileProgram("import math\n\nfunction probe() { return int(math.random() * 1000) }");
  const lang::vm::Slot rres = rvm->Run({});
  assert(rres.GetInt() >= 0 && rres.GetInt() < 1000);
  std::printf("  PASS: a VM without the controls keeps the default behavior\n");
}

using Scenario = void (*)();

const Scenario kScenarios[] = {
  TestVirtualWallReading,           TestVirtualMonoReading,       TestAdvanceShiftsReadings,
  TestVirtualSleepNeedsHostAdvance, TestSeededRandomReproducible, TestDefaultRunUnaffected,
};

}  // namespace

int main() {
  // The probes import the time and math native modules; a suite run places
  // this binary outside the bin/../lib layout, so point the module loader at
  // the repo's deployed stdlib (the suite always runs from the repo root).
  SetEnvDefault("AL_MODULE_PATH", "output/lib");
#if defined(_WIN32)
  std::printf("SKIP verification_clock UT (fork-based scenarios are POSIX-only)\n");
  return 0;
#else
  int failed = 0;
  for (Scenario scenario : kScenarios) {
    std::fflush(stdout);
    const pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
      scenario();
      std::fflush(stdout);
      std::_Exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    if (status != 0) {
      ++failed;
    }
  }
  if (failed != 0) {
    std::printf("verification_clock UT: %d scenario(s) FAILED\n", failed);
    return 1;
  }
  std::printf("verification_clock UT: all scenarios passed\n");
  return 0;
#endif
}
