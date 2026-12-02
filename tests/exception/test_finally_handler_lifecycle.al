#!al
# Guard: try/finally handler lifecycle. Four shapes:
# 1. a throw from the catch-path finally copy runs the body once (the copy
#    pops the finally handler before inlining, so the throw propagates
#    instead of re-entering the landing pad),
# 2. a catch-body throw leaves the whole try statement (siblings popped at
#    catch-body entry - the next clause never sees it),
# 3. an exit statement inside an outer finally copy does not re-run the
#    inner finally that the same exit path already ran,
# 4. a return inside a catch body runs the finally exactly once.

# ---- shape 1: catch-path finally copy throw runs the body once ----
log1 = []
try {
  try {
    throw RuntimeError("inner")
  } catch e {
    # caught; the catch body completes normally
  } finally {
    log1.append("f1")
    throw RuntimeError("from-finally")
  }
} catch outer1 {
  log1.append("outer:" + str(outer1.message))
}
assert(log1.len == 2, %"finally copy must run once, log: {log1}")
assert(log1[0] == "f1" && log1[1] == "outer:from-finally", %"unexpected flow: {log1}")

# ---- shape 2: catch-body throw leaves the try (no sibling capture) ----
log2 = []
try {
  try {
    throw ValueError("first")
  } catch e : ValueError {
    log2.append("caught-first")
    throw RuntimeError("from-catch")
  } catch e2 : RuntimeError {
    assert(false, "sibling catch must not capture the catch-body throw")
  } finally {
    log2.append("f2")
  }
} catch outer2 {
  log2.append("outer:" + str(outer2.message))
}
assert(log2.len == 3, %"catch-body throw flow log: {log2}")
assert(log2[0] == "caught-first" && log2[1] == "f2" && log2[2] == "outer:from-catch",
       %"sibling capture or finally misrun: {log2}")

# ---- shape 3: exit inside the outer finally copy does not re-run the inner one ----
log3 = []
function NestedFinallyExit(log) {
  try {
    try {
      return 1
    } finally {
      log.append("B")
    }
  } finally {
    log.append("A")
    return 2
  }
}
rv3 = NestedFinallyExit(log3)
assert(rv3 == 2, %"the exit inside the outer finally overrides the pending return, got {rv3}")
assert(log3.len == 2, %"inner finally must run exactly once on the exit path, log: {log3}")
assert(log3[0] == "B" && log3[1] == "A", %"unexpected order: {log3}")

# ---- shape 4: return inside a catch body runs the finally once ----
log4 = []
function ReturnFromCatch(log) {
  try {
    throw RuntimeError("boom")
  } catch e {
    log.append("catch")
    return 7
  } finally {
    log.append("f4")
  }
}
rv4 = ReturnFromCatch(log4)
assert(rv4 == 7, %"return value from the catch body, got {rv4}")
assert(log4.len == 2, %"finally must run exactly once on the catch-path return, log: {log4}")
assert(log4[0] == "catch" && log4[1] == "f4", %"unexpected order: {log4}")

# ---- shape 5: lexically later exits process the layers fresh ----
log5 = []
function FreshWalkPerExit(log, takeFirst) {
  try {
    if takeFirst {
      return 1
    }
    return 2
  } finally {
    log.append("F")
  }
}
assert(FreshWalkPerExit(log5, true) == 1, "first exit returns its value")
assert(FreshWalkPerExit(log5, false) == 2, "second exit returns its value")
assert(log5.len == 2, %"each exit path runs the finally once, log: {log5}")

print("finally handler lifecycle guard complete")
