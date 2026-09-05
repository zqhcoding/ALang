#!al
# Edge-case guards for builtins that predate full-int64 (heap-boxed) values:
#   - int(float) raises OverflowError when the double does not fit int64
#     (the C++ cast is UB there — x86 yields INT64_MIN garbage)
#   - abs(INT64_MIN) wraps to INT64_MIN (two's complement, matching unary
#     minus) instead of UB via std::abs
#   - chr() validates the full int64 codepoint range 0..0x10FFFF (the old
#     int32 truncation silently wrapped chr(2^32 + 65) into 'A', and
#     out-of-range codes produced an empty string)
#   - range() accepts full-int64 bounds (Windows LLP64: long is 32-bit, the
#     bounds were truncated) with an overflow-safe reserve

# ── int(float): in-range exact, out-of-range OverflowError ──────────────
# (scientific notation like 9.3e18 is not lexed yet — decimal form used)
assert(int(3.7) == 3)
assert(int(-3.7) == -3)
assert(int(1000000000000000000.0) == 1000000000000000000)  # within int64, heap-boxed
# Note: 9223372036854775807.0 as a double IS 2^63 (INT64_MAX is not double-
# representable), so it is correctly out of range:
try {
    int(9223372036854775807.0)
    assert(false, "int(2^63 as double) should raise OverflowError")
} catch e : OverflowError {
    <: "caught OverflowError for int(2^63)"
}
try {
    int(9300000000000000000.0)                     # > INT64_MAX
    assert(false, "int(9.3e18) should raise OverflowError")
} catch e : OverflowError {
    <: "caught OverflowError for int(9.3e18)"
}
try {
    int(-9300000000000000000.0)                    # < INT64_MIN
    assert(false, "int(-9.3e18) should raise OverflowError")
} catch e : OverflowError {
    <: "caught OverflowError for int(-9.3e18)"
}

# ── abs: full int64 range ────────────────────────────────────────────────
assert(abs(5) == 5)
assert(abs(-5) == 5)
assert(abs(9223372036854775807) == 9223372036854775807)
assert(abs(-9223372036854775807) == 9223372036854775807)
assert(abs(-9223372036854775808) == -9223372036854775808)  # wraps, == unary minus
assert(-(-9223372036854775808) == -9223372036854775808)    # same wrap via unary minus

# ── chr: full Unicode range validated ────────────────────────────────────
assert(chr(65) == "A")
assert(chr(0x10FFFF) != "")                        # top of the Unicode range
assert(chr(9731) == "☃")                           # snowman U+2603
assert(chr(10052) == "❄")                          # snowflake U+2744
try {
    chr(0x110000)                                  # one past the range
    assert(false, "chr(0x110000) should raise ValueError")
} catch e : ValueError {
    <: "caught ValueError for chr(0x110000)"
}
try {
    chr(-1)
    assert(false, "chr(-1) should raise ValueError")
} catch e : ValueError {
    <: "caught ValueError for chr(-1)"
}

# ── range: full-int64 bounds ─────────────────────────────────────────────
big = range(9223372036854775807 - 3, 9223372036854775807)
assert(big.len == 3)
assert(big[0] == 9223372036854775804)
neg = range(0, -6, -2)
assert(neg.len == 3)
assert(neg[2] == -4)

<: "builtin edge guards passed"
