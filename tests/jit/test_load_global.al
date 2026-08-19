#!al
# JIT: Inst_LoadGlobal in a hot loop. LoadGlobal is in the traceable
# whitelist. Verifies the JIT reads the module-level global correctly
# each iteration (no stale cache when the global is stable).

gMul = 3
gOff = 7
n = 2000 : int
sum = 0 : int
i = 0 : int
while i < n {
    sum = sum + i * gMul + gOff
    i = i + 1
}
# sum = gMul * (n*(n-1)/2) + gOff * n = 3*1999000 + 7*2000
assert(sum == 3 * 1999000 + 7 * 2000)
assert(sum == 5997000 + 14000)
<: sum