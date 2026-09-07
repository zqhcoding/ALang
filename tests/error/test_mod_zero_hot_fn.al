#!al
# Function-frame modulo-by-zero hot-loop test. The loop must actually be
# traced: module frames are never JIT'd (b0f21b8), so the original
# module-level shape only ever exercised the interpreter. Here the compiled
# modulo's zero-guard (IR_CMP_NE_INT on the divisor) is what deopts back to
# the interpreter, which raises ZeroDivisionError. n reaches 0 at iteration
# 5000 — well after the trace installs at the hot threshold.
function work() {
    i = 0
    n = 5000
    r = 0
    while i < 6000 {
        r = i % n
        n = n - 1
        i += 1
    }
    return r
}
<: work()
