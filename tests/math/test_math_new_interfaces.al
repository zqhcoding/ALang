# SPEC §12.3.4: math new interfaces - isinf/isnan/isfinite, hyperbolic, utility, stats, special, seed
# TODO: impl pending - all tests RED until new interfaces are implemented
import math

# Test 1: isinf/isnan/isfinite
assert(math.isinf(math.inf) == true)
assert(math.isinf(-math.inf) == true)
assert(math.isinf(1.0) == false)
assert(math.isnan(math.nan) == true)
assert(math.isnan(1.0) == false)
assert(math.isfinite(1.0) == true)
assert(math.isfinite(math.inf) == false)
assert(math.isfinite(math.nan) == false)

# Test 2: hyperbolic functions
assert(math.sinh(0) == 0.0)
assert(math.cosh(0) == 1.0)
assert(math.tanh(0) == 0.0)
assert(math.asinh(0) == 0.0)

# Test 3: hypot (Euclidean norm)
assert(math.hypot(3, 4) == 5.0)
assert(math.hypot(1, 1, 1) > 1.7)  # sqrt(3) ~ 1.732

# Test 4: copysign
assert(math.copysign(3, -1) == -3.0)
assert(math.copysign(-3, 1) == 3.0)

# Test 5: fmod
result = math.fmod(10.5, 3)
assert(result == 1.5, "fmod(10.5, 3) should be 1.5, got: " + str(result))

# Test 6: gcd and lcm
assert(math.gcd(12, 18) == 6)
assert(math.gcd(12, 18, 24) == 6)  # variadic
assert(math.lcm(4, 6) == 12)

# Test 7: degrees and radians
assert(math.degrees(math.pi) == 180.0)
assert(math.radians(180) == math.pi)

# Test 8: cbrt (cube root, accepts negative)
assert(math.cbrt(27) == 3.0)
assert(math.cbrt(-8) == -2.0, "cbrt(-8) should be -2.0, got: " + str(math.cbrt(-8)))
# Test 9: sign
assert(math.sign(-5) == -1)
assert(math.sign(0) == 0)
assert(math.sign(3.14) == 1)

# Test 10: clamp
assert(math.clamp(15, 0, 10) == 10)
assert(math.clamp(-5, 0, 10) == 0)
assert(math.clamp(5, 0, 10) == 5)

# Test 11: statistics
nums = [1, 2, 3, 4, 5]
assert(math.sum(nums) == 15)
assert(math.prod(nums) == 120)
assert(math.mean(nums) == 3.0)
assert(math.variance(nums) == 2.0)
assert(math.median(nums) == 3.0)
assert(math.median([1, 2, 3, 4]) == 2.5)  # even count

# Test 12: special functions
assert(math.ldexp(0.5, 3) == 4.0)  # 0.5 * 2^3
parts = math.frexp(8.0)  # [0.5, 4] because 8 = 0.5 * 2^4
assert(parts[0] == 0.5)
assert(parts[1] == 4)

parts = math.modf(-3.7)  # [-0.7, -3.0]
assert(parts[1] == -3.0)

# Test 13: seed for deterministic random
math.seed(42)
r1 = math.random()
math.seed(42)  # reset
r2 = math.random()
assert(r1 == r2, "same seed should produce same random sequence")

# Test 14: std deviation
nums = [2, 4, 4, 4, 5, 5, 7, 9]
sd = math.stddev(nums)
assert(sd > 0, "stddev should be positive for non-uniform data")

print("test_math_new_interfaces: all tests passed")
