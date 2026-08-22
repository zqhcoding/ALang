# Test math constants - SPEC 12.3.4
import math

# pi is float
assert(type(math.pi).name == "float")
# pi ≈ 3.141592653589793
assert(math.pi > 3.14)
assert(math.pi < 3.15)

# e is float
assert(type(math.e).name == "float")
# e ≈ 2.718281828459045
assert(math.e > 2.71)
assert(math.e < 2.72)

# inf is positive infinity
assert(type(math.inf).name == "float")
# Inf is greater than any finite number
assert(math.inf > 1000000.0)
# Inf + any finite = inf
assert(math.inf == math.inf + 1.0)
# Inf * 2 = inf
assert(math.inf == math.inf * 2.0)
# Inf - inf is nan (not a number)
nan_val = math.inf - math.inf
assert(nan_val != nan_val)

# nan is Not-A-Number
assert(type(math.nan).name == "float")
# nan != nan (defining property of NaN)
assert(math.nan != math.nan)
# nan is not equal to itself
assert(not (math.nan == math.nan))

# Constants are accessible as attributes (not functions)
pi = math.pi
e = math.e
inf = math.inf
nan = math.nan
assert(pi > 3.0)
assert(e > 2.0)
assert(inf > 1000000.0)

print("test_math_constants: PASS")
