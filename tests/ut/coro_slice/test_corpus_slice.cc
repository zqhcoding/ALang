// Unit tests for the hybrid coroutine time-slice deadline machinery (vm.h /
// vm.cc): VM::JitTickShouldYield and the E().sliceDeadlineHit_ / E().coroDeadlineBlown_
// split. The deadline state is not directly observable from .al programs (the
// 2ms budget fires only under wall-clock pressure), so the tests drive the
// state through the CoroSliceTestAccess friend seam in vm.h (same pattern as
// tests/ut/recursive_addsub).
//
// The invariant under test: E().coroYieldRequested_ is the "native call yielded,
// resume re-dispatches this instruction" protocol flag that instruction
// handlers inspect mid-flight (InstCallMethodImm erases an inserted stack slot
// when it sees it), while E().sliceDeadlineHit_ is consumed only by the slice loop
// conditions. JitTickShouldYield (the JIT back-edge tick) runs INSIDE a
// handler (trace execution) and therefore must use E().coroYieldRequested_.

#include "vm/vm.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <vector>

using lang::compiler::Code;
using lang::vm::Slot;
using lang::vm::VM;

namespace lang {
namespace vm {
// Friend seam declared in vm.h. Defined here (and only here).
struct CoroSliceTestAccess {
  static std::chrono::steady_clock::time_point Deadline(VM &vm) { return vm.E().sliceDeadline_; }
  static void SetDeadline(VM &vm, std::chrono::steady_clock::time_point t) { vm.E().sliceDeadline_ = t; }
  static void SetBlown(VM &vm, bool v) { vm.E().coroDeadlineBlown_ = v; }
  static void SetHit(VM &vm, bool v) { vm.E().sliceDeadlineHit_ = v; }
  static bool Hit(VM &vm) { return vm.E().sliceDeadlineHit_; }
  static bool YieldRequested(VM &vm) { return vm.E().coroYieldRequested_; }
};
}  // namespace vm
}  // namespace lang

using lang::vm::CoroSliceTestAccess;

static Code MakeModuleCode() {
  lang::compiler::Code module;
  module.type = lang::compiler::CodeModule;
  module.name = "main";
  return module;
}

static void TestNotArmedNeverFires() {
  VM vm(std::vector<Code>{MakeModuleCode()}, "<coro-slice-ut>");
  // Default state: no deadline armed, nothing blown -> the tick must not fire.
  assert(CoroSliceTestAccess::Deadline(vm) == std::chrono::steady_clock::time_point{});
  assert(vm.JitTickShouldYield() == false);
  assert(CoroSliceTestAccess::YieldRequested(vm) == false);
  std::printf("  PASS: not armed -> no tick\n");
}

static void TestFutureDeadlineDoesNotFire() {
  VM vm(std::vector<Code>{MakeModuleCode()}, "<coro-slice-ut>");
  CoroSliceTestAccess::SetDeadline(vm, std::chrono::steady_clock::now() + std::chrono::hours(1));
  assert(vm.JitTickShouldYield() == false);
  assert(CoroSliceTestAccess::YieldRequested(vm) == false);
  std::printf("  PASS: future deadline -> no tick\n");
}

static void TestExpiredDeadlineFiresAndSetsYieldFlag() {
  VM vm(std::vector<Code>{MakeModuleCode()}, "<coro-slice-ut>");
  // The JIT tick runs inside trace execution (a handler): on fire it must set
  // E().coroYieldRequested_ (the mid-handler protocol), unlike the interpreter's
  // pre-dispatch check which uses E().sliceDeadlineHit_.
  CoroSliceTestAccess::SetDeadline(vm, std::chrono::steady_clock::now() - std::chrono::hours(1));
  assert(vm.JitTickShouldYield() == true);
  assert(CoroSliceTestAccess::YieldRequested(vm) == true);
  std::printf("  PASS: expired deadline -> tick fires, E().coroYieldRequested_ set\n");
}

static void TestBlownFlagFires() {
  VM vm(std::vector<Code>{MakeModuleCode()}, "<coro-slice-ut>");
  // No deadline armed, but a nested native callback blew it -> tick fires.
  CoroSliceTestAccess::SetBlown(vm, true);
  assert(vm.JitTickShouldYield() == true);
  assert(CoroSliceTestAccess::YieldRequested(vm) == true);
  std::printf("  PASS: blown flag -> tick fires\n");
}

static void TestHitFlagIndependentOfYieldFlag() {
  VM vm(std::vector<Code>{MakeModuleCode()}, "<coro-slice-ut>");
  // E().sliceDeadlineHit_ must be observable and clearable without touching
  // E().coroYieldRequested_ - the interpreter's pre-dispatch check sets ONLY the
  // hit flag so a normally-completing native call in the same instruction
  // window never sees the yield protocol flag.
  CoroSliceTestAccess::SetHit(vm, true);
  assert(CoroSliceTestAccess::Hit(vm) == true);
  assert(CoroSliceTestAccess::YieldRequested(vm) == false);
  CoroSliceTestAccess::SetHit(vm, false);
  assert(CoroSliceTestAccess::Hit(vm) == false);
  assert(CoroSliceTestAccess::YieldRequested(vm) == false);
  std::printf("  PASS: E().sliceDeadlineHit_ independent of E().coroYieldRequested_\n");
}

int main() {
  std::printf("coro_slice UT:\n");
  TestNotArmedNeverFires();
  TestFutureDeadlineDoesNotFire();
  TestExpiredDeadlineFiresAndSetsYieldFlag();
  TestBlownFlagFires();
  TestHitFlagIndependentOfYieldFlag();
  std::printf("  all passed\n");
  return 0;
}
