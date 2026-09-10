#!al
# Guard (SPEC §15): == binds TIGHTER than &, so `a & b == c` parses as
# `a & (b == c)` — the bool comparison result then reaches the int-only
# bitwise AND and is a TypeError. This pins the §15 ordering (comparison
# above &) via the error shape, complementing the parenthesized positive
# assert in test_precedence_matrix.al.
x = 3 & 1 == 1
<: "unreachable"
