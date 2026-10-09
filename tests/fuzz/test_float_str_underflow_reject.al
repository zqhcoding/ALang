# Guard (builtin float conversion): IEEE-754 decimal underflow must
# parse to 0.0, not raise. C strtod / Python float / Go ParseFloat all
# return 0.0 for "1e-400" (the value is representable as 0.0); the
# float(str) path used to map the underflow ERANGE to a ValueError.
# Overflow ("1e309") stays a ValueError, aligned with source literals.
assert(float("1e-400") == 0.0, "float('1e-400') must underflow to 0.0, not raise")
assert(float("-1e-400") == 0.0, "signed underflow to zero too")
assert(float("1e308") == 1e308, "1e308 stays in range")
assert(float("1e-323") == 1e-323, "subnormal in-range value parses")
try {
    v = float("1e309")
    assert(false, %"float('1e309') must raise ValueError, got {v}")
} catch e {
    assert(str(e).find("cannot convert") >= 0, %"unexpected error: {e}")
}
<: "PASS: float underflow semantics"
