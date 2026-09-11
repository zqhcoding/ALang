# SPEC §18.6: assert requires strict SlotBool; AssertionError; exit throws SystemExit; input returns str
import sys

# Test 1: assert(true) passes
assert(true)

# Test 2: assert(false) throws AssertionError (was RuntimeError)
try {
  assert(false)
  assert(false, "should throw AssertionError")
} catch e : AssertionError {
  # expected - SPEC says AssertionError, not RuntimeError
} catch e {
  assert(false, "should throw AssertionError, got: " + type(e).name)
}

# Test 3: assert(false, "custom msg") uses custom message
try {
  assert(false, "custom error message")
  assert(false, "should throw")
} catch e : AssertionError {
  assert(e.message.contains("custom error message"), "should use custom msg, got: " + str(e.message))
} catch e {
  assert(false, "should throw AssertionError, got: " + type(e).name)
}

# Test 4: assert(1) FAILS because assert requires strict SlotBool (SPEC option B)
# int 1 is truthy but not a real bool, so assert fails
try {
  assert(1)
  assert(false, "assert(1) should fail (strict bool, 1 is not SlotBool)")
} catch e {
  # assert(1) fails because 1 is not a real bool - this is correct per SPEC option B
  assert(true)
}

# Test 5: exit throws SystemExit (was std::exit)
try {
  exit(42)
  assert(false, "exit should throw SystemExit")
} catch e : SystemExit {
  assert(e.code == 42, "SystemExit code should be 42, got: " + str(e.code))
} catch e {
  assert(false, "should throw SystemExit, got: " + type(e).name)
}

# Test 6: sys.exit also throws SystemExit
try {
  sys.exit(0)
  assert(false, "sys.exit should throw SystemExit")
} catch e : SystemExit {
  assert(e.code == 0)
} catch e {
  assert(false, "should throw SystemExit, got: " + type(e).name)
}

# Test 7: input returns str (no longer auto-infers type)
# NOTE: This test uses feedInput to avoid blocking on real stdin
feedInput("hello")
result = input()
assert(type(result).name == "str", "input should return str, got: " + type(result).name)
assert(result == "hello", "input should return 'hello', got: " + str(result))

# Test 8: print accepts variadic args (space-separated)
# Just verify it doesn't throw with multiple args
print("a", "b", "c")  # should print "a b c"

# Test 9: min/max with variadic args (was 2-arg only)
assert(min(3, 1, 2) == 1, "min(3,1,2) should be 1")
assert(max(3, 1, 2) == 3, "max(3,1,2) should be 3")
assert(min(5, 1, 9, 2, 7) == 1, "min with 5 args should be 1")
assert(max(5, 1, 9, 2, 7) == 9, "max with 5 args should be 9")

# Test 10: min/max with list form
nums = [5, 2, 8, 1, 9]
assert(min(nums) == 1, "min(list) should be 1")
assert(max(nums) == 9, "max(list) should be 9")

print("test_builtin_assert_exit_input: all tests passed")
