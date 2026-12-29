#!al
# Guard: os.spawnProcess explicit environment/cwd and secret isolation.
import fs
import os
import path
import sys

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

bin = SysExec()
dir = EntryDir()
scratch = os.mkTmpDir()
out = scratch + "/proc.txt"
if sys.platform == "windows" {
    out = "proc.txt"
}
os.setEnv("AL_PROC_SECRET", "do-not-leak")
child = dir + "/spawn_process_child.al"
res = os.popen("\"" + bin + "\" \"" + child + "\" \"" + out + "\" 2>&1")
os.unsetEnv("AL_PROC_SECRET")
assert(res.find("do-not-leak") < 0, "secret leaked: " + res)
assert(res.find("ok") >= 0, "explicit env missing: " + res)
if sys.platform == "windows" {
    # The file is relative to the working directory the option sets, so its
    # place under the temp directory proves the cwd; cmd prints the path in
    # its short form, which is not comparable.
    out = os.tmpDir() + "/proc.txt"
}
cwd = fs.readFile(out)
if sys.platform != "windows" {
    assert(cwd.find("/tmp") >= 0 || cwd.find("/private/tmp") >= 0, "cwd mismatch: " + cwd)
}
if sys.platform == "windows" {
    fs.removeFile(out)
}
fs.removeTree(scratch)
print("PASS os spawnProcess")
