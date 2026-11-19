#!al
# Wall-clock budget contract: a soft budget (--timeout-ms) delivers one
# catchable BudgetExceededError (kind "time") that lets the script wrap up;
# a hard budget (--timeout-hard) terminates the process via the watchdog
# terminal (non-zero exit, no completion marker).
import fs
import os
import time
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# 1. Soft budget: the hot loop raises BudgetExceededError, the catch wraps up.
r = os.popen(%"{bin} --permission --timeout-ms=1500 {dir}/safety_child_hot_loop_catch.al 2>&1")
assert(r.find("caught kind=time") >= 0, %"soft budget must be catchable, got: {r}")
assert(r.find("WRAPPED-UP") >= 0, %"caught budget must allow wrap-up, got: {r}")

# 2. Uncaught soft budget: non-zero exit with the typed error header.
r = os.popen(%"{bin} --permission --timeout-ms=1500 {dir}/safety_child_hot_loop.al 2>&1")
assert(r.find("BudgetExceededError") >= 0, %"uncaught budget must render, got: {r}")

# 3. Hard budget: the watchdog terminal kills the process (non-zero exit).
p = os.spawn([bin, "--permission", "--timeout-ms=1000", "--timeout-hard", dir + "/safety_child_hot_loop.al"])
deadline = time.monotonicMs() + 30000
while !p.exited() {
  if time.monotonicMs() > deadline {
    assert(false, "hard budget run did not terminate in time")
  }
  time.sleep(0.02)
}
assert(p.exitCode() != 0, %"hard budget must terminate non-zero, got: {p.exitCode()}")

print("PASS safety timeout budget")
