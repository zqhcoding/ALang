#!al
# The for-in element shadows an existing same-name binding during the loop
# (a fresh binding on every iteration); the outer binding keeps its original
# value. This holds at function level and at module level alike: the element
# dies at loop exit, so the module-level shadowing case also keeps the
# pre-loop value.
function SumScaled(values, scale) {
    # 'scale' is a parameter shadowed by the element during the loop
    s = 0
    for scale : values {
        s += scale
    }
    assert(scale == 2, "the parameter keeps its pre-loop value, got " + str(scale))
    return s
}
assert(SumScaled([1, 2, 3], 2) == 6, "SumScaled")

function ShadowLocal() {
    existing = "before"
    for existing : [7, 8, 9] {
        assert(existing >= 7, "the element shadows the outer binding in the loop")
    }
    return existing
}
assert(ShadowLocal() == "before", "the function-level outer binding keeps its value")

# Module-level: same as function level, the element dies at loop exit and
# the pre-loop binding keeps its value
existing2 = "before"
for existing2 : [7, 8, 9] { }
assert(existing2 == "before", "module-level outer binding keeps its value after the loop")
<: "PASS: for-in element shadowing"
