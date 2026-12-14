# Test: for-loop variable shadowing a same-named class attribute
#
# Block scoping: the for-in element is a fresh binding scoped to the loop.
# Inside the loop body bare reads see the element (1/2/3); after the loop the
# element binding dies and bare reads resolve to the class attribute again.
# The attribute itself is never modified by the loop.

class T {
    x = "attr"

    function F() {
        seen = []
        post = []
        for x : [1, 2, 3] {
            seen.append(x)
            post.append(function() { return x })
        }
        out = []
        for fn : post {
            out.append(fn())
        }
        return [seen, out]
    }
}

t = T()
r = t.F()

assert(r[0][0] == 1, "loop body first read should be 1, got " + str(r[0][0]))
assert(r[0][1] == 2, "loop body second read should be 2, got " + str(r[0][1]))
assert(r[0][2] == 3, "loop body third read should be 3, got " + str(r[0][2]))
assert(r[1].len == 3 && r[1][0] == 1 && r[1][1] == 2 && r[1][2] == 3,
       "closures capture the element value of their iteration, got " + str(r[1]))
assert(t.x == "attr", "attribute must not be modified by the loop, got " + str(t.x))

<: "PASS: for-var shadowing attribute reads"
