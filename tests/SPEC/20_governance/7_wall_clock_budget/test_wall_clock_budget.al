#!al
# SPEC 20.7: the wall-clock budget delivers one catchable
# BudgetExceededError (kind "time") on soft; hard terminates non-zero.
import os
import time
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --permission --timeout-ms=1500 {dir}/budget_child_catch.al 2>&1")
assert(r.find("caught kind=time") >= 0, %"soft budget must be catchable, got: {r}")

p = os.spawn([bin, "--permission", "--timeout-ms=1000", "--timeout-hard", dir + "/budget_child_loop.al"])
deadline = time.monotonicMs() + 30000
while !p.exited() {
  if time.monotonicMs() > deadline {
    assert(false, "hard budget run did not terminate in time")
  }
  time.sleep(0.02)
}
assert(p.exitCode() != 0, %"hard budget must terminate non-zero, got: {p.exitCode()}")
<: "PASS: §20.7 wall-clock budget"
