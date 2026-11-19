#!al
# SPEC 20.2: the --agent bundle enables the gate and denies spawn/eval; a
# single --allow flag overrides the bundle item.
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --agent {dir}/agent_child_eval.al 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("'eval'") >= 0, %"agent must deny eval, got: {r}")
r = os.popen(%"{bin} --agent --allow-eval {dir}/agent_child_eval.al 2>&1")
assert(r.find("2") >= 0, %"allow-eval must override the bundle, got: {r}")
<: "PASS: §20.2 agent bundle"
