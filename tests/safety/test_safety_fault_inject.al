#!al
# Guard: explicit fault injection affects only matching calls/count and is
# reported as an environment fault event distinct from capability denial.
import os
import sys
import path
import fs

function SysExec() {
    return sys.executable
}

function EntryDir() {
    return path.dirName(sys.argv[0])
}

if sys.platform == "windows" {
    print("SKIP safety fault inject on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    child = dir + "/fault_child.al"
    scratch = os.mkTmpDir()
    target = scratch + "/fault.txt"
    rc = os.system("\"" + bin + "\" --fault-inject=\"fs.write:" + target + ":28:1\" \"" + child + "\" \"" +
                   target + "\" >/dev/null 2>&1")
    assert(rc == 0, "fault injection child failed: " + str(rc))
    assert(fs.readFile(target) == "second", "fault policy did not restore normal calls")
    out = os.popen("\"" + bin + "\" --event-fd=1 --fault-inject=\"fs.write:" + target + ":28:1\" \"" + child +
                   "\" \"" + target + "\" 2>/dev/null")
    assert(out.find("\"type\":\"fault_injected\"") >= 0, "fault event missing: " + out)
    print("PASS safety fault inject")
}
