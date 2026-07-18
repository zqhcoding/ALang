#include "jit/jit_runtime.h"
#include "vm/vm.h"
#include <cstdio>
#include <cstdlib>

namespace lang {
namespace jit {

using namespace lang::vm;

const JitObjectOffsets &GetJitObjectOffsets() {
  static JitObjectOffsets offsets = [] {
    JitObjectOffsets o;
    Object dummyObj;
    Array dummyArr;
    Slot dummySlot;
    o.arrayDataOff = reinterpret_cast<const char *>(&dummyObj.arrayData) - reinterpret_cast<const char *>(&dummyObj);
    o.elementsDataOff = reinterpret_cast<const char *>(&dummyArr.elements) - reinterpret_cast<const char *>(&dummyArr);
    o.slotDataOff = 0;
    o.flatAttrsDataOff =
      reinterpret_cast<const char *>(&dummyObj.flatAttrs) - reinterpret_cast<const char *>(&dummyObj);
    return o;
  }();
  return offsets;
}

void JitSideExitHandler(size_t codeIndex, uint32_t pc, uint32_t exitId) {
  lang::vm::VM *vm = lang::vm::VM::GetCurrentVmForJit();
  if (vm == nullptr) {
    fprintf(stderr, "JIT side exit: VM pointer is null\n");
    abort();
  }

  vm->HandleJitSideExit(codeIndex, pc, exitId);
}

int64_t JitLoadSubscriptInt(int64_t entityPtr, int64_t index, int32_t *status) {
  using lang::vm::Array;
  using lang::vm::Object;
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
  return arr->elements[static_cast<size_t>(index)].GetInt();
}

double JitLoadSubscriptFloat(int64_t entityPtr, int64_t index, int32_t *status) {
  using lang::vm::Array;
  using lang::vm::Object;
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
  return arr->elements[static_cast<size_t>(index)].GetFloat();
}

int64_t JitLoadAttrInt(int64_t objPtr, int64_t flatIdx, int32_t *status) {
  using lang::vm::Object;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return 0;
  }
  *status = 0;
  return obj->flatAttrs[static_cast<size_t>(flatIdx)].GetInt();
}

double JitLoadAttrFloat(int64_t objPtr, int64_t flatIdx, int32_t *status) {
  using lang::vm::Object;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return 0.0;
  }
  *status = 0;
  return obj->flatAttrs[static_cast<size_t>(flatIdx)].GetFloat();
}

void JitStoreAttrInt(int64_t objPtr, int64_t flatIdx, int64_t value, int32_t *status) {
  using lang::vm::Slot;
  using lang::vm::Object;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return;
  }
  *status = 0;
  obj->flatAttrs[static_cast<size_t>(flatIdx)] = Slot::Int(value);
}

void JitStoreAttrFloat(int64_t objPtr, int64_t flatIdx, double value, int32_t *status) {
  using lang::vm::Slot;
  using lang::vm::Object;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return;
  }
  *status = 0;
  obj->flatAttrs[static_cast<size_t>(flatIdx)] = Slot::Float(value);
}

}  // namespace jit
}  // namespace lang
