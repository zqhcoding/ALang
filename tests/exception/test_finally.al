#!al
# Test finally block

# Test 1: try/finally without exception
s1 = ""
try {
  s1 = s1 + "a"
} finally {
  s1 = s1 + "b"
}
s1 = s1 + "c"
assert(s1 == "abc")

# Test 2: try/catch/finally with caught exception
s2 = ""
try {
  s2 = s2 + "a"
  throw "error"
  s2 = s2 + "x"   # Should not execute
} catch (e) {
  s2 = s2 + "b"
} finally {
  s2 = s2 + "c"
}
s2 = s2 + "d"
assert(s2 == "abcd")

# Test 3: try/catch/finally with no exception
s3 = ""
try {
  s3 = s3 + "a"
} catch (e) {
  s3 = s3 + "x"   # Should not execute
} finally {
  s3 = s3 + "b"
}
s3 = s3 + "c"
assert(s3 == "abc")

# Test 4: finally runs with uncaught exception (the exception is expected,
# but we catch it here so the test can continue)
try {
  try {
    throw "inner_error"
  } finally {
    <: "finally_runs_before_propagation\n"
  }
} catch (e) {
  <: "caught after finally\n"
}

<: "All finally tests passed!\n"
