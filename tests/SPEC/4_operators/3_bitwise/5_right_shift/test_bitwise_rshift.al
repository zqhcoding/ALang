assert(8 >> 2 == 2)
assert(16 >> 2 == 4)
assert(1024 >> 5 == 32)
assert(7 >> 1 == 3)
assert(100 >> 3 == 12)
# Spec: arithmetic right shift (sign-extending); count must be in [0, 63]
# (out of range raises RuntimeError, validated in tests/error/test_shift_bounds.al).
assert((-8 >> 2) == -2)
assert((-9223372036854775807 >> 63) == -1)
<: "PASS: §4.3.5 right shift\n"
