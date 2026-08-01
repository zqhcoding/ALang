#ifndef __JIT_RUNTIME_H__
#define __JIT_RUNTIME_H__

#include <cstdint>
#include <cstddef>

namespace lang {
namespace jit {

void JitSideExitHandler(size_t codeIndex, uint32_t pc, uint32_t exitId);

int64_t JitLoadSubscriptInt(int64_t entityPtr, int64_t index, int32_t *status);
double JitLoadSubscriptFloat(int64_t entityPtr, int64_t index, int32_t *status);

int64_t JitLoadAttrInt(int64_t objPtr, int64_t flatIdx, int32_t *status);
double JitLoadAttrFloat(int64_t objPtr, int64_t flatIdx, int32_t *status);

void JitStoreAttrInt(int64_t objPtr, int64_t flatIdx, int64_t value, int32_t *status);
void JitStoreAttrFloat(int64_t objPtr, int64_t flatIdx, double value, int32_t *status);

struct JitObjectOffsets {
  size_t arrayDataOff;
  size_t elementsDataOff;
  size_t elementsSizeOff;
  size_t slotDataOff;
  size_t flatAttrsDataOff;
  size_t flatAttrsSizeOff;
};

const JitObjectOffsets &GetJitObjectOffsets();

struct JitMethodResult {
  int64_t slotData;
};

int64_t JitCallMethodRuntime(int64_t vmPtr, int64_t objPtr, int64_t methodNameId, int64_t argCount,
                             int64_t argValuesPtr, int32_t *status);

int64_t JitLoadGlobal(int64_t symIdx, int32_t *status);

int64_t JitNewObject(int64_t classSlotData, int64_t argCount,
                     int64_t argValuesPtr, int32_t *status);

}  // namespace jit
}  // namespace lang

#endif  // __JIT_RUNTIME_H__
