# Test: RHS bare-name read in same-statement assignment vs separate statement
#
# Theory: `attr = attr + x` works (same statement), but `attr = x; return attr`
# fails (separate statement) with "used before initialization"

class TestRHSRead {
    val = 0

    method SameStmt(v) {
        val = val + v
        return this.val
    }

    method SameStmtReturn(v) {
        val = val + v
        return val
    }

    method SeparateStmt(v) {
        val = v
        return this.val
    }
}

tc = TestRHSRead()

r1 = tc.SameStmt(5)
assert(r1 == 5, "SameStmt should be 5, got " + str(r1))

r2 = tc.SameStmtReturn(5)
# This might fail — assign+read in same stmt, then separate read

r3 = tc.SeparateStmt(7)
assert(r3 == 7, "SeparateStmt should be 7, got " + str(r3))

<: "PASS: RHS read patterns"
