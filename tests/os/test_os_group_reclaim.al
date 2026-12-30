#!al
# Guard: the wait endpoint of a governed run reclaims the whole managed
# group - a child's background descendant does not outlive the wait. An
# ordinary run keeps the legacy semantics: the descendant survives the wait
# and the caller reaps it (POSIX arm only; on Windows the job object ends
# the tree at the wait endpoint in both modes).
import fs
import os
import path
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])
spawner = dir + "/group_reclaim_spawner.al"
scratch = fs.realpath(os.mkTmpDir())
pidFile = scratch + "/sleeper_pid.txt"

function Alive(pid) {
    if sys.platform == "windows" {
        listing = os.popen(
            "powershell -NoProfile -Command \"(Get-CimInstance Win32_Process -Filter \\\"Name='ping.exe'\\\" | " +
            "Where-Object {$_.CommandLine -like '*-n 31*'}).Count\" 2>nul")
        return listing.trim() != "0"
    }
    try {
        os.kill(pid, 0)
        return true
    } catch e {
        return false
    }
}

function WaitGone(pid) {
    for i : range(30) {
        if !Alive(pid) {
            return true
        }
        time.sleep(0.1)
    }
    return false
}

# Governed run: the shell's background descendant dies with the group at the
# wait endpoint.
rc = os.system("\"" + bin + "\" --permission --allow-run=sh --allow-run=cmd \"" + spawner + "\" \"" + pidFile +
               "\" >" + (sys.platform == "windows" ? "nul" : "/dev/null") + " 2>&1")
assert(rc == 0, "the governed spawner failed; rc=" + str(rc))
if sys.platform == "windows" {
    assert(WaitGone(0), "the shell's background ping outlived the governed wait")
} else {
    childPid = int(fs.readFile(pidFile).trim())
    assert(childPid > 0, "the fixture did not record the descendant pid")
    assert(WaitGone(childPid), "the child's background descendant outlived the governed wait: pid " + str(childPid))
}

# Ordinary run (POSIX only): the descendant survives the wait and the caller
# reaps it - the group reclaim must not change ungoverned behavior.
if sys.platform != "windows" {
    if fs.exists(pidFile) {
        fs.removeFile(pidFile)
    }
    rc2 = os.system("\"" + bin + "\" \"" + spawner + "\" \"" + pidFile + "\" >/dev/null 2>&1")
    assert(rc2 == 0, "the ordinary spawner failed; rc=" + str(rc2))
    childPid2 = int(fs.readFile(pidFile).trim())
    assert(childPid2 > 0, "the fixture did not record the descendant pid")
    assert(Alive(childPid2), "an ordinary run must not reclaim the child's group: pid " + str(childPid2))
    os.kill(childPid2, 9)
    assert(WaitGone(childPid2), "the leftover descendant ignored SIGKILL: pid " + str(childPid2))
}
fs.removeTree(scratch)
print("PASS os wait endpoint reclaims the group")
