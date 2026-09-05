#!al
# Shift operator bounds: counts are validated to [0, 63] (RuntimeError
# otherwise, see tests/error/test_shift_bounds.al); the shift itself uses
# unsigned two's-complement arithmetic so negative left-hand values wrap
# instead of hitting C++ signed-shift UB. Full int64 (heap-boxed) values
# participate like any other int.

# ── in-range counts ────────────────────────────────────────────────────
assert((1 << 0) == 1)
assert((1 << 62) == 4611686018427387904)
assert((1 << 63) == -9223372036854775808)  # 2^63 wraps to INT64_MIN
assert((3 << 10) == 3072)
assert((1024 >> 10) == 1)
assert((0 >> 5) == 0)

# ── negative left-hand side ────────────────────────────────────────────
assert((-1 << 1) == -2)
assert((-1 >> 1) == -1)                    # arithmetic shift keeps the sign
assert((-8 >> 2) == -2)
assert((-9223372036854775807 >> 63) == -1) # INT64_MIN+1 arithmetic-shifted

# ── INT64_MIN (heap-boxed) ─────────────────────────────────────────────
minV = -9223372036854775808
assert((minV >> 1) == -4611686018427387904)
assert((minV >> 63) == -1)
assert((minV << 1) == 0)                   # 0x8000..0 << 1 == 0 (mod 2^64)

# ── heap-boxed operands ────────────────────────────────────────────────
big = 1788507643915805952                  # ~1.8e18, outside Int47
assert((big >> 1) == 894253821957902976)
assert((big >> 60) == 1)
small = 1
assert((small << 60) == 1152921504606846976)

# ── shift counts may themselves be heap-boxed (but must be <= 63) ──────
cnt = 60 : int
assert((small << cnt) == 1152921504606846976)

<: "shift bounds tests passed"
