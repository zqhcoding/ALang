#include "jit/trace_compiler_arch.h"

#if defined(JIT_ARCH_X86_64)
#include "jit/trace_compiler.h"
#elif defined(JIT_ARCH_ARM64)
#include "jit/trace_compiler_arm64.h"
#endif

namespace lang {
namespace jit {

uint8_t *CompileTrace(Trace &trace, bool jitDump) {
#if defined(JIT_ARCH_X86_64)
  TraceCompiler compiler(trace, jitDump);
  return compiler.Compile();
#elif defined(JIT_ARCH_ARM64)
  TraceCompilerArm64 compiler(trace, jitDump);
  return compiler.Compile();
#else
  (void)trace;
  (void)jitDump;
  return nullptr;
#endif
}

}  // namespace jit
}  // namespace lang