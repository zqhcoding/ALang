#!al
# Regression guard: mixed str arithmetic must be a TypeError.
#
# SPEC §4.2 coercion table: "str | int/float/bool -> error（不自动拼接，需用
# str(x) 或 fstr() 显式转换）" and "int/float | str -> error". The
# implementation instead silently concatenates: InstBinaryAdd's
# "lhs.IsString() || rhs.IsString()" branch (lang/c/vm/vm.cc:6265) runs
# AppendSlotStr on BOTH operands, so 1 + "s" yields "1s" with exit 0.
#
# Desired: a TypeError stating the operands cannot be added. This guard
# passes once mixed + throws.

x = 1 + "s"
<: "unreachable"
