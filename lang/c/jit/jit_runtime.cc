#include "jit/jit_runtime.h"
#include "vm/vm.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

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
  using lang::vm::Object;
  using lang::vm::Slot;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return;
  }
  *status = 0;
  obj->flatAttrs[static_cast<size_t>(flatIdx)] = Slot::Int(value);
}

void JitStoreAttrFloat(int64_t objPtr, int64_t flatIdx, double value, int32_t *status) {
  using lang::vm::Object;
  using lang::vm::Slot;
  Object *obj = reinterpret_cast<Object *>(objPtr);
  if (obj == nullptr || flatIdx < 0 || static_cast<size_t>(flatIdx) >= obj->flatAttrs.size()) {
    *status = 1;
    return;
  }
  *status = 0;
  obj->flatAttrs[static_cast<size_t>(flatIdx)] = Slot::Float(value);
}

// JitCallMethodRuntime: called from JIT-compiled code to execute a method call.
// Performs the method lookup and full dispatch via CallFunctionAndReturn.
// Returns the raw Slot data_ (NaN-boxed value).
// status: 0 = success, non-zero = failure (triggers side exit).
int64_t JitCallMethodRuntime(int64_t vmPtr, int64_t objPtr, int64_t methodNameId, int64_t argCount,
                             int64_t argValuesPtr, int32_t *status) {
  VM *vm = reinterpret_cast<VM *>(vmPtr);
  Object *obj = reinterpret_cast<Object *>(objPtr);

  if (obj == nullptr || obj->classCodeIndex == 0) {
    *status = 1;
    return 0;
  }
  if (obj->classCodeIndex >= vm->codes().size()) {
    *status = 1;
    return 0;
  }

  // Look up method in class method table
  uint32_t internId = static_cast<uint32_t>(methodNameId);
  auto *methodCodeIdx = vm->codes()[obj->classCodeIndex].methodTableFlat.Find(internId);
  if (methodCodeIdx == nullptr) {
    *status = 1;
    return 0;
  }

  // Get module object from class definition
  Object *moduleObject = nullptr;
  if (obj->classCodeIndex < vm->codes().size() && vm->codes()[obj->classCodeIndex].definingModulePtr_ != 0) {
    moduleObject = reinterpret_cast<Object *>(vm->codes()[obj->classCodeIndex].definingModulePtr_);
  }

  // Build call args: [self, args...]
  std::vector<Slot> callArgs;
  callArgs.reserve(static_cast<size_t>(argCount) + 1);
  callArgs.emplace_back(Slot::MakeObject(obj));
  // argValuesPtr points to an array of raw Slot data_ values on the native stack
  if (argCount > 0 && argValuesPtr != 0) {
    uint64_t *rawArgs = reinterpret_cast<uint64_t *>(argValuesPtr);
    for (int64_t i = 0; i < argCount; i++) {
      Slot arg;
      arg.data_ = rawArgs[i];
      callArgs.emplace_back(std::move(arg));
    }
  }

  // Execute the method via CallFunctionAndReturn (handles frame push/pop internally)
  Slot result;
  try {
    result = vm->CallFunctionAndReturn(*methodCodeIdx, moduleObject, nullptr, callArgs);
  } catch (...) {
    *status = 1;
    return 0;
  }

  *status = 0;
  return static_cast<int64_t>(result.data_);
}

}  // namespace jit
}  // namespace lang
