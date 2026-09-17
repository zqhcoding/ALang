#!al
# SPEC 6.7: same rule for a parent-function local read through the closure
# (upvalue): the read-then-bare-assign shape is rejected at compile time.
function Make() {
    c = 0
    function Inc() {
        v = c
        c = v + 1
        return c
    }
    return Inc
}
Make()()
