#!al
# Edge cases for finally execution on non-exception exit paths.
#
# Companion to test_finally_return_in_try.al (the basic return-in-try/catch
# repro). This file covers the harder shapes:
#   - nested try: a return must run inner-then-outer finally copies
#   - return of a local variable: the finally body may mutate the variable
#     after the return statement, and the function returns the mutated value
#   - return of a computed expression: the value is fixed before finally runs
#     (the expression is evaluated while the handlers are still active); the
#     finally body still runs
#   - return inside a finally body overrides a return from try/catch
#   - return inside a finally body swallows an active exception (documented
#     limitation, section 18.1.2)
#   - break/continue inside a try body inside a loop must run the finally
#     body AND leave the enclosing try handlers intact (the break/continue
#     only exits the loop, not the try protection around it)
#   - a nested function compiled inside a try body must not inherit the outer
#     try context: its return belongs to its own frame
#
# Every check asserts values; the program must print DONE and exit 0.

# -- 1. nested try: return runs both finally copies, inner first ----------
order1 = ""
function NestedTryReturn() {
  extern order1  # assignments inside a function body are function-local by default
  try {
    try {
      return "nv"
    } finally {
      order1 = order1 + "inner"
    }
  } finally {
    order1 = order1 + "-outer"
  }
}
v1 = NestedTryReturn()
assert(v1 == "nv")
assert(order1 == "inner-outer")

# -- 2. nested try returning a local that both finally bodies mutate -------
function NestedLocalReturn() {
  s = "x"
  try {
    try {
      return s
    } finally {
      s = s + "i"
    }
  } finally {
    s = s + "o"
  }
}
assert(NestedLocalReturn() == "xio")

# -- 3. computed return value is fixed, but finally still runs -------------
marker3 = ""
function FixedValueReturn() {
  extern marker3  # assignments inside a function body are function-local by default
  s = "try"
  try {
    return "v:" + s
  } finally {
    s = s + "-finally"
    marker3 = s
  }
}
assert(FixedValueReturn() == "v:try")
assert(marker3 == "try-finally")

# -- 4. return inside finally overrides return from the try body ----------
function OverrideReturn() {
  try {
    return "from-try"
  } finally {
    return "from-finally"
  }
}
assert(OverrideReturn() == "from-finally")

# -- 5. return inside finally swallows an active exception -----------------
function SwallowActive() {
  try {
    try {
      throw "boom"
    } finally {
      return "swallowed"
    }
  } catch e {
    return "caught:" + str(e)
  }
}
assert(SwallowActive() == "swallowed")

# -- 6. break inside try (in a loop) runs the finally body ----------------
marker6 = ""
for i : range(4) {
  try {
    if i == 2 {
      break
    }
  } finally {
    marker6 = marker6 + str(i)
  }
}
assert(marker6 == "012")

# -- 7. continue on the last iteration still runs the finally body --------
marker7 = ""
for i : range(3) {
  try {
    if i == 2 {
      continue
    }
  } finally {
    marker7 = marker7 + str(i)
  }
}
assert(marker7 == "012")

# -- 8. break must not disarm the try around the loop (post-loop throw) ---
caught8 = ""
try {
  while (true) {
    break
  }
  throw "after-break"
} catch e {
  caught8 = "caught:" + str(e)
}
assert(caught8 == "caught:after-break")

# -- 9. nested function inside a try body owns its return -----------------
outerFinally9 = ""
function ContainerFn() {
  extern outerFinally9  # assignments inside a function body are function-local by default
  result = ""
  try {
    inner = function() {
      return "inner-ret"
    }
    result = result + inner()
  } finally {
    outerFinally9 = "ran"
  }
  return result
}
assert(ContainerFn() == "inner-ret")
assert(outerFinally9 == "ran")

# -- 10. return inside a catch body, finally mutates the returned local ---
function CatchReturnModified() {
  s = ""
  try {
    throw "t"
  } catch e {
    s = "catch"
    return s
  } finally {
    s = s + "-fin"
  }
}
assert(CatchReturnModified() == "catch-fin")

# -- 11. deep nesting: catch-body return runs inner then outer finally ----
order11 = ""
function DeepCatchReturn() {
  extern order11  # assignments inside a function body are function-local by default
  try {
    try {
      throw "deep"
    } catch e {
      return "c"
    } finally {
      order11 = order11 + "if"
    }
  } finally {
    order11 = order11 + "of"
  }
}
assert(DeepCatchReturn() == "c")
assert(order11 == "ifof")

# -- 12. break inside catch body inside try inside loop: finally + guard --
marker12 = ""
guard12 = ""
try {
  for i : range(5) {
    try {
      throw "hit"
    } catch e {
      if i == 1 {
        break
      }
      marker12 = marker12 + str(i)
    } finally {
      marker12 = marker12 + "f" + str(i)
    }
  }
  guard12 = "loop-done"
} catch e {
  assert(false, "outer try must stay armed: " + str(e))
}
assert(marker12 == "0f0f1")
assert(guard12 == "loop-done")

<: "DONE\n"
