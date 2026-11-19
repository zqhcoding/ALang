#!al
# SPEC 20.4: --no-eval denies only the dynamic-evaluation surface; the
# resource doors stay open.
import fs
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --no-eval {dir}/solo_child_eval.al 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("'eval'") >= 0, %"no-eval must deny eval, got: {r}")
r = os.popen(%"{bin} --no-eval {dir}/solo_child_fs.al 2>&1")
assert(r.find("WROTE") >= 0, %"no-eval must keep fs open, got: {r}")
fs.removeFile("solo_out_tmp.txt")
<: "PASS: §20.4 no-eval solo gate"
