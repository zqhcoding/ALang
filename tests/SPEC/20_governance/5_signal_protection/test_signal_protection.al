#!al
# protected termination/forensics signals refuse enable/wait even
# with --allow-signal; ordinary signals need the capability.
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --permission {dir}/sig_child.al 2>&1")
assert(r.find("CapabilityError") >= 0, %"gated enable must deny, got: {r}")
r = os.popen(%"{bin} --permission --allow-signal {dir}/sig_child.al 2>&1")
assert(r.find("ENABLED") >= 0, %"allow-signal must grant ordinary signals, got: {r}")
for name : ["SIGTERM", "SIGINT"] {
  r = os.popen(%"{bin} --permission --allow-signal {dir}/sig_child_protected.al {name} 2>&1")
  assert(r.find("CapabilityError") >= 0, %"{name} must be protected, got: {r}")
}
# The runtime-reserved signals (USR1 stack capture, USR2 external dump) are
# refused before the gate sees them: ValueError, never a granted enable,
# even with --allow-signal.
for name : ["SIGUSR1", "SIGUSR2"] {
  r = os.popen(%"{bin} --permission --allow-signal {dir}/sig_child_protected.al {name} 2>&1")
  assert(r.find("ValueError") >= 0, %"{name} must be runtime-reserved, got: {r}")
  assert(r.find("CapabilityError") < 0, %"{name} must not surface as a gate denial, got: {r}")
}
<: "PASS: signal protection"
