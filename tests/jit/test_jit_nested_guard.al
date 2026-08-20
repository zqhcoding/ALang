#!al
# JIT guard regression: nested if with TWO guard conditions that flip at
# different points in the loop. The inner branch (i == 2500) flips late,
# after the trace recorded the outer not-taken path.
#
# Interpreter (--jit=disable):
#   i in [0,1499]:   outer not-taken -> v=0            acc += 0  (1500 iters)
#   i in [1500,2499]: outer taken, inner not-taken -> v=1   acc += 1 (1000 iters)
#   i == 2500:        v=2 (v=1 then inner sets 2)        acc += 2  (1 iter)
#   i in [2501,2999]: v=1                                acc += 1  (499 iters)
#   acc = 0*1500 + 1*1000 + 2*1 + 1*499 = 1501
#
# Under default JIT this must pass (GUARD_CMP
# side-exit) is open.
# Tracked: reviews/issues/issue_7_jit_guard_cmp_no_sideexit_20260819.md

n = 3000 : int
v = 0 : int
acc = 0 : int
i = 0 : int
while i < n {
    if i >= 1500 {
        v = 1
        if i == 2500 {
            v = 2
        }
    }
    acc = acc + v
    i = i + 1
}
assert(acc == 1501)
<: acc