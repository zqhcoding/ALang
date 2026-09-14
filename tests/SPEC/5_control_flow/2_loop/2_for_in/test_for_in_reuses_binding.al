#!al
# SPEC 5.2.2: the for-in element reuses an existing same-name binding (local
# or parameter) -- no per-iteration fresh scope; after the loop the name keeps
# the last-iterated value.
function SumScaled(values, scale) {
    # 'scale' is a parameter reused as the element binding
    s = 0
    for scale : values {
        s += scale
    }
    assert(scale == 3, "element reuses the parameter slot, last iterated value: " + str(scale))
    return s
}
assert(SumScaled([1, 2, 3], 2) == 6, "SumScaled")

existing = "before"
for existing : [7, 8, 9] { }
assert(existing == 9, "element reuses the existing local, got " + str(existing))
<: "PASS: 5.2.2 for-in element reuses existing binding"
