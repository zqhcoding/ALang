#!al
# --no-eval solo gate: the dynamic-evaluation surface is denied while the
# resource doors (fs/net/env/spawn) stay open -- killing eval must not
# silently adopt the full deny-by-default behavior.
import fs
import os
import safety_test_util

bin = safety_test_util.SysExec()
dir = safety_test_util.EntryDir()

r = os.popen(%"{bin} --no-eval {dir}/safety_child_eval.al 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("'eval'") >= 0, %"no-eval must deny eval, got: {r}")

r = os.popen(%"{bin} --no-eval {dir}/safety_child_fs_write.al 2>&1")
assert(r.find("WROTE") >= 0, %"no-eval must keep fs open, got: {r}")

fs.removeFile("safety_out_tmp.txt")
print("PASS safety no-eval solo gate")
