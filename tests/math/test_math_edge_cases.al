# SPEC §12.3.4: math edge cases - round half away from zero, trunc vs floor, random range
import math

# Test 1: math.round half away from zero (NOT banker's rounding)
assert(math.round(0.5) == 1.0, %"round(0.5) should be 1.0 (half away from zero), got: {math.round(0.5)}")
assert(math.round(2.5) == 3.0, %"round(2.5) should be 3.0 (NOT 2.0 banker's), got: {math.round(2.5)}")
assert(math.round(-0.5) == -1.0, "round(-0.5) should be -1.0, got: " + str(math.round(-0.5)))
assert(math.round(-2.5) == -3.0, "round(-2.5) should be -3.0 (NOT -2.0 banker's), got: " + str(math.round(-2.5)))
assert(math.round(0.4) == 0.0)
assert(math.round(0.6) == 1.0)

# Test 2: math.ceil always returns float
assert(type(math.ceil(3.2)).name == "float")
assert(math.ceil(3.0) == 3.0)  # ceil of integer float
assert(math.ceil(-3.2) == -3.0)  # ceil(-3.2) = -3 (toward positive)

# Test 3: math.floor always returns float
assert(type(math.floor(3.8)).name == "float")
assert(math.floor(3.0) == 3.0)
assert(math.floor(-3.8) == -4.0)  # floor(-3.8) = -4 (toward negative)

# Test 4: math.trunc truncates toward zero
assert(math.trunc(3.8) == 3.0)
assert(math.trunc(-3.8) == -3.0, "trunc(-3.8) should be -3.0, got: " + str(math.trunc(-3.8)))
assert(math.trunc(0.5) == 0.0)

# Test 5: trunc vs floor on negatives
# trunc(-3.8) = -3 (toward zero)
# floor(-3.8) = -4 (toward negative infinity)
assert(math.trunc(-3.8) == -3.0)
assert(math.floor(-3.8) == -4.0)

# Test 6: math.random returns [0.0, 1.0)
for i : range(100) {
  r = math.random()
  assert(r >= 0.0 && r < 1.0, "random should be [0,1), got: " + str(r))
}

# Test 7: math.fabs
assert(math.fabs(-5.0) == 5.0)
assert(math.fabs(5.0) == 5.0)
assert(math.fabs(0) == 0.0)

# Test 8: math.atan2
assert(math.atan2(0, 0) == 0.0)
assert(math.atan2(1, 0) == math.pi / 2.0, "atan2(1,0) should be pi/2")

# Test 9: math.exp and math.log inverse
assert(math.exp(0) == 1.0)
assert(math.log(1) == 0.0)
assert(math.log(math.e) == 1.0)

# Test 10: math.pow special cases
assert(math.pow(2, 0) == 1.0)  # anything^0 = 1
assert(math.pow(0, 0) == 1.0)  # 0^0 = 1 (convention)
assert(math.pow(-2, 2) == 4.0)  # negative base, integer exp
assert(math.pow(-2, 3) == -8.0)

# Test 11: math.sin/cos/tan
assert(math.sin(0) == 0.0)
assert(math.cos(0) == 1.0)
assert(math.tan(0) == 0.0)

# Test 12: constants
assert(math.pi == 3.141592653589793)
assert(math.e == 2.718281828459045)
assert(math.inf > 0)
assert(math.nan != math.nan)  # NaN != NaN

# Test 13: math.min/max with both int returns int
assert(type(math.min(3, 7)).name == "int", "min(int,int) should return int, got: " + str(type(math.min(3, 7)).name))
assert(type(math.max(3, 7)).name == "int")
assert(type(math.min(3.0, 7.0)).name == "float", "min(float,float) should return float")
assert(type(math.min(3, 7.0)).name == "float", "min(int,float) should return float (promoted)")

print("test_math_edge_cases: all tests passed")
