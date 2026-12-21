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
# Bump runs for j = 0 .. 2500 and throws on the last of those calls: the
# side effect must have happened exactly once per call (SPEC 21.6.9: a method
# call that is not inlined goes through the VM's method dispatch and
# produces its side effect once).
assert(b.count == 2501, "callee side effects must happen exactly once per call: count=" + str(b.count))

# Control: a run that never throws increments once per call as well.
c = Bumper()
assert(excLoop(c, 2000) == 2000, "the loop runs to completion without an exception")
assert(c.count == 2000, "one increment per call without an exception: count=" + str(c.count))
println("PASS jit exception replay once")
