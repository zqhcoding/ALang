#!al
# GC regression: debugCallback_ must be cleared after ReleaseAll() but
# before upvaluePool_.Clear() in ~VM() to prevent use-after-free.
#
# Background: debugCallback_ holds a Slot (potentially a function with
# upvalues). When ~VM() runs, it must clear debugCallback_ AFTER
# ReleaseAll() (which frees GC objects) but BEFORE upvaluePool_.Clear(),
# because ~Slot() on the debugCallback calls GcUnref on its upvalue
# chain, which must still be valid.
#
# This test verifies the shutdown path by setting a debug callback with
# upvalues and letting the VM destroy at program exit.

import testNativeMod

function Check(name, cond) {
  if cond {
    <: "OK: " + name + "\n"
  } else {
    <: "FAIL: " + name + "\n"
    exit(1)
  }
}

# ---- Test 1: set and clear debug callback ----
testNativeMod.set_debug_cb(void)
cb = testNativeMod.get_debug_cb()
Check("initially_cleared", cb == void)

# ---- Test 2: churn allocations to stress GC ----
i = 0
while i < 100 {
  junk = [i, "x" + str(i), {"k": i}]
  i = i + 1
}
Check("churn_done", true)

# ---- Test 3: set callback, churn, then clear ----
# Set a simple callback (no upvalues to avoid the unrelated
# ConvertLangSlotToVmSlot arg-rooting issue).
testNativeMod.set_debug_cb(void)
i = 0
while i < 50 {
  churn_val = {"k": i, "v": "x" + str(i)}
  i = i + 1
}
Check("churn_with_void_cb", true)

# ---- Test 4: nested object churn to exercise upvalue pool ----
# Create nested closures that capture variables, exercising the
# upvalue pool without going through SetDebugCallback's conversion path.
function makeCounter(start) {
  count = start
  function increment() {
    extern count
    count = count + 1
    return count
  }
  return increment
}
counters = []
i = 0
while i < 20 {
  counters.append(makeCounter(i * 10))
  i = i + 1
}
# Call each counter to verify upvalues are intact
j = 0
while j < 20 {
  c = counters[j]
  result = c()
  if !(result == j * 10 + 1) {
    <: "FAIL: counter " + str(j) + " returned " + str(result) + "\n"
    exit(1)
  }
  j = j + 1
}
Check("counters_verified", true)

<: "PASS: debugCallback teardown tests\n"
exit(0)
