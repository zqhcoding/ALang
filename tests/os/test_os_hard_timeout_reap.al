#!al
# Guard: a hard timeout terminates the run together with the managed child
# processes it started; none of them outlives the interpreter.
import fs
import os
import path
import sys
import time

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

# True while the process still exists: a signal-0 probe on POSIX, the
# process list on Windows.
function Alive(pid) {
    if sys.platform == "windows" {
        listing = os.popen("tasklist /FI \"PID eq " + str(pid) + "\" /NH 2>nul")
        return listing.find(str(pid)) >= 0
    }
    try {
        os.kill(pid, 0)
        return true
    } catch e {
        return false
    }
}

bin = SysExec()
dir = EntryDir()
scratch = os.mkTmpDir()
real = fs.realpath(scratch)
pidFile = real + "/child_pid.txt"
child = dir + "/reap_sleeper_child.al"
nullDevice = "/dev/null"
if sys.platform == "windows" {
    nullDevice = "nul"
}
rc = os.system("\"" + bin + "\" --allow-fs=\"" + real + "\" --allow-run --timeout-ms=1500 --timeout-hard \"" + child +
               "\" \"" + pidFile + "\" >" + nullDevice + " 2>&1")
assert(rc != 0, "the hard timeout must terminate the run: " + str(rc))
childPid = int(fs.readFile(pidFile).trim())
assert(childPid > 0, "the fixture did not record its child pid")
# A reaped child may linger as a zombie for one scheduler tick.
alive = true
for i : range(30) {
    if !Alive(childPid) {
        alive = false
        break
    }
    time.sleep(0.1)
}
assert(!alive, "a child process outlived the hard timeout: pid " + str(childPid))
fs.removeTree(scratch)
print("PASS os hard timeout reaps children")
