#!al
# JIT float math: pure float accumulation in a hot loop. Exercises XMM
# register usage and the float ADD/MUL code paths across side-exit helper
# calls (XMM not saved across helpers on Linux x86-64 - see
# reviews/stage2_jit/cross_platform_todo_linux.md risk #3).
#
# Must produce identical results under JIT (default) and interpreter
# (--jit=disable). Loop-local float var g is also read after the loop.

n = 2000 : int
sum = 0.0
g = 0.0
i = 0 : int
while i < n {
    g = g + 1.5
    sum = sum + g * 0.5
    i = i + 1
}
# sum = sum_{k=1..2000} (1.5k * 0.5) = 0.75 * 2000*2001/2 = 1500750.0
assert(sum == 1500750.0)
assert(g == 3000.0)
<: sum
<: g