#!al
# The gate's default-deny behavior: --permission denies every capability
# except native module imports, and the agent recipe
# (--permission --timeout-ms=600000 --timeout-hard) reproduces the removed
# --agent bundle exactly through composition. Explicit --allow-* flags
# compose on top.
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --permission {dir}/agent_child_eval.al 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("'eval'") >= 0, %"the gate must deny eval by default, got: {r}")
r = os.popen(%"{bin} --permission --allow-eval {dir}/agent_child_eval.al 2>&1")
assert(r.find("2") >= 0, %"allow-eval must grant eval, got: {r}")
r = os.popen(%"{bin} --permission --timeout-ms=600000 --timeout-hard {dir}/agent_child_eval.al 2>&1")
assert(r.find("CapabilityError") >= 0, %"the agent recipe must deny eval, got: {r}")
<: "PASS: default deny"
