#!al
# Guard: a division-by-zero guard that fires mid-body must resume the
# interpreter at the division itself, not replay the loop head. A loop-head
# replay re-executes the committed method call of the same iteration, so the
# tally records one extra bump before the ZeroDivisionError surfaces.
# Both division shapes are exercised: the stack-operand form (Inst_BinaryDiv)
# and the fused local-operand form (Inst_ArithDivLocal). The divisor drains
# to zero only after the hot threshold, so the guarded division runs compiled
# when the guard fires.

class Tally {
    n = 0
    function Bump() {
        n = n + 1
    }
}

function drainStackDiv(t, n) {
    i = 0
    div = 2000
    x = 0
    while i < n {
        t.Bump()
        x = 10 / div
        div = div - 1
        i += 1
    }
    return x
}

# Fused local-operand division: x = x / den as Inst_ArithDivLocal (the fused
# form stores into its own first operand). The dividend is re-set to a fresh
# int right before the division on every iteration: after any division the
# local holds a float, and a float dividend divides in float (inf, no guard).
function drainLocalDiv(t, n) {
    i = 0
    den = 2000
    x = 100
    while i < n {
        t.Bump()
        x = 100
        x = x / den
        den = den - 1
        i += 1
    }
    return x
}

t1 = Tally()
threw1 = false
try {
    drainStackDiv(t1, 2100)
} catch e : ZeroDivisionError {
    threw1 = true
}
assert(threw1, "stack-operand division must raise ZeroDivisionError")
# div drains to zero at i == 2000: iterations 0..1999 divide normally, and the
# failing iteration's own Bump runs once before the division raises: 2001.
# A loop-head replay would add one duplicate bump (2002).
assert(t1.n == 2001, %"stack div replay: {t1.n} bumps, want 2001")

t2 = Tally()
threw2 = false
try {
    drainLocalDiv(t2, 2100)
} catch e : ZeroDivisionError {
    threw2 = true
}
assert(threw2, "local-operand division must raise ZeroDivisionError")
assert(t2.n == 2001, %"local div replay: {t2.n} bumps, want 2001")

<: "PASS: jit div-by-zero guard resumes without replaying committed calls"
