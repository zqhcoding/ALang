# SPEC §18.1.5: Type-filtered catch semantics
# Validates catch e : Type matching rules

# Test 1: catch e : str catches string throws
try {
  throw "string error"
} catch e : str {
  assert(e == "string error")
} catch e {
  assert(false, "should be caught by catch e : str")
}

# Test 2: catch e : int catches integer throws
try {
  throw 42
} catch e : int {
  assert(e == 42)
} catch e {
  assert(false, "should be caught by catch e : int")
}

# Test 3: catch e : FileNotFoundError catches specific OSError subclass
import fs
try {
  fs.readFile("/nonexistent_xyz_123")
  assert(false, "should throw")
} catch e : FileNotFoundError {
  assert(true, "FileNotFoundError caught specifically")
} catch e : OSError {
  assert(false, "FileNotFoundError should be caught before OSError")
}

# Test 4: catch e : OSError catches all OSError subclasses (fallback)
try {
  fs.readFile("/nonexistent_xyz_123")
  assert(false, "should throw")
} catch e : OSError {
  assert(true, "OSError catches FileNotFoundError (subclass)")
}

# Test 5: Multiple catch blocks - first match wins
try {
  throw "hello"
} catch e : int {
  assert(false, "int catch should not match string")
} catch e : str {
  assert(true, "str catch should match")
} catch e {
  assert(false, "fallback should not be reached")
}

# Test 6: catch e (no type) catches everything
try {
  throw "anything"
} catch e {
  assert(e == "anything")
}

# Test 7: Unmatched type propagates to outer try
try {
  try {
    throw "inner"
  } catch e : int {
    assert(false, "int catch should not match string")
  }
} catch e : str {
  assert(e == "inner", "should propagate to outer str catch")
}

# Test 8: bare throw re-throws current exception preserving type
try {
  try {
    throw "deep error"
  } catch e {
    throw  # re-throw
  }
} catch e : str {
  assert(e == "deep error", "re-thrown exception should preserve type and value")
}

# Test 9: finally always runs (with and without exception)
finallyRan = false
try {
  # no exception
} finally {
  finallyRan = true
}
assert(finallyRan, "finally should run without exception")

finallyRan2 = false
try {
  try {
    throw "test"
  } finally {
    finallyRan2 = true
  }
} catch e {
  # exception propagated through finally
}
assert(finallyRan2, "finally should run with exception")

print("test_catch_type_filter: all tests passed")
