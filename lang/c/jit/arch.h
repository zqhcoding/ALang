#ifndef __JIT_ARCH_H__
#define __JIT_ARCH_H__

#if defined(__aarch64__) || defined(_M_ARM64)
#define JIT_ARCH_ARM64 1
#elif defined(__x86_64__) || defined(_M_X64)
#define JIT_ARCH_X86_64 1
#else
#define JIT_ARCH_NONE 1
#endif

#endif  // __JIT_ARCH_H__
