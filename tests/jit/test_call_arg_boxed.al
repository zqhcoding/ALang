#!al
# A heap-boxed int64 argument to a fallback-called method fires the argument
# Int47 range check inside the compiled call setup (the 72+reserved
# in-flight fixup on x86) — the deopt resumes at the loop head and the
# interpreter re-executes the call with full Slot::Int semantics. The final
# call must return 2^47 + 4999 exactly (total is reassigned each iteration;
# the deopt churn from the permanently-boxed argument replays only pure
# loads, so values stay exact).
class Calc {
    function Sum(a, b) {
        if a > b { return a + b }
        return b
    }
}
function work(c) {
    big = 140737488355328
    total = 0
    i = 0
    while i < 5000 {
        total = c.Sum(big, i)
        i += 1
    }
    return total
}
c = Calc()
r = work(c)
assert(r == 140737488360327)
<: "call arg boxed test passed"
