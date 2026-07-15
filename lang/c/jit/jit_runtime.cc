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

int64_t JitLoadSubscriptInt(int64_t entityPtr, int64_t index, int32_t *status) {
  using lang::vm::Object;
  using lang::vm::Array;
  Object *obj = reinterpret_cast<Object *>(entityPtr);
  if (obj->arrayData == nullptr) {
    *status = 1;
    return 0;
  }
  Array *arr = obj->arrayData;
  if (index < 0 || static_cast<size_t>(index) >= arr->elements.size()) {
    *status = 2;
    return 0;
  }
  *status = 0;
  return arr->elements[static_cast<size_t>(index)].value.int_;
}

double JitLoadSubscriptFloat(int64_t entityPtr, int64_t index, int32_t *status) {
  using lang::vm::Object;
  using lang::vm::Array;
  Object *obj = reinterpret_cast<Object *>(entityPtr);
  if (obj->arrayData == nullptr) {
    *status = 1;
    return 0.0;
  }
  Array *arr = obj->arrayData;
  if (index < 0 || static_cast<size_t>(index) >= arr->elements.size()) {
    *status = 2;
    return 0.0;
  }
  *status = 0;
  return arr->elements[static_cast<size_t>(index)].value.float_;
}

}  // namespace jit
}  // namespace lang
