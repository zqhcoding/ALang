#!al
# The for-in element shadows an existing same-name binding during the loop
# (per-round fresh bindings); the outer binding keeps its original value.
# At module level the element binding is a module global: it persists after
# the loop (the module-level binding rule), so the module-level
# shadowing case keeps the last iterated value.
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

# Module-level: the element binding persists after the loop (module global)
existing2 = "before"
for existing2 : [7, 8, 9] { }
assert(existing2 == 9, "module-level element keeps the last iterated value")
<: "PASS: for-in element shadowing"
