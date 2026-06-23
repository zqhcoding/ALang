# Test: bare-name assignment to class attributes inside methods.
# This verifies the MarkClassAttrRef fix in CompileAssign.
# Without the fix, `x = val` adds x as a local symbol without marking
# it as a class-attr ref, so subsequent reads use LoadLocal instead of
# this.attr, causing "used before initialization" or wrong values.

class TestCounter {
    count = 0

    method AssignAndRead(n) {
        count = n
        return count
    }

    method Increment() {
        count = count + 1
        return count
    }

    method ReadAfterBranch(n) {
        count = n
        if count < 3 {
            count = 3
        }
        return count
    }
}

tc = TestCounter()

r1 = tc.AssignAndRead(5)
assert(r1 == 5, "AssignAndRead(5) should be 5, got " + str(r1))

r2 = tc.Increment()
assert(r2 == 6, "Increment after count=5 should be 6, got " + str(r2))

r3 = tc.ReadAfterBranch(1)
assert(r3 == 3, "ReadAfterBranch(1) should be 3 (clamped to min 3), got " + str(r3))

r4 = tc.ReadAfterBranch(10)
assert(r4 == 10, "ReadAfterBranch(10) should be 10, got " + str(r4))

<: "PASS: bare-name class attribute assignment fix verified"
