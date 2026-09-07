#!al
# Function-frame version of test_float_attr_box_guard's E2E. The original
# loops live at module level and stopped being traced when module frames were
# excluded from the JIT (b0f21b8 — module-frame locals are module globals and
# compiled traces bypass the attr sync), so that file's "fully traced"
# coverage silently degraded to interpreter-only. This file restores the
# fully-traced box-transition coverage:
#   - SetBig inlines a store of a heap-boxed int64 into the float attr
#   - the next traced Get deopts through the load helper's status check
#   - SetSmall reverses the transition across re-record cycles
class Box {
    f = 1.5
    function SetBig() { self.f = 1788507643915805952 }
    function SetSmall() { self.f = 1.5 }
    function Get() { return self.f }
}
function workA(o) {
    bad = 0.0
    n = 0 : int
    while n < 1500 {
        o.SetBig()
        x = o.Get()
        bad = x
        o.SetSmall()
        n = n + 1
    }
    return bad
}
function workB(o) {
    acc = 0.0
    m = 0 : int
    while m < 1200 {
        acc = acc + o.Get()
        m = m + 1
    }
    return acc
}
o = Box()
bad = workA(o)
assert(bad == 1788507643915805952)
assert(o.f == 1.5)
acc = workB(o)
assert(acc == 1800.0)
<: "attr box transition fn tests passed"
