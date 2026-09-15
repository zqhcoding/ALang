#!al
# BUG: a `finally` block is silently skipped whenever the try/catch construct
# is exited via `return`.
#
# The spec (section 18.1.2 "try/finally" and the section 18 rule 6 summary)
# states the finally block executes whether or not an exception occurs. The
# only documented limitation is a return INSIDE the finally itself swallowing
# an active exception -- a different case. Here the return is in the try body
# or in a catch body, and the finally is dropped entirely.
#
# Observed:
#   1. return (with value) in try        -> finally does NOT run
#   2. bare return in try                -> finally does NOT run
#   3. return in try, catch also present -> finally does NOT run
#   4. return in catch                   -> finally does NOT run
#   5. fall-through completion (control) -> finally DOES run
#
# Expected: every function returns with the finally marker appended, so all
# asserts below hold.

# Variant 1: return with a value inside the try body.
function f1() {
  s = ""
  try {
    s = s + "try"
    return s
  } finally {
    s = s + "-finally"
  }
}

# Variant 2: bare return inside the try body.
g2Marker = ""
function f2() {
  extern g2Marker  # assignments inside a function body are function-local by default
  try {
    g2Marker = g2Marker + "try"
    return
  } finally {
    g2Marker = g2Marker + "-finally"
  }
}

# Variant 3: return inside the try body with a catch clause present.
function f3() {
  s = ""
  try {
    s = s + "try"
    return s
  } catch e {
    s = s + "-catch"
  } finally {
    s = s + "-finally"
  }
}

# Variant 4: return inside the catch body.
function f4() {
  s = ""
  try {
    throw "boom"
  } catch e {
    s = s + "catch"
    return s
  } finally {
    s = s + "-finally"
  }
}

# Control: fall-through completion runs the finally.
function f5() {
  s = ""
  try {
    s = s + "try"
  } finally {
    s = s + "-finally"
  }
  return s
}

v1 = f1()
f2()
v3 = f3()
v4 = f4()
v5 = f5()

assert(v1 == "try-finally")
assert(g2Marker == "try-finally")
assert(v3 == "try-finally")
assert(v4 == "catch-finally")
assert(v5 == "try-finally")

<: "all finally-on-return cases passed\n"
