# RED guard (builtin float conversion): IEEE-754 decimal underflow must
# parse to 0.0, not raise. C strtod / Python float / Go ParseFloat all
# return 0.0 for "1e-400" (the value is representable as 0.0); the
# current float(str) path maps the underflow ERANGE to a ValueError.
# Until fixed this test FAILs: the ValueError fires before the asserts.
assert(float("1e-400") == 0.0, "float('1e-400') must underflow to 0.0, not raise")
assert(float("1e308") == 1e308, "1e308 stays in range")
assert(float("1e-323") == 1e-323, "subnormal in-range value parses")
<: "PASS: float underflow semantics"
