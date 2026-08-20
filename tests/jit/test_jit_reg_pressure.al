#!al
# JIT register pressure: a hot loop with more simultaneously-live int locals
# than the GP register pool has slots.
#
# Linux x86-64 pool: 13 GP (RAX,RCX,RDX,RSI,RDI,R8,R9,R10,R11,RBP,R12,R14,R15)
# Windows x64 pool:  11 GP (RSI/RDI excluded, callee-saved under MSVC ABI)
# ARM64 pool:          8 GP (X21-X28)
#
# This loop holds 16 live accumulator locals. When the trace register
# allocator runs out of pool slots it must either spill or abort the trace and
# fall back to the interpreter. Either way the RESULT must be correct.
# A register-allocator bug (wrong spill / stale slot) would corrupt the sum.
#
# Interpreter (--jit=disable) is the reference. Default JIT must match.
# Each a_k accumulates i for i in [0, 1999] -> 1999*2000/2 = 1999000.
# Total across 16 accumulators = 16 * 1999000 = 31984000.

n = 2000 : int
a0 = 0 : int
a1 = 0 : int
a2 = 0 : int
a3 = 0 : int
a4 = 0 : int
a5 = 0 : int
a6 = 0 : int
a7 = 0 : int
a8 = 0 : int
a9 = 0 : int
a10 = 0 : int
a11 = 0 : int
a12 = 0 : int
a13 = 0 : int
a14 = 0 : int
a15 = 0 : int
i = 0 : int
while i < n {
    a0 = a0 + i
    a1 = a1 + i
    a2 = a2 + i
    a3 = a3 + i
    a4 = a4 + i
    a5 = a5 + i
    a6 = a6 + i
    a7 = a7 + i
    a8 = a8 + i
    a9 = a9 + i
    a10 = a10 + i
    a11 = a11 + i
    a12 = a12 + i
    a13 = a13 + i
    a14 = a14 + i
    a15 = a15 + i
    i = i + 1
}
total = a0 + a1 + a2 + a3 + a4 + a5 + a6 + a7 + a8 + a9 + a10 + a11 + a12 + a13 + a14 + a15
assert(total == 31984000)
<: total