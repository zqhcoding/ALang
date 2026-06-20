#!al

# §2.2: float literals

assert(3.14 == 3.14)
<: "PASS: float 3.14\n"

assert(0.001 == 0.001)
<: "PASS: float 0.001\n"

assert(12345.6789 == 12345.6789)
<: "PASS: float 12345.6789\n"

# Negative via unary minus
neg = -2.718
assert(neg == -2.718)
<: "PASS: negative float -2.718\n"

# TODO: Leading-dot (.5) and scientific notation (1e3, 2.5e-1) not in spec §2.2 and not implemented
