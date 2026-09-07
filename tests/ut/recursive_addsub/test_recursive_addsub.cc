// Unit tests for VM::TryRunRecursiveAddSub (vm.cc) - the native fast path for
// shape-matched 1-arg recursive add/sub functions. The fast path is entered
// from InstDoCall regardless of the callee's defining module, so it must be
// UB-free and wrap exactly like the interpreter (the vm.h AddWrap64/SubWrap64
// contract), and its shape match must reject non-terminating shapes.
//
// These internals are not observable from .al programs: the tests drive
// TryRunRecursiveAddSub directly with hand-built Code objects through the
// RecursiveAddSubTestAccess friend seam in vm.h (same pattern as
// tests/ut/jit_recorder).
//
// Coverage:
//   - valid fib shape (deltas 1,2): accepted, fib(30) == 832040 (engagement
//     proof for the exact 5-instruction shape the compiler emits)
//   - int64 overflow shapes (huge-magnitude base, so the sum overflows within
//     a handful of calls - a plain fib's value grows with its call count and
//     can never reach the int64 extremes in feasible time): results must wrap
//     exactly like the interpreter's unsigned add/sub
//   - delta == 0 and delta < 0 shapes: must be REJECTED (return false, fall
//     back to the interpreter). Pre-fix these shapes were accepted and the
//     native lambda recursed forever -> SIGSEGV; the interpreter fallback
//     "merely" loops, so rejection is strictly safer. These two cases are the
//     red-state tests: ordered LAST so the green cases above still run before
//     the process dies on a pre-fix binary.

#include "vm/vm.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace lang;
using lang::compiler::Code;
using lang::compiler::CodeFunction;
using lang::compiler::CodeModule;
using lang::compiler::Constant;
using lang::compiler::ConstType_int;
using lang::compiler::InstCall;
using lang::vm::RecursiveAddSubTestAccess;
using lang::vm::Slot;
using lang::vm::SlotInt;
using lang::vm::VM;

namespace lang {
namespace vm {
// The friend seam declared in vm.h. Defined here (and only here).
struct RecursiveAddSubTestAccess {
  static void PushCode(VM &vm, const Code &code) { vm.codes_.push_back(code); }
  static size_t CodeCount(VM &vm) { return vm.codes_.size(); }
  static bool TryAddSub(VM &vm, size_t codeIndex, const Slot &arg, Slot &result) {
    return vm.TryRunRecursiveAddSub(codeIndex, arg, result);
  }
};
}  // namespace vm
}  // namespace lang

namespace {

Code MakeModuleCode() {
  Code module;
  module.type = CodeModule;
  module.name = "main";
  return module;
}

// Build the exact 5-instruction shape TryRunRecursiveAddSub matches:
//   [0] CompareLocalConstJumpFalse  (local0 <= constants[0]) jump 2
//   [1] LoadLocalReturn 0
//   [2] CallDirectLocalConstSub     (self, local0 - constants[1])
//   [3] CallDirectLocalConstSub     (self, local0 - constants[2])
//   [4] BinaryAddReturn
// Packing follows the decoder inside TryRunRecursiveAddSub (which mirrors the
// real compiler's encoding). `selfIndex` must be the code index the function
// will occupy - the recursive CallDirectLocalConstSub offsets target it, just
// like the real compiler packs the callee's own index.
Code MakeRecursiveAddSub(const char *name, size_t selfIndex, int64_t baseValue, int64_t leftDelta,
                         int64_t rightDelta) {
  Code fn;
  fn.type = CodeFunction;
  fn.name = name;
  fn.symbols = {"n"};
  fn.argNames = {"n"};

  Constant base{};
  base.type = ConstType_int;
  base.value.int_ = baseValue;
  fn.constants.push_back(base);
  Constant left{};
  left.type = ConstType_int;
  left.value.int_ = leftDelta;
  fn.constants.push_back(left);
  Constant right{};
  right.type = ConstType_int;
  right.value.int_ = rightDelta;
  fn.constants.push_back(right);

  const uint64_t kSelfIdx = static_cast<uint64_t>(selfIndex);
  const uint64_t kCmp =
      (static_cast<uint64_t>(OpId_LessEqual) << 56) | (0ULL << 40) | (0ULL << 24) | 2ULL;
  const uint64_t kCall = (kSelfIdx << 32) | (0ULL << 16);
  fn.insts = {
      InstCall{.inst = lang::compiler::Inst_CompareLocalConstJumpFalse,
               .offset = static_cast<ssize_t>(kCmp),
               .lineno = 1,
               .colStart = 1,
               .colLen = 1},
      InstCall{.inst = lang::compiler::Inst_LoadLocalReturn, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1},
      InstCall{.inst = lang::compiler::Inst_CallDirectLocalConstSub,
               .offset = static_cast<ssize_t>(kCall | 1ULL),
               .lineno = 1,
               .colStart = 1,
               .colLen = 1},
      InstCall{.inst = lang::compiler::Inst_CallDirectLocalConstSub,
               .offset = static_cast<ssize_t>(kCall | 2ULL),
               .lineno = 1,
               .colStart = 1,
               .colLen = 1},
      InstCall{.inst = lang::compiler::Inst_BinaryAddReturn, .offset = 0, .lineno = 1, .colStart = 1, .colLen = 1},
  };
  return fn;
}

struct Fixture {
  std::vector<Code> codes;
  VM *vm{nullptr};

  Fixture() {
    codes.push_back(MakeModuleCode());
    vm = new VM(codes, "<recursive-addsub-ut>");
  }
  ~Fixture() { delete vm; }

  // Append a shape and run it through TryRunRecursiveAddSub with `arg`.
  // Returns the accepted flag; `result` receives the computed slot.
  bool Run(int64_t baseValue, int64_t leftDelta, int64_t rightDelta, int64_t arg, Slot &result) {
    const size_t idx = RecursiveAddSubTestAccess::CodeCount(*vm);
    RecursiveAddSubTestAccess::PushCode(*vm, MakeRecursiveAddSub("f", idx, baseValue, leftDelta, rightDelta));
    return RecursiveAddSubTestAccess::TryAddSub(*vm, idx, Slot::Int(arg), result);
  }
};

void ExpectInt(const Slot &slot, int64_t expected, const char *label) {
  assert(slot.Type() == SlotInt);
  const int64_t got = slot.GetInt();
  if (got != expected) {
    fprintf(stderr, "FAIL: %s: expected %lld, got %lld\n", label, static_cast<long long>(expected),
            static_cast<long long>(got));
  }
  assert(got == expected);
}

}  // namespace

int main() {
  // Case 1: valid fib shape (base 1, deltas 1,2) is accepted and computes
  // fib(30) == 832040. Engagement proof for the real compiler shape.
  {
    Fixture fx;
    Slot result;
    const bool accepted = fx.Run(1, 1, 2, 30, result);
    if (!accepted) {
      fprintf(stderr, "FAIL: valid fib shape rejected by TryRunRecursiveAddSub\n");
    }
    assert(accepted);
    ExpectInt(result, 832040, "fib(30) via fast path");
    printf("PASS: valid fib shape accepted, fib(30) == 832040\n");
  }

  // Case 2: positive-direction int64 overflow must wrap like the interpreter
  // (AddWrap64 contract). base = 9e18; arg = base+1 overflows immediately:
  //   f(base+1) = base + (base-1) = 17999999999999999999 -> wraps to -446744073709551617
  //   f(base+2) = f(base+1) + base                       -> 8553255926290448383
  {
    Fixture fx;
    Slot r1;
    Slot r2;
    const bool ok1 = fx.Run(9000000000000000000LL, 1, 2, 9000000000000000001LL, r1);
    const bool ok2 = fx.Run(9000000000000000000LL, 1, 2, 9000000000000000002LL, r2);
    assert(ok1);
    assert(ok2);
    ExpectInt(r1, -446744073709551617LL, "overflow-up base+1 wrap");
    ExpectInt(r2, 8553255926290448383LL, "overflow-up base+2 wrap");
    printf("PASS: positive-direction int64 overflow wraps per AddWrap64\n");
  }

  // Case 3: negative-direction int64 overflow (underflow) must wrap too.
  // base = -9e18:
  //   f(base+1) = base + (base-1) = -18000000000000000001 -> wraps to 446744073709551615
  //   f(base+2) = f(base+1) + base                        -> -8553255926290448385
  {
    Fixture fx;
    Slot r1;
    Slot r2;
    const bool ok1 = fx.Run(-9000000000000000000LL, 1, 2, -8999999999999999999LL, r1);
    const bool ok2 = fx.Run(-9000000000000000000LL, 1, 2, -8999999999999999998LL, r2);
    assert(ok1);
    assert(ok2);
    ExpectInt(r1, 446744073709551615LL, "overflow-down base+1 wrap");
    ExpectInt(r2, -8553255926290448385LL, "overflow-down base+2 wrap");
    printf("PASS: negative-direction int64 overflow wraps per AddWrap64\n");
  }

  // Case 4 (red-state): delta == 0 must be REJECTED. The recursion never
  // decreases its argument, so a native lambda recursion would spin forever
  // and exhaust the native stack (SIGSEGV). Pre-fix this case accepts the
  // shape and crashes before the assert below - that crash IS the red state.
  {
    Fixture fx;
    Slot result;
    const bool accepted = fx.Run(1, 0, 0, 100, result);
    if (accepted) {
      fprintf(stderr, "FAIL: delta==0 shape accepted; native recursion would not terminate\n");
    }
    assert(!accepted);
    printf("PASS: delta==0 shape rejected\n");
  }

  // Case 5 (red-state): delta < 0 must be REJECTED. With a negative delta the
  // recursion argument grows every level - same non-termination class.
  {
    Fixture fx;
    Slot result;
    const bool accepted = fx.Run(1, -1, 2, 2, result);
    if (accepted) {
      fprintf(stderr, "FAIL: delta<0 shape accepted; native recursion would not terminate\n");
    }
    assert(!accepted);
    printf("PASS: delta<0 shape rejected\n");
  }

  printf("ALL PASS: tests/ut/recursive_addsub\n");
  return 0;
}
