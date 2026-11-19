#!al
# Regression guard: mixed str arithmetic must be a TypeError.
#
# The reference's coercion contract rejects str + number (no implicit
# concatenation; convert explicitly with str(x) or fstr()) in both operand
# orders. The implementation instead silently concatenates: InstBinaryAdd's
# "lhs.IsString() || rhs.IsString()" branch (lang/c/vm/vm.cc:6265) runs
# AppendSlotStr on BOTH operands, so 1 + "s" yields "1s" with exit 0.
#
# The divergence is tracked in
# reviews/issues/issue_296_mixed_str_concat_no_typeerror_20261119.md; this
# file is the live reproduction of that behavior.

x = 1 + "s"
<: "unreachable"
