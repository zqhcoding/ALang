#!al
# Guard: a hard timeout reclaims the child processes of a sandboxed run. The
# sandbox profile has to let the runtime signal its own children, otherwise
# the children would outlive the run.
import os
import sys
import path
import fs
import time

function SysExec() {
    return sys.executable
}

function EntryDir() {
    return path.dirName(sys.argv[0])
}

if sys.platform == "darwin" {
    bin = SysExec()
    dir = EntryDir()
    scratch = os.mkTmpDir()
    real = fs.realpath(scratch)
    policyPath = scratch + "/policy.json"
    fs.writeFile(policyPath,
                 "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real +
                 "\"],\"deny\":[]},\"net\":\"none\",\"exec\":[\"/bin/sleep\"]}")
    pidFile = real + "/child_pid.txt"
    rc = os.system("\"" + bin + "\" --allow-fs=\"" + real + "\" --allow-run --sandbox-os=\"" + policyPath +
                   "\" --timeout-ms=3000 --timeout-hard \"" + dir + "/sandbox_sleeper_child.al\" \"" + pidFile +
                   "\" >/dev/null 2>&1")
    assert(rc != 0, "the hard timeout must terminate the sandboxed run: " + str(rc))
    childPid = int(fs.readFile(pidFile))
    assert(childPid > 1, "the sandboxed sleeper did not record its child pid")
    alive = true
    for i : range(10) {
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
    assert(!alive, "a child process outlived the sandboxed run: pid " + str(childPid))
    fs.removeTree(scratch)
    print("PASS safety sandbox reap")
} else {
    print("SKIP safety sandbox reap on this platform")
}
