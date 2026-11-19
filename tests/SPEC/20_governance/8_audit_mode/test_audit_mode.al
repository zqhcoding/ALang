#!al
# SPEC 20.8: audit mode records the structured violation line on stderr
# without denying the operation.
import fs
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

r = os.popen(%"{bin} --permission --permission-audit {dir}/audit_child.al 2>&1")
assert(r.find("[CAPABILITY-AUDIT]") >= 0, %"audit line missing, got: {r}")
assert(r.find("AUDIT-WROTE") >= 0, %"audit mode must not deny, got: {r}")
fs.removeFile("audit_out_tmp.txt")
<: "PASS: §20.8 audit mode"
