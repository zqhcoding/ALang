#!al
# Guard: os.spawnProcess explicit environment/cwd and secret isolation.
import os
import sys
import path
import fs

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

if sys.platform == "windows" {
    print("SKIP os spawnProcess on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    scratch = os.mkTmpDir()
    out = scratch + "/proc.txt"
    os.setEnv("AL_PROC_SECRET", "do-not-leak")
    child = dir + "/spawn_process_child.al"
    res = os.popen("\"" + bin + "\" \"" + child + "\" \"" + out + "\" 2>&1")
    os.unsetEnv("AL_PROC_SECRET")
    assert(res.find("do-not-leak") < 0, "secret leaked: " + res)
    assert(res.find("ok") >= 0, "explicit env missing: " + res)
    cwd = fs.readFile(out)
    assert(cwd.find("/tmp") >= 0 || cwd.find("/private/tmp") >= 0, "cwd mismatch: " + cwd)
    print("PASS os spawnProcess")
}
