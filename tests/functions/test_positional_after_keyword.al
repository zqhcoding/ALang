#!al
# Guard: positional argument after a keyword argument is rejected (SPEC 6.3.5).
# Today the parser emits only "warning: positional argument cannot follow
# keyword argument" and the program exits 1 with no error message -- a fatal
# outcome carrying a warning-level prefix. Desired: a proper compile error.
# The pattern below matches both the current warning text and a future
# error-formulated message. See reviews/issues/ for the matching entry.

function Add(a, b) {
    return a + b
}

r = Add(b=2, 1)
print("unreachable")
<: "unreachable"
