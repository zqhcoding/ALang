# Test math error paths - SPEC 12.3.4
# Updated to new SPEC semantics: type mismatches throw TypeError (no silent 0.0);
# domain errors throw DomainError; overflow throws OverflowError.
import math

# sqrt with non-numeric throws TypeError
try {
  math.sqrt("hello")
  assert(false)
} catch e : TypeError {
}
try {
  math.sqrt(void)
  assert(false)
} catch e : TypeError {
}
try {
  math.sqrt(true)
  assert(false, "bool is NOT int per SPEC")
} catch e : TypeError {
}
try {
  math.sqrt([1, 2])
  assert(false)
} catch e : TypeError {
}

# pow with non-numeric args throws TypeError
try {
  math.pow("hello", "world")
  assert(false)
} catch e : TypeError {
}

# trig functions with non-numeric throw TypeError
try {
  math.sin("hello")
  assert(false)
} catch e : TypeError {
}
try {
  math.cos(void)
  assert(false)
} catch e : TypeError {
}
try {
  math.tan(true)
  assert(false)
} catch e : TypeError {
}
try {
  math.atan2("hello", "world")
  assert(false)
} catch e : TypeError {
}

# exp with non-numeric throws TypeError
try {
  math.exp("hello")
  assert(false)
} catch e : TypeError {
}

# log(0) returns -inf (not thrown, industry convention); log(-1) throws DomainError
r = math.log(0)
assert(r == -math.inf, "log(0) should be -inf")
try {
  math.log(-1)
  assert(false, "log(-1) should throw DomainError")
} catch e : DomainError {
} catch e {
  assert(false, "should throw DomainError, got: " + type(e).name)
}

# Rounding functions with non-numeric throw TypeError
try {
  math.ceil("hello")
  assert(false)
} catch e : TypeError {
}
try {
  math.floor(void)
  assert(false)
} catch e : TypeError {
}

# min/max with non-numeric throw TypeError
try {
  math.min("hello", "world")
  assert(false)
} catch e : TypeError {
}

# Wrong arg count throws TypeError
try {
  math.sqrt()
  assert(false)
} catch e : TypeError {
}
try {
  math.sqrt(4, 99)
  assert(false)
} catch e : TypeError {
}
try {
  math.pow(2, 3, 99)
  assert(false)
} catch e : TypeError {
}

# Domain errors
try {
  math.sqrt(-1)
  assert(false)
} catch e : DomainError {
}
try {
  math.asin(2)
  assert(false)
} catch e : DomainError {
}
try {
  math.acos(2)
  assert(false)
} catch e : DomainError {
}

# Overflow errors
try {
  math.pow(10, 400)
  assert(false, "pow overflow should throw OverflowError")
} catch e : OverflowError {
} catch e {
  assert(false, "should throw OverflowError, got: " + type(e).name)
}

# random() still works
r = math.random()
assert(type(r).name == "float")
assert(r >= 0.0)
assert(r < 1.0)

print("test_math_errors: PASS")
