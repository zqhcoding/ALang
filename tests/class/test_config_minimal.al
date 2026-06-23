# Minimal reproduction of bare name assign+read in same method bug
#
# Case 1: top-level bare name assign, then top-level bare name read — FAILS
# Case 2: top-level bare name assign, then top-level this. read — WORKS
# Case 3: two separate methods (Set+Get) — WORKS

class Minimal {
    val = 0

    # Case 1: FAILS with "variable 'val' used before initialization"
    # method Case1(v) {
    #     val = v
    #     return val
    # }

    # Case 2: WORKS
    method Case2(v) {
        val = v
        return this.val
    }

    method Set(v) {
        val = v
    }

    method Get() {
        return this.val
    }
}

m = Minimal()

r2 = m.Case2(5)
assert(r2 == 5, "Case2 should be 5, got " + str(r2))

m.Set(7)
r3 = m.Get()
assert(r3 == 7, "Set+Get should be 7, got " + str(r3))

<: "PASS: minimal cases"
