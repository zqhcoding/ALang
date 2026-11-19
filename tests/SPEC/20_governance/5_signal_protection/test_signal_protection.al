#!al
# SPEC 20.5: protected termination/forensics signals refuse enable/wait even
# with --allow-signal; ordinary signals need the capability.
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --agent {dir}/sig_child.al 2>&1")
assert(r.find("CapabilityError") >= 0, %"gated enable must deny, got: {r}")
r = os.popen(%"{bin} --agent --allow-signal {dir}/sig_child.al 2>&1")
assert(r.find("ENABLED") >= 0, %"allow-signal must grant ordinary signals, got: {r}")
for name : ["SIGTERM", "SIGINT", "SIGUSR2"] {
  r = os.popen(%"{bin} --agent --allow-signal {dir}/sig_child_protected.al {name} 2>&1")
  assert(r.find("protected") >= 0, %"{name} must be protected, got: {r}")
}
<: "PASS: §20.5 signal protection"
