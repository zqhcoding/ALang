# Reproduction: closures created inside a RECURSIVE function share one
# variable slot for the captured local instead of per-frame upvalues.
#
# Observed (fresh uncached run): Walk(3, sink) creates one closure per
# recursion depth, each reading the frame's own `captured` local. After
# the recursion unwinds, every closure returns 300 -- the value of the
# LAST executed frame -- so the depth-2, depth-1 and depth-0 closures
# read a variable that never belonged to their frame. When a deeper
# frame never assigns the name at all, reading it in the closure raises
# "NameError: variable 'captured' used before initialization".
#
# Expected (SPEC 6.7 upvalue table: a parent-function local captures as
# an upvalue; the per-frame binding rules in 3.4): each recursive call
# is its own frame with its own bindings, so each closure captures its
# own frame's value and keeps it after the frame returns.
# sink[0]() == 300, sink[1]() == 200, sink[2]() == 100, sink[3]() == 0.

function Walk(depth, sink) {
    if depth > 0 {
        Walk(depth - 1, sink)
    }
    captured = depth * 100
    sink.append(function () { return captured })
    return void
}

sink = []
Walk(3, sink)
r0 = sink[0]()
r1 = sink[1]()
r2 = sink[2]()
r3 = sink[3]()
println(%"r0={r0} r1={r1} r2={r2} r3={r3}")
assert(r0 == 300, "FAILED: the depth-3 closure lost its captured local")
assert(r1 == 200, "FAILED: the depth-2 closure lost its captured local")
assert(r2 == 100, "FAILED: the depth-1 closure lost its captured local")
assert(r3 == 0, "FAILED: the depth-0 closure lost its captured local")

# A frame that never assigns the name leaves the shared slot
# uninitialized for closures of every frame.
function WalkMixed(depth, sink) {
    if depth > 0 {
        WalkMixed(depth - 1, sink)
    }
    if depth == 2 {
        marked = depth * 100
        sink.append(function () { return marked })
    }
    return void
}

sink2 = []
WalkMixed(3, sink2)
try {
    v = sink2[0]()
    println(%"mixed frame closure returned {v}")
    assert(false, "FAILED: expected a NameError or the frame's own value, got a cross-frame read")
} catch e {
    println(%"mixed frame closure raised: {e}")
}
println("PASS: closures in a recursive function keep their captured locals")
