# Test: class attribute assignment using this. vs bare name
#
# Bug: bare name assignment `val = h` inside method causes
# "variable 'val' used before initialization" on subsequent bare name read.
# Workaround: use `this.val = h` for assignment, then bare name read works.

class TestThis {
    val = 0

    method WithThis(h) {
        this.val = h
        return val
    }

    method WithThisBoth(h) {
        this.val = h
        if val < 3 {
            this.val = 3
        }
        return val
    }
}

tc = TestThis()

r1 = tc.WithThis(5)
assert(r1 == 5, "WithThis should be 5, got " + str(r1))

r2 = tc.WithThisBoth(1)
assert(r2 == 3, "WithThisBoth should be 3, got " + str(r2))

<: "PASS: this. assignment + bare name read works"
