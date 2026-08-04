#ifndef __JIT_TRACE_COMPILER_ARCH_H__
#define __JIT_TRACE_COMPILER_ARCH_H__

#include "jit/arch.h"
#include <cstdint>

namespace lang {
namespace jit {

struct Trace;

// Compiles a trace into native code for the current architecture.
// Returns the entry point, or nullptr if compilation failed.
uint8_t *CompileTrace(Trace &trace, bool jitDump);

}  // namespace jit
}  // namespace lang

#endif  // __JIT_TRACE_COMPILER_ARCH_H__
