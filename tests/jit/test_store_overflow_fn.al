#!al
# Int47 store-overflow deopt inside a traced function-frame loop. When the
# doubled value crosses the inline-int boundary, the compiled store's range
# guard fires, the side-exit stub commits the boxed value (StoreCommitInfo),
# and the interpreter resumes PAST the store — the doubling must stay exact
# through 2^50 (heap-boxed).
#
# The doubling only starts after iteration 1000 so the trace installs at the
# hot threshold BEFORE the crossing (a plain 60-iteration loop never gets
# hot, and the pre-M-4 store-overflow coverage lived only in module-level
# loops, which are never traced since b0f21b8). After the crossing the trace
# is evicted and the loop finishes interpreted — values must remain exact.
function work() {
    v = 1048576
    i = 0
    while i < 2000 {
        # Nested ifs, NOT `&&`: the short-circuit operator compiles to a
        # non-fused Compare instruction (stack operands), which the trace
        # pre-scan rejects — the loop would silently stay interpreted.
        if i >= 1000 {
            if i < 1030 { v = v * 2 }
        }
        i += 1
    }
    return v
}
r = work()
assert(r == 1125899906842624)
<: "store overflow fn test passed"
