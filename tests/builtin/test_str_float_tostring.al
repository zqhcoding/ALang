#!al
# RED guard: str(x) on float must use ToString.
# SPEC 18.6: "str(x) -> uses the built-in ToString()". The float branch
# uses std::to_string (printf %f, 6 fixed decimals) instead of the ToString
# formatter used by print/fstr/interpolation, so str() disagrees with every
# other float rendering and large magnitudes explode to fixed notation.

assert(str(4.0) == "4", "str(4.0) must match ToString, got " + str(4.0))
assert(str(20 / 5) == "4", "str of true-division float must match ToString")
assert(str(2.5) == "2.5")
assert(str(0.5) == "0.5")
big = 1e20
assert(str(big) == "1e+20", "str(1e20) must match ToString, got " + str(big))
assert(str(1.0 / 3.0) == str(0.33333333333333331) || str(1.0 / 3.0).len == 18)

# int stays exact.
assert(str(42) == "42")

<: "str-float-tostring OK"
