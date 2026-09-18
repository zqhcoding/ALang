#!al
# Scientific-notation float literals (lexer exponent support).
#
# Covers: exponent forms (e/E, optional +/-, >=1 digit), float typing with
# and without a dot, exact token boundaries (method call / hex / incomplete
# exponent fallback), and default-arg usage.
#
# The .jitoff marker file makes tests/run.sh execute this test a second time
# with --jit=disable; both modes must pass.

a = 1e18
b = 1.5e-3
c = 2E+3
d = 5e0
z = 0e0

assert(type(a).name == "float")
assert(type(b).name == "float")
assert(type(c).name == "float")
assert(type(d).name == "float")
assert(type(z).name == "float")

assert(a == 1000000000000000000.0)
assert(b == 0.0015)
assert(c == 2000.0)
assert(d == 5.0)
assert(z == 0.0)

# Round-trip through float arithmetic: 0.0015 is not binary-exact, so the
# 1000-iteration accumulation carries rounding error — assert with tolerance.
acc = 0.0
n = 0 : int
while n < 1000 {
    acc = acc + b
    n = n + 1
}
diff = acc - 1.5
if diff < 0 {
    diff = -diff
}
assert(diff < 1e-9)

# Hex ints are unaffected (E is a hex digit there).
h = 0x1E
assert(h == 30)
assert(type(h).name == "int")

# Incomplete exponents are not consumed at the lexer level: "1e" lexes as
# int 1 + identifier e, so "1e" alone is a parse error in expressions
# (digit/identifier juxtaposition), exactly like pre-existing "1 x".
# Token-boundary fallback is verified by tests/ut/lexer (UT layer).

# Scientific literal is one token: str() conversion reads the whole number
# (float str() format via ToString, same as print/interpolation).
s = str(1.5e1)
assert(s == "15")

# Scientific notation as a function default value (single float token).
function Scale(x = 1e-6) {
    return x * 1000000
}
assert(Scale() == 1.0)
assert(Scale(2e-3) == 2000.0)

<: "scientific notation tests passed"
