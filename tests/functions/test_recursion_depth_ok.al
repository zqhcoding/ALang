#!al
# Guard: deep-but-legal recursion must
# work under the default AL_RECURSION_LIMIT (10000 frames incl. entry).

function f(n) {
    if n <= 0 { return 0 }
    return 1 + f(n - 1)
}
assert(f(5000) == 5000, "recursion to depth 5000 must return correctly")
<: "recursion depth ok PASS"
