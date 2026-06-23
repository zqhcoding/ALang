# Test: module-level class with bare name assign+read in same method

class TestStep {
    val = 0

    method AssignAndRead(v) {
        val = v
        return val
    }

    method AssignThenIf(v) {
        val = v
        if val < 3 {
            val = 3
        }
        return val
    }
}

tc = TestStep()

r1 = tc.AssignAndRead(5)
assert(r1 == 5, "AssignAndRead should be 5, got " + str(r1))

r2 = tc.AssignThenIf(1)
assert(r2 == 3, "AssignThenIf should be 3, got " + str(r2))

<: "PASS: module-level class assign+read in method"
