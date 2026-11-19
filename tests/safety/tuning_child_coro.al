#!al
# Child fixture: spawn live coroutines past a runtime-lowered coroutine
# ceiling -- the spawn-site RuntimeError must fire with no --max-coroutines
# flag.
import capability
import time

assert(capability.setQuota("coroutines", 2) == void, "setQuota returns void")
assert(capability.quota("coroutines") == 2, "lowered coroutine ceiling is visible")

fns = []
for i : range(20) {
  fns.append(co function() {
    time.sleep(1)
  })
}
assert(false, "the lowered coroutine ceiling must fire at the spawn site")
