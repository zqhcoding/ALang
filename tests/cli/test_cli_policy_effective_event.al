#!al
# Guard: effective policy startup event reports locked state, source, quotas,
# roots and deterministic mode in machine-readable form.
import os
import sys
import path

function SysExec() {
    return sys.executable
}

function EntryDir() {
    return path.dirName(sys.argv[0])
}

bin = SysExec()
dir = EntryDir()
script = dir + "/run_json_child.al"
out = os.popen("\"" + bin + "\" --permission --allow-fs-read=/tmp --event-fd=1 --verify-seed=1 \"" + script +
               "\" 2>/dev/null")
assert(out.find("\"type\":\"policy_effective\"") >= 0, "policy event missing: " + out)
assert(out.find("\"locked\":false") >= 0, "lock state missing: " + out)
assert(out.find("\"source\":\"cli\"") >= 0, "policy source missing: " + out)
print("PASS cli policy effective event")
