#!al
# Sandbox orchestration fails closed: a missing or unparsable policy file
# aborts startup before the script runs.
import os
import fs
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()
child = dir + "/sandbox_child.al"

missing = os.system(%"{bin} --sandbox-os=/tmp/alang_no_such_policy.json {child} >/dev/null 2>&1")
assert(missing != 0, "missing sandbox policy must fail closed")

scratch = os.mkTmpDir()
badPath = scratch + "/bad.json"
bad = os.system(%"{bin} --sandbox-os={badPath} {child} >/dev/null 2>&1")
assert(bad != 0, "unparsable sandbox policy must fail closed")

fs.removeTree(scratch)
<: "PASS: verification sandbox fail closed"
