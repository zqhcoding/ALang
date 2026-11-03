#!al
# Guard: extern-declared names as multi-assign targets write the outer
# binding (SPEC 6.7), same as single-target extern stores.
#
# The multi-assign Name path used to create a fresh local for an
# extern-declared target with no local slot, silently dropping the write:
# the enclosing variable stayed untouched and reads inside the function saw
# the new local only.
a = 0
function WriteGlobal() {
    extern a
    a, b = [1, 2]
    return a
}
assert(WriteGlobal() == 1, "extern multi-assign returns the written value")
assert(a == 1, "module global a updated by extern multi-assign, got " + str(a))

pa = 1
pb = 2
function Outer() {
    function Inner() {
        extern pa, pb
        pa, pb = [10, 20]
        return [pa, pb]
    }
    return Inner()
}
r = Outer()
assert(r[0] == 10 && r[1] == 20, "nested extern multi-assign sees the new values")
assert(pa == 10 && pb == 20, "parent locals updated through the upvalue route")

q = 0
function WriteCreated() {
    extern q
    q, r2 = [7, 8]
    return q
}
assert(WriteCreated() == 7, "extern-created global returns the written value")
assert(q == 7, "extern-created global holds the value")

# Non-extern multi-assign keeps creating locals (no outer write).
c = 0
function ShadowOnly() {
    c, d = [5, 6]
    return c
}
assert(ShadowOnly() == 5, "non-extern multi-assign writes the local")
assert(c == 0, "non-extern multi-assign leaves the outer binding alone")

<: "test_extern_multiassign_store: PASS"
