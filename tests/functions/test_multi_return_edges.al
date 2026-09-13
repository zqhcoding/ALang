#!al
# Positive pins: multi-return packing/unpacking edges (SPEC 5.4.7, 3.2.1).
# - return a, b is sugar for [a, b]
# - unpack with fewer targets than elements is legal (extras dropped)
# - unpack with more targets than elements raises a catchable IndexError
# - unpacking a scalar raises a catchable TypeError
# - swap idiom via list literal

function Pair() {
    return 10, 20
}
p = Pair()
assert(type(p).name == "list", "multi-return packs into a list")
assert(p.len == 2, "packed list has 2 elements")
assert(p[0] == 10 && p[1] == 20, "packed values in order")

x, y = Pair()
assert(x == 10 && y == 20, "two-target unpack")

# fewer targets than elements: legal, extras dropped
a1, a2 = [1, 2, 3]
assert(a1 == 1 && a2 == 2, "fewer targets than elements drops extras")

# more targets than elements: catchable IndexError
caught = false
try {
    b1, b2, b3 = [1, 2]
    print("unreachable")
} catch e {
    caught = true
    assert(type(e).name == "IndexError", "over-unpack must be IndexError, got " + type(e).name)
}
assert(caught, "over-unpack must raise")

# scalar RHS: catchable TypeError
caught2 = false
try {
    c1, c2 = 42
    print("unreachable")
} catch e2 {
    caught2 = true
    assert(type(e2).name == "TypeError", "scalar unpack must be TypeError, got " + type(e2).name)
}
assert(caught2, "scalar unpack must raise")

# swap idiom
sw1 = 1
sw2 = 2
sw1, sw2 = [sw2, sw1]
assert(sw1 == 2 && sw2 == 1, "swap idiom via list literal")

# call RHS is evaluated exactly once
evalCount = 0
function CountingPair() {
    extern evalCount
    evalCount += 1
    return 7, 8
}
m1, m2 = CountingPair()
assert(m1 == 7 && m2 == 8, "call unpack values")
assert(evalCount == 1, "RHS call evaluated exactly once, got " + str(evalCount))

<: "PASS: multi-return edges"
