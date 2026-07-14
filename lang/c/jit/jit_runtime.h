#ifndef __JIT_RUNTIME_H__
#define __JIT_RUNTIME_H__

#include <cstdint>
#include <cstddef>

namespace lang {
namespace jit {

void JitSideExitHandler(size_t codeIndex, uint32_t pc, uint32_t exitId);

}  // namespace jit
}  // namespace lang

#endif  // __JIT_RUNTIME_H__
