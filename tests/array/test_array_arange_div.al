# SPEC §12.3.5: array.arange half-open interval fix; div zero throws; inverse singular throws
import array

# Test 1: arange(10, 0, -3) returns 4 elements [10, 7, 4, 1] (was 3 elements - bug)
a = array.arange(10, 0, -3)
lst = a.toList()
assert(lst.len == 4, "arange(10,0,-3) should have 4 elements, got: " + str(lst.len))
assert(lst[0] == 10.0)
assert(lst[1] == 7.0)
assert(lst[2] == 4.0)
assert(lst[3] == 1.0)  # This element was missing in old impl (bug)

# Test 2: arange(0, 10, 2) returns [0, 2, 4, 6, 8]
a = array.arange(0, 10, 2)
lst = a.toList()
assert(lst.len == 5)
assert(lst[0] == 0.0)
assert(lst[4] == 8.0)

# Test 3: arange(5) returns [0, 1, 2, 3, 4]
a = array.arange(5)
assert(a.toList().len == 5)
assert(a.toList()[0] == 0.0)
assert(a.toList()[4] == 4.0)

# Test 4: arange step=0 throws ValueError
try {
  array.arange(0, 10, 0)
  assert(false, "arange step=0 should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}

# Test 5: div by zero throws ArithmeticError (was returning inf)
a = array.ndarray([1.0, 2.0, 3.0])
b = array.ndarray([0.0, 0.0, 0.0])
try {
  a.div(b)
  assert(false, "div by zero should throw ArithmeticError")
} catch e : ArithmeticError {
  # expected - SPEC says div zero throws, not returns inf
} catch e {
  assert(false, "should throw ArithmeticError, got: " + type(e).name)
}

# Test 6: inverse of singular matrix throws ArithmeticError
singular = array.ndarray([[1, 2], [2, 4]])  # det=0
try {
  singular.inverse()
  assert(false, "inverse of singular should throw ArithmeticError")
} catch e : ArithmeticError {
  # expected - SPEC says singular throws ArithmeticError (not RuntimeError)
} catch e {
  assert(false, "should throw ArithmeticError, got: " + type(e).name)
}

# Test 7: det of singular returns 0.0 (not throws)
det = singular.det()
assert(det == 0.0, "det of singular should be 0.0, got: " + str(det))

# Test 8: non-rectangular input throws ValueError
try {
  array.ndarray([[1, 2], [3]])
  assert(false, "non-rectangular should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + type(e).name)
}

print("test_array_arange_div: all tests passed")
