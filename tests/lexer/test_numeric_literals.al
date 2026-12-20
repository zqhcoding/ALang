#!al
# Lexer: numeric literal forms
# - decimal ints, no octal form (leading zeros are a compile error, guarded
#   in test_int_leading_zero.expected)
# - hex: 0x / 0X prefixes, mixed case digits
# - int64 max is exact; literals beyond int64 are a compile error
#   (guarded in test_int64_overflow_reject.expected); the one exception is
#   the negated 2^63 literal spelling INT64_MIN
# - floats: decimal + scientific notation (e/E, optional sign)

# zero and plain decimal
assert(0 == 0)
assert(42 == 42)
assert(999999 == 999999)

# hex forms
assert(0xFF == 255)
assert(0x0A == 10)
assert(0Xff == 255)
assert(0xDEADBEEF == 3735928559)
assert(0x7FFFFFFFFFFFFFFF == 9223372036854775807)

# int64 max is exact, no wrap
int64max = 9223372036854775807
assert(int64max == 9223372036854775807)
assert(int64max + 1 == -9223372036854775808) # int64 arithmetic wraps

# the negated 2^63 literal folds to INT64_MIN (the bare 2^63 literal is a
# compile error, pinned in test_int64_overflow_reject.expected)
assert(-9223372036854775808 == int64max + 1)
assert(-0x8000000000000000 == int64max + 1)

# negative literals are unary minus on a positive literal
assert(-17 == 0 - 17)
assert(-0 == 0)

# float decimal forms
f1 = 3.14
f2 = 0.001
f3 = 12345.6789
assert(f1 == 3.14)
assert(f2 == 0.001)
assert(f3 == 12345.6789)

# float scientific forms, all are float type
assert(1e18 == 1000000000000000000)
assert(1.5e-3 == 0.0015)
assert(2E+3 == 2000)
assert(5e0 == 5.0)
assert(type(1e18).name == "float")
assert(type(2E+3).name == "float")

# int literals stay int (no auto-float)
assert(type(42).name == "int")
assert(type(0xFF).name == "int")

<: "numeric literals PASS"
