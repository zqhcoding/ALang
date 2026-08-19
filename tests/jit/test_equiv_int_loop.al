#!al
# JIT correctness: int loop result must be identical with JIT on (default)
# and off (-j=disable). Loop count > kHotThreshold=1000 to trigger tracing.
#
# This also exercises: hot backedge detection, IncLocalInt / ArithAddLocal
# fast paths, int type specialization, IR_GUARD_TYPE on loop locals.

n = 2000 : int
sum = 0 : int
i = 0 : int
while i < n {
    sum = sum + i
    i = i + 1
}
expected = n * (n - 1) / 2
assert(sum == expected)
assert(sum == 1999000)
<: sum