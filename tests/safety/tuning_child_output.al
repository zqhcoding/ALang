#!al
# Child fixture: lower the output quota at runtime (capability.setQuota) on
# an ungated run, then flood stdout until the budget error fires.
import capability

assert(capability.setQuota("output", 300) == void, "setQuota returns void")
assert(capability.quota("output") == 300, "lowered output ceiling is visible")

try {
  for i : range(100) {
    print("y".repeat(100))
  }
  assert(false, "the lowered output quota must fire")
} catch e : BudgetExceededError {
  assert(e.kind == "output", %"wrong budget kind: {e.kind}")
  print("caught kind=output")
}
print("OUTPUT-LOWERED")
