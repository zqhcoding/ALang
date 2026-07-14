#include "jit/jit_runtime.h"
#include "vm/vm.h"
#include <cstdio>
#include <cstdlib>

namespace lang {
namespace jit {

void JitSideExitHandler(size_t codeIndex, uint32_t pc, uint32_t exitId) {
  lang::vm::VM *vm = lang::vm::VM::GetCurrentVmForJit();
  if (vm == nullptr) {
    fprintf(stderr, "JIT side exit: VM pointer is null\n");
    abort();
  }

  vm->HandleJitSideExit(codeIndex, pc, exitId);
}

}  // namespace jit
}  // namespace lang
