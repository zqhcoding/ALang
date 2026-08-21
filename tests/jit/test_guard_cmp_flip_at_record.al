#!al
# JIT guard regression: condition flip at the recording iteration (M == 1000
# == kHotThreshold). The trace starts recording when the back-edge counter
# reaches 1000, which happens at the end of i=999's iteration. The recording
# iteration is therefore i=1000, where `i == 1000` is TRUE.
#
# When the flip point M equals the recording iteration
# (M=1000), the original bug manifested as an infinite loop (timeout 124)
# because the trace recording/compilation path was corrupted.
#
# With the fix, recordedTrue=true at i=1000, so the trace includes the body
# (v=5). Subsequent iterations (i=1001..2999) have the condition FALSE, the
# guard fires and side-exits to the jump target (post-body). The interpreter
# resumes and correctly skips the body while v stays 5.
#
# Interpreter (--jit=disable):
#   i in [0, 999]:   v=0, acc += 0  (1000 iters)
#   i = 1000:        v=5, acc += 5
#   i in [1001, 2999]: v=5, acc += 5  (1999 iters)
#   acc = 5 * 2000 = 10000
#
# Under default JIT this must also produce acc=10000 (no infinite loop).
# Tracked: reviews/issues/issue_7_jit_guard_cmp_no_sideexit_20260819.md

n = 3000 : int
v = 0 : int
acc = 0 : int
i = 0 : int
while i < n {
    if i == 1000 {
        v = 5
    }
    acc = acc + v
    i = i + 1
}
assert(acc == 10000)
<: acc
