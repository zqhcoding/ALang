#!al
# Regression: control flow leaving a catch body must pop the still-live
# sibling catch/finally handlers (CompileTry now widens tryDepth_ around each
# catch body, so return/break/continue emit the matching Inst_TryExit).
#
# Before the fix, a `return` inside a catch body leaked the sibling handlers
# onto the VM's global handler stack; a later unrelated exception could be
# routed to the stale handler's catchPc inside a foreign frame (silent
# control-flow hijack / garbage bytecode execution).
#
# Every check below asserts values; the program must print DONE and exit 0.

# ── 1. return inside a typed catch with a live sibling catch ──
function PickTyped(input) {
  try {
    throw "miss"
  } catch e : str {
    return "typed:" + e
  } catch e {
    assert(false)
    return "generic"
  }
}
assert(PickTyped(1) == "typed:miss")

# ── 2. return inside the last (catch-all) clause ──
function PickGeneric(x) {
  try {
    if x { throw 7 }
    return "direct"
  } catch e : str {
    assert(false)
    return "str"
  } catch e {
    return "generic:" + str(e)
  }
}
assert(PickGeneric(true) == "generic:7")
assert(PickGeneric(false) == "direct")

# ── 3. return inside a catch whose try also has a finally clause ──
function PickWithFinally(x) {
  try {
    throw "x" + str(x)
  } catch e : str {
    return "cf:" + e
  } catch e {
    return "cg"
  } finally {
    # finally runs inlined on the catch path before the return completes
    # (value-wise nothing to assert here; presence must not disturb routing)
  }
}
assert(PickWithFinally(3) == "cf:x3")

# ── 4. break/continue inside catch bodies inside loops ──
acc = []
for i : range(6) {
  try {
    if i % 2 == 0 {
      throw "even"
    }
    acc.append("v" + str(i))
  } catch e : str {
    if i == 4 {
      break  # break inside a catch body: must pop sibling handlers
    }
    acc.append("c" + str(i))
    continue
  } catch e {
    acc.append("g")
  }
}
assert(acc.len == 4)
assert(acc[0] == "c0")
assert(acc[1] == "v1")
assert(acc[2] == "c2")
assert(acc[3] == "v3")

# ── 5. typed-catch type-check failure falls through to the sibling catch ──
# (exercises the remaining-handler routing that the leaked handlers corrupted)
function Fallthrough(x) {
  try {
    throw 42
  } catch e : str {
    assert(false)
    return "str"
  } catch e {
    return "int:" + str(e)
  }
}
assert(Fallthrough(1) == "int:42")

# ── 6. leak-shape stress: many return-in-catch calls, then verify that a
# mismatched typed catch inside a try still re-throws correctly instead of
# being hijacked by a stale handler ──
function LeakyMany(n) {
  total = 0
  for i : range(n) {
    try {
      throw "s"
    } catch e : str {
      total = total + 1
      if i == n - 1 {
        return total  # return inside catch on the LAST iteration
      }
    } catch e {
      total = total + 100
    }
  }
  return total
}
assert(LeakyMany(5) == 5)

function HijackGuard() {
  hijacked = false
  try {
    try {
      throw 99
    } catch e : str {
      hijacked = true  # must NOT run: 99 is an int
      return
    }
  } catch e {
    assert(str(e) == "99")
  }
  assert(!hijacked)
}
HijackGuard()

<: "DONE"
