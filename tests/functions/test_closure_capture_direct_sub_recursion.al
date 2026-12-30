#!al
# Guard: a closure created in a recursion level keeps reading that level's
# own local after the recursive call returns. A single-parameter self
# recursion written as name(n - const) compiles to a dedicated direct-call
# instruction whose frame-reuse path used to skip closing the open upvalue,
# so the closure read the deeper frame's value (200 before, 0 after).
import os
import sys

function V(n) {
    captured = n * 100
    f = function() { return captured }
    before = f()
    if n == 0 {
        return [before, -1]
    }
    inner = V(n - 1)
    after = f()
    return [before, after, inner]
}

r = V(2)
assert(r[0] == 200, %"the closure reads its own frame before the recursive call: {r[0]}")
assert(r[1] == 200, %"the closure reads its own frame after the recursive call: {r[1]}")
assert(r[2][0] == 100 && r[2][1] == 100, %"the inner level keeps its own frame values: {r[2]}")
println("PASS closure capture survives the direct self call")
