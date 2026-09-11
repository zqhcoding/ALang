# SPEC §12.3.4: math throws TypeError on bad type; DomainError on domain error; OverflowError
import math

# Test 1: math.sqrt("hello") throws TypeError (was silently returning 0.0)
try {
  math.sqrt("hello")
  assert(false, "sqrt('hello') should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 2: math.sqrt(true) throws TypeError (bool NOT treated as int)
try {
  math.sqrt(true)
  assert(false, "sqrt(true) should throw TypeError (bool not int)")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 3: math.sqrt(-1) throws DomainError (was returning nan)
try {
  math.sqrt(-1)
  assert(false, "sqrt(-1) should throw DomainError")
} catch e : DomainError {
  # expected - SPEC says domain errors throw DomainError, not return nan
} catch e {
  assert(false, "should throw DomainError, got: " + type(e).name)
}

# Test 4: math.log(-1) throws DomainError (was returning nan)
try {
  math.log(-1)
  assert(false, "log(-1) should throw DomainError")
} catch e : DomainError {
  # expected
} catch e {
  assert(false, "should throw DomainError, got: " + type(e).name)
}

# Test 5: math.log(0) returns -inf (NOT thrown - industry convention)
result = math.log(0)
assert(result == math.inf * -1, "log(0) should be -inf, got: " + str(result))

# Test 6: math.asin(2) throws DomainError (out of [-1,1] range)
try {
  math.asin(2)
  assert(false, "asin(2) should throw DomainError")
} catch e : DomainError {
  # expected
} catch e {
  assert(false, "should throw DomainError, got: " + type(e).name)
}

# Test 7: math.pow overflow throws OverflowError
try {
  math.pow(10, 400)
  assert(false, "pow(10,400) should throw OverflowError")
} catch e : OverflowError {
  # expected
} catch e {
  assert(false, "should throw OverflowError, got: " + type(e).name)
}

# Test 8: basic math still works
assert(math.sqrt(16) == 4.0)
assert(math.pow(2, 10) == 1024.0)
assert(math.ceil(3.2) == 4.0)
assert(math.floor(3.8) == 3.0)

# Test 9: math.min/max with mixed int/float
assert(math.min(3, 7) == 3)  # both int -> int
assert(math.min(3.5, 7) == 3.5)  # mixed -> float
assert(math.max(3.0, 7.0) == 7.0)  # both float -> float

# Test 10: math.round half away from zero (not banker's)
assert(math.round(0.5) == 1.0)
assert(math.round(2.5) == 3.0)  # NOT banker's (banker's would be 2.0)
assert(math.round(-0.5) == -1.0)
assert(math.round(-2.5) == -3.0)  # NOT banker's (banker's would be -2.0)

print("test_math_throws_errors: all tests passed")
