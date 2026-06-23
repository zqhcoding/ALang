# Test: bare name assignment to declared class attribute, then read
#
# This tests whether assigning to a declared class attr via bare name
# then reading it works correctly.

class TestClass {
    boxHeight = 3
    val = 0

    method AssignThenRead(h) {
        boxHeight = h
        # separate statement to read
        return boxHeight
    }

    method DirectReturn(h) {
        boxHeight = h
        return boxHeight
    }

    method IfRead(h) {
        boxHeight = h
        if boxHeight < 3 {
            boxHeight = 3
        }
        return boxHeight
    }

    method IfWithLocal(h) {
        bh = h
        if bh < 3 {
            bh = 3
        }
        boxHeight = bh
        return boxHeight
    }
}

tc = TestClass()

r1 = tc.AssignThenRead(5)
assert(r1 == 5, "AssignThenRead should be 5, got " + str(r1))

r2 = tc.DirectReturn(7)
assert(r2 == 7, "DirectReturn should be 7, got " + str(r2))

# r3 = tc.IfRead(1)  -- this causes "used before initialization" error
# Test with workaround
r4 = tc.IfWithLocal(1)
assert(r4 == 3, "IfWithLocal should be 3, got " + str(r4))

<: "PASS: class attr assign/read works, if-read has bug"
