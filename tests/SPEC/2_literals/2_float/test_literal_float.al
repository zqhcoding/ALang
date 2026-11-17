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

# §2.2: scientific notation — exponent (e/E, optional sign, >=1 digit) makes
# the literal float; the dot may be omitted.
assert(1e18 == 1000000000000000000.0)
<: "PASS: sci 1e18\n"

assert(1.5e-3 == 0.0015)
<: "PASS: sci 1.5e-3\n"

assert(2E+3 == 2000.0)
<: "PASS: sci 2E+3\n"

assert(5e0 == 5.0)
<: "PASS: sci 5e0\n"

assert(0e0 == 0.0)
<: "PASS: sci 0e0\n"

assert(type(1e18).name == "float")
assert(type(2.5).name == "float")
assert(type(42).name == "int")
<: "PASS: sci type check\n"

# Exponent is exact token boundary: hex ints unaffected, bare e-identifiers
# stay identifiers (1e falls back to int 1 + ident e).
assert(0x1E == 30)
assert(type(0x1E).name == "int")
<: "PASS: sci hex unaffected\n"

# Leading-dot (.5) literals are outside SPEC 2.2 and not implemented.
