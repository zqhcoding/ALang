#!al
# JIT: float paths must never read a heap-boxed int64 (kTagInt64Box) as raw
# double bits.
#
# Defense-in-depth added on the float paths:
#   - entry type guards reject top16 == 0x7FFC (was: any top16 < 0xFFF0)
#   - float global/attr/subscript loads validate the slot is a double and
#     deopt otherwise (helpers return a non-zero status the compiled check
#     turns into a side exit)
#
# E2E note: a fully traced trigger (call stores a boxed int64 into an attr,
# next traced float attr load deopts) is currently blocked by two PRE-EXISTING
# recorder defects — (1) inlined attr stores inside traces crash (garbage obj
# register) and (2) the void-call skip logic mis-tracks the callee bytecode.
# Until those are fixed, part A runs the workload in the interpreter and part
# B guards the traced float path against regressions from the added checks.

# ── A: a float attr that transitions to a boxed int64 stays exact ────────
class Box {
    f = 1.5

    # The extra local store keeps these methods out of the JIT's inliner
    # (inlined attr stores inside traces crash — pre-existing defect above);
    # the calls go through JitCallMethodRuntime and the stores run in the
    # interpreter.
    function SetBig() {
        sink = 0
        self.f = 1788507643915805952
    }

    function SetSmall() {
        sink = 0
        self.f = 1.5
    }

    function Get() {
        return self.f
    }
}

o = Box()
bad = 0.0
n = 0 : int
while n < 1500 {
    o.SetBig()
    x = o.f
    bad = x
    o.SetSmall()
    n = n + 1
}
assert(bad == 1788507643915805952)
assert(o.f == 1.5)

# ── B: traced float attr loads (via call results) stay exact ─────────────
acc = 0.0
m = 0 : int
while m < 1200 {
    acc = acc + o.Get()
    m = m + 1
}
assert(acc == 1800.0)

<: "float box-guard tests passed"
