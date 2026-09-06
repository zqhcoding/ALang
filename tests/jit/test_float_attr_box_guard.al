#!al
# JIT: float paths must never read a heap-boxed int64 (kTagInt64Box) as raw
# double bits — and int paths must never read a double slot as inline-int
# bits. Both directions are guarded:
#   - entry type guards reject top16 == 0x7FFC (was: any top16 < 0xFFF0)
#   - float and int attr/global/subscript loads validate the slot type and
#     deopt otherwise (helpers return a non-zero status the compiled check
#     turns into a side exit)
#
# E2E (fully traced, enabled after the recorder fixes): the loop below is
# traced end to end — SetBig inlines IR_STORE_ATTR writing a heap-boxed
# int64 into the float attr, the next traced Get inlines IR_LOAD_ATTR whose
# helper rejects the non-double slot and deopts; the reverse transition
# (SetSmall writes a double, a later int-typed re-record deopts the same
# way) is exercised by the re-record cycles across the 1500 iterations.
#
# Note: the reads go through the Get() method because a module-level
# `x = o.f` attribute read carries no flat-attr mapping in the caller's
# bytecode (pre-existing recorder limitation — such loads abort recording,
# they do not mis-execute). Attribute loads INSIDE class methods carry the
# mapping and trace fully.

# ── A: a float attr that transitions to a boxed int64 stays exact ────────
class Box {
    f = 1.5

    function SetBig() {
        self.f = 1788507643915805952
    }

    function SetSmall() {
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
    x = o.Get()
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

# ── C: an int attr that transitions to a double stays exact (reverse) ────
class IBox {
    v = 7

    function SetInt() {
        self.v = 1788507643915805952
    }

    function SetFloat() {
        self.v = 2.5
    }

    function Get() {
        return self.v
    }
}

ib = IBox()
got = 0.0
k = 0 : int
while k < 1500 {
    ib.SetInt()
    got = ib.Get()
    ib.SetFloat()
    k = k + 1
}
assert(got == 1788507643915805952)
assert(ib.v == 2.5)

<: "float box-guard tests passed"
