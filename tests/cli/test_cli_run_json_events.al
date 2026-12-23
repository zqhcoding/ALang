#!al
# Guard: al run --json emits versioned structured events on the dedicated
# channel while preserving the legacy top-level envelope fields.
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
child = dir + "/run_json_child.al"
stderrDiscard = sys.platform == "windows" ? " 2>NUL" : " 2>/dev/null"
out = os.popen("\"" + bin + "\" run --json --permission \"" + child + "\"" + stderrDiscard)
assert(out.find("\"eventSchemaVersion\":1") >= 0, "missing schema version: " + out)
assert(out.find("\"type\":\"policy_effective\"") >= 0, "missing policy_effective event: " + out)
assert(out.find("\"type\":\"capability_denied\"") >= 0, "missing capability_denied event: " + out)
assert(out.find("\"type\":\"uncaught_exception\"") >= 0, "missing uncaught_exception event: " + out)
assert(out.find("\"exitCode\":1") >= 0, "exit code field changed: " + out)
assert(out.find("\"capability\":\"fs.read\"") >= 0, "resource fields missing: " + out)
print("PASS cli run json events")
