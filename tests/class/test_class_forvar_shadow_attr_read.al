# Test: for-loop variable shadowing a same-named class attribute
#
# Bug: inside a class method, when a for-loop variable shares its name with a
# class attribute, bare-name READS of that name resolve to the attribute both
# inside the loop body and after the loop - the loop variable slot (holding
# the iteration values 1/2/3) is invisible to bare-name reads, while the loop
# writes go into that slot (write/read asymmetry). The attribute itself is
# never modified by the loop.
#
# Observed: loop body reads [attr, attr, attr]; x after loop "attr"
# Expected: loop body reads [1, 2, 3]; x after loop 3 (the iteration contract keeps the
# last iteration value in the loop variable); attribute stays "attr"

class T {
    x = "attr"

    function F() {
        seen = []
        for x : [1, 2, 3] {
            seen.append(x)
        }
        return [seen, x]
    }
}

t = T()
r = t.F()

assert(r[0][0] == 1, "loop body first read should be 1, got " + str(r[0][0]))
assert(r[0][1] == 2, "loop body second read should be 2, got " + str(r[0][1]))
assert(r[0][2] == 3, "loop body third read should be 3, got " + str(r[0][2]))
assert(r[1] == 3, "loop variable after loop should keep last value 3, got " + str(r[1]))
assert(t.x == "attr", "attribute must not be modified by the loop, got " + str(t.x))

<: "PASS: for-var shadowing attribute reads"
