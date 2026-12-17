# Test: native function keyword arguments (registration argNames)
# Functions registered WITHOUT parameter names must keep rejecting kwargs.
import testNativeMod

# 1. Keyword args filled by name (reorder)
assert(testNativeMod.kw(a=1, b="x", c=true) == "a=int,b=str,c=bool")

# 2. Mixed positional + keyword
assert(testNativeMod.kw(1, c=false) == "a=int,b=void,c=bool")
assert(testNativeMod.kw(1, b="x", c=true) == "a=int,b=str,c=bool")

# 3. All positional (backward compatible)
assert(testNativeMod.kw(1, "x", true) == "a=int,b=str,c=bool")

# 4. Absent optional params delivered as Void
assert(testNativeMod.kw() == "a=void,b=void,c=void")
assert(testNativeMod.kw(c=true) == "a=void,b=void,c=bool")

# 5. Keyword-arg native that yields via CoroBlock (stack restore on resume).
# The call happens inside a coroutine body so it reaches InstDoCallKw.
function KwYieldRunner(x) {
  return testNativeMod.kw_yield(x=x)
}
c = co KwYieldRunner("hello")
assert(c.result == "yield:hello")

# 6. Native registered WITHOUT param names still rejects keyword args
try {
  testNativeMod.return_arg(0, x=1)
  assert(false)
} catch e {
  assert(true)
}

# 7. Unknown parameter name rejected
try {
  testNativeMod.kw(a=1, z=2)
  assert(false)
} catch e {
  assert(true)
}

# 8. Duplicate parameter (positional + keyword) rejected
try {
  testNativeMod.kw(1, a=2)
  assert(false)
} catch e {
  assert(true)
}

# 9. Too many positional args rejected
try {
  testNativeMod.kw(1, "x", true, 9)
  assert(false)
} catch e {
  assert(true)
}

<: "All native keyword-arg tests passed"
