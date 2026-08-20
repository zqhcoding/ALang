#!al
# JIT + OOP: method call with a receiver whose internal state flips mid-loop.
# The object's count field goes int -> the value set by Set(val). Exercises
# the IR_CALL_METHOD_RUNTIME fallback path (developer commit 37f1fb2) when the
# method's captured class slot is re-checked across the flip.
#
# Interpreter (--jit=disable): n=1500 iterations, Set(i % 7) sets state to
# [0..6] cycling; Get() returns it. final state after i=1499 -> 1499 % 7 = 1.
# Under default JIT must produce the SAME final state.
# This is a positive equivalence test (must PASS under both modes).

class Box {
    state = 0
    function Set(v) {
        state = v
        return state
    }
    function Get() {
        return state
    }
}
b = Box()
n = 1500 : int
i = 0 : int
while i < n {
    b.Set(i % 7)
    i = i + 1
}
assert(b.Get() == (n - 1) % 7)
assert(b.Get() == 1)
<: b.Get()