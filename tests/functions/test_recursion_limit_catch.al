#!al
# Guard: the recursion-depth RuntimeError is catchable.
# After catching, execution continues with the frame stack intact.

function f(n) {
    if n <= 0 { return 0 }
    return 1 + f(n - 1)
}

got = false
try {
    f(500)
} catch e {
    got = true
}
assert(got, "the recursion-depth error must be catchable")

# The interpreter keeps working afterwards.
assert(f(100) == 100, "recursion works again after the caught overflow")
<: "recursion limit catch PASS"
