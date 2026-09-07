# Test: fused in-place arithmetic on module globals must stay visible to
# function-frame LoadGlobal readers.
#
# Bug: the peephole/JIT layers mutate module-frame locals (which ARE module
# globals) directly in the vars array without syncing the module namespace
# attrs that function frames read through. Two shapes were broken:
#   1. Fused interpreter ops (IncLocal/IncLocalInt/ArithAddLocal/...) skipped
#      SyncModuleAttr -> a reader function saw the pre-loop value.
#   2. JIT-compiled traces wrote the vars array only -> same staleness for
#      plain StoreLocal loops once the loop went hot.
#
# Expected: every reader below sees the final module-global value.

# Shape 1: string += const in a range loop (fused IncLocal on a module global)
acc1 = ""
for i : range(50) {
    acc1 += "ab"
}

# Shape 2: int counter via while loop (fused IncLocalInt) + int accumulator
acc2 = 0
i2 = 0
while i2 < 100 {
    acc2 += 7
    i2 = i2 + 1
}

# Shape 3: local+local fused add (ArithAddLocal) on module globals
x3 = 10
y3 = 32
x3 = x3 + y3

# Shape 4: float and div/mul const variants
f4 = 1.5
f4 = f4 * 2.0
d5 = 100
d5 = d5 - 58
q6 = 9.0
q6 = q6 / 4.0

# Shape 5: non-fusable store in a hot loop (call result) — exercises the
# JIT-trace gate for module frames: compiled traces write the vars array
# only, so the loop must stay interpreted for attr sync to happen.
prefix = "p"
acc7 = ""
for i : range(20000) {
    acc7 = acc7 + prefix
}

function ReadAll() {
    return [acc1.len, acc2, x3, f4, d5, q6, acc7.len]
}

r = ReadAll()
assert(r[0] == 100, "shape1 string loop visible to function, got " + str(r[0]))
assert(r[1] == 700, "shape2 int while loop visible to function, got " + str(r[1]))
assert(r[2] == 42, "shape3 fused add visible to function, got " + str(r[2]))
assert(r[3] == 3.0, "shape4 float mul visible to function, got " + str(r[3]))
assert(r[4] == 42, "shape5 int sub visible to function, got " + str(r[4]))
assert(r[5] == 2.25, "shape6 float div visible to function, got " + str(r[5]))
assert(r[6] == 20000, "shape7 hot non-fusable loop visible to function, got " + str(r[6]))

# Cross-check: module-level direct read agrees with the function read
assert(acc7.len == 20000, "module-level read agrees")

<: "module_global_fused_ops_sync: passed"
