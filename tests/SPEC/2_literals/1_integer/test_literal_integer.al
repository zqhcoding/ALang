#!al

# §2.1: integer literals

# Decimal
assert(42 == 42)
<: "PASS: decimal 42\n"

assert(0 == 0)
<: "PASS: decimal 0\n"

assert(999999 == 999999)
<: "PASS: decimal 999999\n"

# Negative via unary minus
assert(-5 == -5)
<: "PASS: negative -5\n"

# Hexadecimal (0x / 0X prefix)
assert(0xFF == 255)
<: "PASS: hex 0xFF == 255\n"

assert(0x0A == 10)
<: "PASS: hex 0x0A == 10\n"

assert(0Xff == 255)
<: "PASS: hex 0Xff == 255\n"

# Octal (0o / 0O prefix)
assert(0o17 == 15)
<: "PASS: octal 0o17 == 15\n"

assert(0O755 == 493)
<: "PASS: octal 0O755 == 493\n"

assert(0o0 == 0)
<: "PASS: octal 0o0 == 0\n"

assert(0o777777777777777777777 == 9223372036854775807)
<: "PASS: octal INT64_MAX == 9223372036854775807\n"

# Binary (0b / 0B prefix)
assert(0b1010 == 10)
<: "PASS: binary 0b1010 == 10\n"

assert(0B11111111 == 255)
<: "PASS: binary 0B11111111 == 255\n"

assert(0b111111111111111111111111111111111111111111111111111111111111111 == 9223372036854775807)
<: "PASS: binary INT64_MAX == 9223372036854775807\n"

# Large literals: full int64 range (Int47 inline + heap-boxed dual representation, SPEC 19.3)
assert(140737488355327 == 140737488355327)              # 2^47-1 (largest inline)
assert(140737488355328 == 140737488355328)              # 2^47   (heap-boxed)
assert(9223372036854775807 == 9223372036854775807)      # INT64_MAX
assert(-9223372036854775807 - 1 == -9223372036854775808)  # INT64_MIN
<: "PASS: int64 range literals (Int47 boundary, INT64_MAX/MIN)\n"
