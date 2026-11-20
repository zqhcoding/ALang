#!al
# Exit hardening contract (gated mode): exit() is the host's termination
# handle -- script catch blocks cannot intercept it (the exit code is
# preserved and finally pads still run); a hanging exit handler is cut off
# by the gated-mode wall-clock cap instead of hanging the exit path.
import os
import time
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

# 1. Ungated: SystemExit is catchable (cleanup-then-continue contract).
r = os.popen(%"{bin} {dir}/safety_child_exit_catch.al")
assert(r.find("CAUGHT-EXIT") >= 0, %"ungated SystemExit must be catchable, got: {r}")

# 2. Gated: exit() cannot be intercepted; the exit code is preserved.
p = os.spawn([bin, "--permission", dir + "/safety_child_exit_catch.al"])
deadline = time.monotonicMs() + 15000
while !p.exited() {
  if time.monotonicMs() > deadline {
    assert(false, "gated exit run did not terminate in time")
  }
  time.sleep(0.01)
}
assert(p.exitCode() == 3, %"gated exit must preserve the exit code, got: {p.exitCode()}")

# 3. Gated: finally pads still run on the uncatchable unwind.
r = os.popen(%"{bin} --permission {dir}/safety_child_exit_finally.al")
assert(r.find("finally-ran") >= 0, %"gated exit must run finally pads, got: {r}")

# 4. Gated: a hanging exit handler is cut off by the wall-clock cap (the
# uniform toggle behavior denies handlers under the gate; the explicit
# --allow-exit-handler grant restores them).
start = time.monotonicMs()
p = os.spawn([bin, "--permission", "--allow-exit-handler", dir + "/safety_child_exit_handler.al"])
deadline = start + 30000
while !p.exited() {
  if time.monotonicMs() > deadline {
    assert(false, "hanging exit handler was not cut off in time")
  }
  time.sleep(0.02)
}
elapsed = time.monotonicMs() - start
assert(p.exitCode() == 0, %"handler cutoff must not change the exit code, got: {p.exitCode()}")
assert(elapsed < 20000, %"handler cutoff must be bounded, took: {elapsed}ms")

print("PASS safety exit hardening")
