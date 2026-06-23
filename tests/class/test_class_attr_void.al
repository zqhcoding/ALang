# Test: bare name assignment in if block vs top-level block inside method
#
# Bug 4a: `val = v` at top-level of method modifies class attr correctly.
# Bug 4b: `val = v` inside an if block creates a local variable instead.

class TestAssignInIf {
    val = 0

    method TopLevelAssign(v) {
        val = v
        return this.val
    }

    method InIfAssign(v) {
        if v > 0 {
            val = v
        }
        return this.val
    }

    method InIfAssignWithThis(v) {
        if v > 0 {
            this.val = v
        }
        return this.val
    }
}

tc = TestAssignInIf()

r1 = tc.TopLevelAssign(5)
assert(r1 == 5, "TopLevelAssign should set class attr to 5, got " + str(r1))

r2 = tc.InIfAssign(7)
assert(r2 == 7, "InIfAssign should set class attr to 7, got " + str(r2))

r3 = tc.InIfAssignWithThis(9)
assert(r3 == 9, "InIfAssignWithThis should set class attr to 9, got " + str(r3))

<: "PASS: bare name assignment in if block"
