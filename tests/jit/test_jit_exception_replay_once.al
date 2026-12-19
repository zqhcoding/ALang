#!al
# Guard: an exception raised by a method called from a compiled trace must not
# replay the call: the callee's side effects must happen exactly once. The
# fallback used to re-execute the throwing call after the side exit. The loop
# must live in a function frame and be hot enough to trace.
class Bumper {
    count = 0
    function Bump(k) {
        count = count + 1
        if k == 2500 {
            throw "boom"
        }
        return count
    }
}
function excLoop(bp, n) {
    j = 0
    while j < n {
        bp.Bump(j)
        j += 1
    }
    return j
}
b = Bumper()
caught = ""
try {
    excLoop(b, 5000)
} catch e {
    caught = str(e)
}
assert(caught != "", "the exception must surface")
assert(b.count == 5001, "callee side effects replayed: count=" + str(b.count))
println("PASS jit exception replay once")
