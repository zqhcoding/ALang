#!al
# Regression guard: mixed str arithmetic must be a TypeError.
#
# The coercion contract rejects str + number (no implicit concatenation;
# convert explicitly with str(x) or fstr()) in both operand orders. The
# mixed-type rejection lives in the add sites across the interpreter and
# fused dispatch rings (vm core ops arith_compare/fused and the coroutine
# slice path). The companion .expected pins the diagnostic text and the
# non-zero exit, so a regression back to silent concatenation fails here.

x = 1 + "s"
<: "unreachable"
