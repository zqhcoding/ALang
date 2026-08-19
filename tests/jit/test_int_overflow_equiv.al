#!al
# JIT: int arithmetic near the 47-bit NaN-boxing boundary must behave
# IDENTICALLY with JIT on and off. A-Lang ints are signed 47-bit
# (-2^46..2^46-1, ~7e13); beyond that Slot::Int truncates to the low 48
# bits. Whether that truncation matches the interpreter is what matters for
# JIT correctness here (the truncation policy itself is tracked separately
# as a NaN-boxing concern).
#
# The loop grows a value past 2^46 via repeated doubling, so truncation
# kicks in mid-loop; JIT and interpreter must agree on every step.

v = 1 : int
i = 0 : int
while i < 60 {
    v = v * 2
    i = i + 1
}
# 2^60 mod 2^48 == 0 (truncated), then a few more toggles
assert(v == 0)
<: v