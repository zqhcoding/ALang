#!al
# Guard: a function whose only return paths sit inside an `if` (no trailing
# return) must yield void on the fall-through path (SPEC 5.4.6: bare return
# and fall-through both produce void; 18.2 void semantics).
#
# Today the compiler sees the if-body's ReturnVal as the function's last
# instruction and skips appending the implicit void return, so the false path
# runs past the instruction stream; the frame-recycle path pushes no value
# and the caller hits "RuntimeError: stack is empty" on assignment.
# See reviews/issues/ for the matching entry.

function MaybeOne(c) {
    if (c) {
        return 1
    }
}

a = MaybeOne(true)
assert(a == 1, "true path returns 1")

b = MaybeOne(false)
assert(type(b).name == "void", "fall-through must yield void, got " + type(b).name)

# statement-position call must also be safe
MaybeOne(false)

# while-only return variant
function WhileOnly(n) {
    while (n > 0) {
        return "hit"
    }
}
assert(type(WhileOnly(0)).name == "void", "while-fallthrough yields void")
assert(WhileOnly(1) == "hit", "while-hit returns the value")

<: "PASS: implicit void return"
