#!al
# min/max edge behavior pinned: empty sequence is a ValueError, single
# argument passes through, mixed int/float promotes to float, NaN stays
# sticky (first-NaN wins), and the result type follows the operands.
ok = false
try {
    min([])
} catch e {
    ok = type(e).name == "ValueError"
}
assert(ok, "min([]) must raise ValueError")
ok = false
try {
    max([])
} catch e {
    ok = type(e).name == "ValueError"
}
assert(ok, "max([]) must raise ValueError")

assert(min(5) == 5)
assert(max(5) == 5)
assert(min(3, 1, 2) == 1)
assert(max(3, 1, 2) == 3)
assert(min([3, 1, 2]) == 1)
assert(max([3, 1, 2]) == 3)
# mixed int/float -> float result
r = min(2, 1.5)
assert(type(r).name == "float")
assert(r == 1.5)
# NaN is sticky (comparison against NaN is always false)
nan = float("nan")
nanMin = min(nan, 1.0)
assert(nanMin != nanMin, "NaN propagates through min")
# exact int comparison stays exact at the 2^53 boundary
assert(min([9007199254740993, 9007199254740992]) == 9007199254740992)
assert(max([9007199254740992, 9007199254740993]) == 9007199254740993)
<: "minmax edges ok"
