assert(1 << 3 == 8)
assert(1 << 1 == 2)
assert(1 << 8 == 256)
assert(3 << 2 == 12)
assert(1024 << 1 == 2048)
# Spec: shift count must be in [0, 63] (out of range raises RuntimeError,
# validated in tests/error/test_shift_bounds.al); result wraps in int64.
assert(1 << 62 == 4611686018427387904)
assert(1 << 63 == -9223372036854775808)  # 2^63 wraps to INT64_MIN
<: "PASS: §4.3.4 left shift\n"
