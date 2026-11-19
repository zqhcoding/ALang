#!al
# Guard: integer literals beyond uint64 are a compile error
# ("integer literal out of range for int64"). Within (int64, uint64] the
# literal wraps two's-complement -- pinned in test_numeric_literals.al.
x = 18446744073709551616
<: "unreachable"
