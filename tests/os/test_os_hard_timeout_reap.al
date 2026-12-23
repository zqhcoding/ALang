#!al
# Guard: a hard timeout terminates the run together with the managed child
# processes it started; none of them outlives the interpreter.
import fs
import os
import sys
import path
import time

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

if sys.platform == "windows" {
    print("SKIP os hard timeout reap on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    scratch = os.mkTmpDir()
    real = fs.realpath(scratch)
    pidFile = real + "/child_pid.txt"
    child = dir + "/reap_sleeper_child.al"
    rc = os.system("\"" + bin + "\" --allow-fs=\"" + real + "\" --allow-run --timeout-ms=1500 --timeout-hard \"" + child +
                   "\" \"" + pidFile + "\" >/dev/null 2>&1")
    assert(rc != 0, "the hard timeout must terminate the run: " + str(rc))
    childPid = int(fs.readFile(pidFile))
    # A reaped child may linger as a zombie for one scheduler tick.
    alive = true
    for i : range(10) {
        alive = false
        try {
            os.kill(childPid, 0)
            alive = true
        } catch e {
            alive = false
        }
        if !alive {
            break
        }
        time.sleep(0.1)
    }
    assert(!alive, "a child process outlived the hard timeout: pid " + str(childPid))
    fs.removeTree(scratch)
    print("PASS os hard timeout reaps children")
}
