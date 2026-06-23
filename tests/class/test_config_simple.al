# Test: this.val read after bare name assignment in same method

class TestThisRead {
    val = 0

    method AssignAndThisRead(v) {
        val = v
        return this.val
    }

    method AssignThenIfThisRead(v) {
        val = v
        if this.val < 3 {
            val = 3
        }
        return this.val
    }
}

tc = TestThisRead()

r1 = tc.AssignAndThisRead(5)
assert(r1 == 5, "AssignAndThisRead should be 5, got " + str(r1))

r2 = tc.AssignThenIfThisRead(1)
assert(r2 == 3, "AssignThenIfThisRead should be 3, got " + str(r2))

<: "PASS: this. read after bare name assign"
