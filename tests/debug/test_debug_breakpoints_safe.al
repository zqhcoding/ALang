# SPEC §12.3.13: debug.breakPoints safe for-in (fix GC crash); printExpr undefined returns void
import debug
import sys

# Test 1: breakPoints() returns list (should be safe for-in after fix)
debug.clearAllBreakPoints()
debug.breakPoint("test.al", 5)
debug.breakPoint("test.al", 10)

# This should NOT segfault (fix GC crash in for-in)
bps = debug.breakPoints()
assert(type(bps).name == "list")
assert(bps.len == 2, "should have 2 breakpoints, got: " + str(bps.len))

# Iterate safely (was crashing in old impl due to GC reclaiming dict elements)
for bp : bps {
  assert(type(bp).name == "dict")
  # Each bp has "file" and "lineno" keys
  assert(bp["file"] != "")
  assert(bp["lineno"] > 0)
}

# Test 2: clearBreakPoint removes specific breakpoint
debug.clearBreakPoint("test.al", 5)
bps = debug.breakPoints()
assert(bps.len == 1, "should have 1 breakpoint after clear, got: " + str(bps.len))

# Test 3: clearAllBreakPoints removes all
debug.clearAllBreakPoints()
bps = debug.breakPoints()
assert(bps.len == 0)

# Test 4: breakPoint type mismatch throws TypeError
try {
  debug.breakPoint(42, 5)
  assert(false, "breakPoint(42,5) should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 5: breakPoint missing args throws TypeError
try {
  debug.breakPoint("test.al")
  assert(false, "breakPoint with missing lineno should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 6: setHook with non-function throws TypeError
try {
  debug.setHook(42)
  assert(false, "setHook(42) should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 7: getHook returns void when no hook set
debug.clearAllBreakPoints()
# Note: can't clear hook directly, but getHook should return function or void
hook = debug.getHook()
assert(type(hook).name == "void" || type(hook).name == "function",
       "getHook should return void or function, got: " + type(hook).name)

# Test 8: printExpr on empty string returns void (not throw)
result = debug.printExpr("")
assert(type(result).name == "void", "printExpr('') should return void, got: " + type(result).name)

print("test_debug_breakpoints_safe: all tests passed")
