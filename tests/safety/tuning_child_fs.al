#!al
# Child fixture: lower the fs write-size quota at runtime (capability.setQuota)
# on an ungated run, then attempt an oversize single write -- the refusal must
# happen before any side effect.
import capability
import fs

assert(capability.setQuota("fs", 1000) == void, "setQuota returns void")
assert(capability.quota("fs") == 1000, "lowered fs ceiling is visible")

target = "tuning_fs_probe.txt"
try {
  fs.writeFile(target, "y".repeat(2000))
  assert(false, "the lowered fs write quota must refuse the write")
} catch e : BudgetExceededError {
  assert(e.kind == "fs", %"wrong budget kind: {e.kind}")
}
assert(!fs.exists(target), "the refused write must leave no file behind")
print("caught kind=fs")
print("FS-LOWERED")
