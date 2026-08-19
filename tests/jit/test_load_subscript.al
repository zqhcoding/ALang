#!al
# JIT: Inst_LoadSubscript in a hot loop. LoadSubscript is in the traceable
# whitelist. Verifies index calc, bounds, and that the JIT path reads the
# correct element each iteration (no stale index register).

data = []
i = 0
while i < 64 {
    data.append(i * i)
    i = i + 1
}
n = 4000 : int
sum = 0 : int
expected = 0 : int
j = 0 : int
while j < n {
    # data[j%64] should equal (j%64)*(j%64) since data[k]=k*k
    sum = sum + data[j % 64]
    expected = expected + (j % 64) * (j % 64)
    j = j + 1
}
assert(sum == expected)
<: sum