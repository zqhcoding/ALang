#!al
# GC regression: TempRootGuard must clean up temp roots on exception.
#
# Background: Intrinsics that build containers (list/set/dict literals)
# GcNew an Object, register it as a temporary GC root, then allocate
# the inner container (Array/Dict/Set). If the second GcNew triggers
# Collect and the first object isn't temp-rooted, it gets swept.
#
# The old code used manual AddTempRoot/RemoveTempRoot, which leaks the
# root if an exception is thrown between them. The fix uses an RAII
# TempRootGuard that always removes the root in its destructor, even
# during stack unwinding.
#
# This test exercises the list/set/dict intrinsic construction paths
# under ALANG_GC_THRESHOLD=1 (every allocation triggers Collect) and
# also triggers exceptions to exercise the RAII cleanup path.

function Check(name, cond) {
  if cond {
    <: "OK: " + name + "\n"
  } else {
    <: "FAIL: " + name + "\n"
    exit(1)
  }
}

function Churn(n) {
  junk = []
  for i : range(n) {
    junk.append({})
  }
}

# ---- Test 1: list literal construction under GC pressure ----
i = 0
while i < 300 {
  a = [1, 2, 3, "x", "y"]
  b = [i, i * 2, "s" + str(i)]
  Check("list_" + str(i), len(a) == 5 && a[2] == 3 && b[1] == i * 2)
  i = i + 1
}

# ---- Test 2: set literal construction under GC pressure ----
i = 0
while i < 300 {
  s = {1, 2, 3, 4, 5}
  s2 = {i, "k", i}
  Check("set_" + str(i), len(s) == 5 && len(s2) == 2)
  i = i + 1
}

# ---- Test 3: dict literal construction under GC pressure ----
i = 0
while i < 300 {
  d = {"a": 1, "b": "two", "c": i}
  Check("dict_" + str(i), d["a"] == 1 && d["b"] == "two" && d["c"] == i)
  i = i + 1
}

# ---- Test 4: exception during container churn ----
# Throw exceptions between container constructions. The RAII guard
# must clean up any temp roots registered during the failed construction.
i = 0
ok = true
while i < 100 {
  try {
    lst = [1, 2, 3]
    throw "churn_err_" + str(i)
    ok = false
  } catch e {
    if !(e == "churn_err_" + str(i)) {
      ok = false
    }
  }
  # Allocate after catch — if temp root leaked, GC would crash
  Churn(10)
  i = i + 1
}
if !ok {
  <: "FAIL: exception churn corrupted state\n"
  exit(1)
}
<: "OK: exception + container churn survived 100 iterations\n"

# ---- Test 5: exception in nested container construction ----
i = 0
while i < 100 {
  try {
    d = {"k": [1, 2, {"nested": i}]}
    throw "nested_err"
  } catch e {
    Churn(5)
  }
  i = i + 1
}
<: "OK: nested container + exception survived 100 iterations\n"

<: "PASS: tempRoot exception safety tests\n"
exit(0)
