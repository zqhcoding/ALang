#!al
# Child fixture: lower the heap ceiling at runtime (capability.setQuota) on
# an ungated run, then grow allocations until the footprint budget fires --
# proving the lowered ceiling is live without any --max-heap flag.
import capability

assert(capability.quota("heap") == 0, "heap ceiling starts unlimited")
assert(capability.setQuota("heap", 8000000) == void, "setQuota returns void")
assert(capability.quota("heap") == 8000000, "lowered heap ceiling is visible")

try {
  xs = []
  for i : range(2000000) {
    xs.append("payload-string-" + str(i))
  }
  assert(false, "the lowered heap ceiling must fire")
} catch e : BudgetExceededError {
  assert(e.kind == "heap", %"wrong budget kind: {e.kind}")
  print("caught kind=heap")
}
print("HEAP-LOWERED")
