# Test math.sqrt and math.pow - SPEC 12.3.4
import math

# sqrt
assert(type(math.sqrt(16)).name == "float")
assert(math.sqrt(16) == 4.0)
assert(math.sqrt(0) == 0.0)
assert(math.sqrt(1) == 1.0)
assert(math.sqrt(2) > 1.4142)
assert(math.sqrt(2) < 1.4143)
assert(math.sqrt(100) == 10.0)

# sqrt of negative throws DomainError (new SPEC: no longer returns nan)
try {
  sn = math.sqrt(-1.0)
  assert(false, "sqrt(-1) should throw DomainError")
} catch e : DomainError {
} catch e {
  assert(false, "should throw DomainError, got: " + type(e).name)
}

# sqrt of small positive
assert(math.sqrt(0.25) == 0.5)
assert(math.sqrt(0.0001) == 0.01)

# pow
assert(type(math.pow(2, 3)).name == "float")
assert(math.pow(2, 3) == 8.0)
assert(math.pow(2, 0) == 1.0)
assert(math.pow(2, 1) == 2.0)
assert(math.pow(2, 10) == 1024.0)
assert(math.pow(10, 2) == 100.0)
assert(math.pow(1, 100) == 1.0)
assert(math.pow(0, 0) == 1.0)
assert(math.pow(0, 5) == 0.0)

# pow with negative exponent (fractional results)
p = math.pow(2, -1)
assert(p > 0.4999)
assert(p < 0.5001)

# pow with negative base
assert(math.pow(-2, 2) == 4.0)
assert(math.pow(-2, 3) == -8.0)

# pow with fractional exponent
pe = math.pow(4, 0.5)
assert(pe > 1.9999)
assert(pe < 2.0001)

# Accepts int args (returns float)
assert(math.sqrt(4) == 2.0)
assert(math.pow(2, 3) == 8.0)

print("test_math_pow_sqrt: PASS")
