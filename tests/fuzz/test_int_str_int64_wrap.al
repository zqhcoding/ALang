# RED guard (builtin int conversion): int() on a digit string outside
# [-2^63, 2^63-1] must uniformly raise ValueError. Current behavior:
# INT64_MAX+1 ("9223372036854775808") silently wraps to INT64_MIN
# (-9223372036854775808) while longer strings raise - the boundary
# input produces a sign-flipped dirty value with rc=0.
# Until fixed this test FAILs: the wrap is observed, not the error.
v = int("9223372036854775808")
assert(false, %"int('...808') must raise ValueError, got wrapped {v} (RED guard)")
