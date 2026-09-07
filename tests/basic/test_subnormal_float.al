#!al
# Subnormal (denormal) double literals are representable and accepted; only
# overflow beyond the double range is a compile error. The literal parser
# used to reject underflow too (std::stod throws out_of_range for any ERANGE,
# including subnormal results) — 1e-310, 5e-324 and 1e-400 failed to compile
# even though C/C++/Python accept them.
x = 1e-310
assert(x > 0 && x < 1e-300)
y = 5e-324
assert(y > 0)
assert(y < 1e-320)
z = 1e-400
assert(z == 0)
big = 1.7976931348623157e308
assert(big > 0)
tiny_norm = 2.2250738585072014e-308
assert(tiny_norm > 0)
<: "subnormal float tests passed"
