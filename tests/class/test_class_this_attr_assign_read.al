# Test: this.attr read after this.attr assign in same method
# Also test: bare name assign at top-level, then this. read

class TestThisAssign {
    val = 0

    method ThisAssignThisRead(v) {
        this.val = v
        return this.val
    }

    method BareAssignThisRead(v) {
        val = v
        return this.val
    }

    method ThisAssignInIf(v) {
        this.val = v
        if this.val < 3 {
            this.val = 3
        }
        return this.val
    }

    method BareAssignThisReadInIf(v) {
        val = v
        if this.val < 3 {
            this.val = 3
        }
        return this.val
    }
}

tc = TestThisAssign()

r1 = tc.ThisAssignThisRead(5)
assert(r1 == 5, "ThisAssignThisRead should be 5, got " + str(r1))

r2 = tc.BareAssignThisRead(7)
assert(r2 == 7, "BareAssignThisRead should be 7, got " + str(r2))

r3 = tc.ThisAssignInIf(1)
assert(r3 == 3, "ThisAssignInIf should be 3, got " + str(r3))

r4 = tc.BareAssignThisReadInIf(1)
assert(r4 == 3, "BareAssignThisReadInIf should be 3, got " + str(r4))

<: "PASS: this. assign + this. read patterns"
