# Test: bare method-table call used as the DIRECT argument of another call
#
# Bug: a bare method call (implicit this., spec 7.5.7 priority 4) evaluates
# to a wrong value (0) when it appears as the direct argument expression of
# another call - class instantiation (NewObject) or an ordinary function
# call. The same bare call works in ordinary expression contexts
# (arithmetic, comparison, return). Wrapping the call in arithmetic
# (`Get() + 1`) also works, so method-table resolution itself is fine; only
# the direct-argument position is miscompiled.
#
# Observed: Mk().v == 0, MkViaFn().v == 0
# Expected: Mk().v == 7, MkViaFn().v == 7 (spec 7.5.7: `Add(x)` is
# equivalent to `this.Add(x)`, in every expression position)

class Inner {
    v = 0
}

class Outer {
    base = 7

    function Get() { return base }

    # bare method call directly as NewObject argument
    function Mk() { return Inner(Get()) }

    # bare method call in arithmetic as NewObject argument (works today)
    function MkAdd() { return Inner(Get() + 1) }

    # bare method call as direct argument of an ordinary function call
    function Id(v) { return v }
    function MkViaFn() { return Inner(Id(Get())) }

    # explicit this. baseline (works today)
    function MkExplicit() { return Inner(this.Get()) }
}

o = Outer()

r1 = o.Mk().v
assert(r1 == 7, "bare method call as NewObject arg: expected 7, got " + str(r1))

r2 = o.MkAdd().v
assert(r2 == 8, "bare method call in arith as NewObject arg: expected 8, got " + str(r2))

r3 = o.MkViaFn().v
assert(r3 == 7, "bare method call as fn-call arg: expected 7, got " + str(r3))

r4 = o.MkExplicit().v
assert(r4 == 7, "explicit this. baseline: expected 7, got " + str(r4))

<: "PASS: bare method call in direct argument position"
