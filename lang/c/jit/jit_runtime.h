#ifndef __JIT_RUNTIME_H__
#define __JIT_RUNTIME_H__

#include <cstdint>
#include <cstddef>

namespace lang {
namespace jit {

// codeIndex/pc/exitId describe the exit; tracePc is the trace's loopStartPc
// so the handler can evict the trace under its real cache key (the trace is
// cached under its loop-start pc, not under the exit's resume pc).
void JitSideExitHandler(size_t codeIndex, uint32_t pc, uint32_t exitId, uint32_t tracePc);

// Commit a local store whose value does not fit the inline Int47 encoding.
// Called from the store-overflow side-exit stub BEFORE the interpreter is
// resumed: the JIT's fast pack (zero-extend + tag OR) would truncate, so the
// stub first commits the boxed representation via Slot::Int. The exit's
// resume pc is the instruction after the store, so this commit is the only
// chance to keep the update (the interpreter will not re-execute the store).
// varsBase is the JIT frame's vars.data() pointer (live in the body base
// register); localIndex follows the same unchecked contract as the fast-path
// store itself.
void JitCommitBoxedLocalAt(int64_t varsBase, int64_t localIndex, int64_t value);

int64_t JitLoadSubscriptInt(int64_t entityPtr, int64_t index, int32_t *status);
double JitLoadSubscriptFloat(int64_t entityPtr, int64_t index, int64_t *status);

int64_t JitLoadAttrInt(int64_t objPtr, int64_t flatIdx, int32_t *status);
double JitLoadAttrFloat(int64_t objPtr, int64_t flatIdx, int64_t *status);

void JitStoreAttrInt(int64_t objPtr, int64_t flatIdx, int64_t value, int32_t *status);
void JitStoreAttrFloat(int64_t objPtr, int64_t flatIdx, double value, int32_t *status);

struct JitObjectOffsets {
  size_t listDataOff;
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

int64_t JitCallMethodRuntime(int64_t objPtr, int64_t methodNameId, int64_t argCount, int64_t argValuesPtr,
                             int32_t *status);

int64_t JitLoadGlobal(int64_t symIdx, int32_t *status);

int64_t JitNewObject(int64_t classSlotData, int64_t argCount, int64_t argValuesPtr, int32_t *status);

}  // namespace jit
}  // namespace lang

#endif  // __JIT_RUNTIME_H__
