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

# TODO: octal (0o77) and binary (0b1010) not in spec §2.1 and not implemented
