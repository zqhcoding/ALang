#!al
# Guard: compiled global loads must verify the slot encoding they decode.
# A global can rebind between trace invocations; without the guards the
# compiled load decodes the new value's bits as the recorded type:
# - object global rebound to a string: the pointer mask yields a GcString*
#   the attr read dereferences as an Object* (garbage or crash), surfacing as the interpreter.s TypeError,
# - float global rebound to an int: the int slot's NaN-boxed bits read as
#   raw double bits (garbage accumulator).
# The guards deopt to the interpreter, which re-runs the load with its own
# semantics (AttributeError for the string, exact arithmetic for the int).
class Box {
    v = 0
}

gObj = Box()
gObj.v = 1
gF = 1.5

class Flipper {
    n = 0
    function FlipObj() {
        n = n + 1
        if n == 2000 {
            extern gObj
            gObj = "flip"
        }
        return n
    }
    function FlipFloat() {
        n = n + 1
        if n == 2000 {
            extern gF
            gF = 7
        }
        return n
    }
}

function workObj(fp) {
    total = 0
    i = 0
    while i < 3000 {
        total = total + gObj.v
        fp.FlipObj()
        i += 1
    }
    return total
}

function workFloat(fp) {
    total = 0.0
    i = 0
    while i < 3000 {
        total = total + gF
        fp.FlipFloat()
        i += 1
    }
    return total
}

fp = Flipper()

threw = false
try {
    workObj(fp)
} catch e : TypeError {
    threw = true
}
assert(threw, "reading .v off the rebound string must raise TypeError")
# The flip happens inside the 2000th FlipObj call; the next iteration's
# global load deopts and raises before FlipObj runs again: 2000 calls.
assert(fp.n == 2000, %"FlipObj ran {fp.n} times, want 2000")

fp2 = Flipper()
r = workFloat(fp2)
# 2000 iterations at 1.5, then the flip lands and every later iteration
# (including the deopt one) adds 7 interpreted: 3000 + 7000.
assert(r == 10000.0, %"float global total {r}, want 10000.0")
assert(fp2.n == 3000, %"FlipFloat ran {fp2.n} times, want 3000")

<: "PASS: jit global loads guard their slot encodings"
