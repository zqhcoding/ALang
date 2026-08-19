#!al
# JIT: loops containing try/catch are permanently untraceable.
#
# IsJitTraceableLoop statically scans the loop body; TryEnter/TryExit/Throw
# are not in the 36-instruction whitelist, so the loop key is inserted into
# the untraceable_ blacklist BEFORE recording. The loop runs interpreted
# forever. This test verifies the loop still produces correct results over
# many iterations (no hot-path corruption).

n = 3000 : int
caught = 0 : int
i = 0 : int
while i < n {
    try {
        if i % 100 == 0 {
            throw "x"
        }
    } catch e {
        caught = caught + 1
    }
    i = i + 1
}
assert(caught == 30)
<: caught