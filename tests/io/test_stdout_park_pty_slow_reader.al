# BUG REPRO: a coroutine parked on a FULL stdout buffer (pty) was not
# reliably resumed -- the kqueue/epoll write event on the pty slave is not
# dependable on every platform, so a slow reader could wedge the writer
# forever (observed: two identical runs, one completes, one hangs with the
# VM watchdog reporting a stale timer).
#
# Scenario: this test spawns a CHILD freeloop process on a pty; the child
# writes 300 KB to the pty. The parent (this process, the pty master)
# deliberately does NOT read for 3 seconds, so the pty buffer fills and the
# child's cooperative stdout writer parks mid-string. The parent then reads
# to EOF; the child must resume and complete (exit 0 + final marker).
#
# Fix under test: the stdout park arms a 50 ms safety-net timer that
# re-kicks the parked writer, so completion no longer depends on the
# write-event notification.
#
# Self-contained: stdlib only (pty/time/fs).

import pty
import time
import fs
import os
import sys

PASS = 0
FAIL = 0

function check(name, cond) {
    extern PASS
    extern FAIL
    if cond {
        PASS = PASS + 1
        <: "  PASS: " + name + "\n"
    } else {
        FAIL = FAIL + 1
        <: "  FAIL: " + name + "\n"
    }
}

tmpBase = os.getEnv("TMPDIR", void)
if tmpBase == void { tmpBase = os.getEnv("TEMP", void) }
if tmpBase == void { tmpBase = "/tmp" }
childPath = tmpBase + "/al_park_child.al"
exitPath = tmpBase + "/al_park_child_exit.txt"
childSrc = ""
for i : range(13000) {
    line = ""
    for j : range(76) { line = line + "X" }
    childSrc = childSrc + "<: \"" + line + "\"\n"
}
childSrc = childSrc + "<: \"CHILD-DONE\\n\"\n"
fs.writeFile(childPath, childSrc)

if fs.exists(exitPath) { fs.removeFile(exitPath) }
alBin = os.getEnv("AL_TEST_BIN")
if alBin == void { alBin = sys.executable }

# POSIX keeps the sh wrapper: the shell holds the pty slave a little longer
# than the child, which keeps the tail bytes readable after the child exits.
# Windows has no sh: spawn the child directly and get the exit code from
# pty.wait() instead of the exit-code side file.
onWindows = sys.platform == "windows"
if onWindows {
    p = pty.spawn([alBin, childPath], 24, 80)
} else {
    p = pty.spawn(["sh", "-c", %"'{alBin}' {childPath}; echo $? > {exitPath}"], 24, 80)
}
<: "parking (not reading the pty) for 3s...\n"
time.sleep(3.0)
<: "reading to EOF...\n"

total = ""
deadline = time.timeMs() + 45000
childDone = false
childExit = -1
if onWindows {
    # Drain tightly and watch poll(); output still queued when the child
    # (last slave holder) exits is discarded, so never fall behind.
    while time.timeMs() < deadline {
        # poll(): true = alive, false = exited (same polarity everywhere).
        if !p.poll() {
            childDone = true
            break
        }
        c = p.read(2000)
        if c == "" { time.sleep(0.02) }
    }
    if childDone {
        childExit = str(p.wait())
    } else {
        # Timed out: reap the wedge explicitly so the failure is reported
        # instead of a blocking wait() hitting the runner timeout.
        p.kill()
        childExit = "-1"
    }
} else {
    while time.timeMs() < deadline {
        if fs.exists(exitPath) {
            code = fs.readFile(exitPath).trim()
            if code != "" {
                childDone = true
                grace = time.timeMs() + 1500
                while time.timeMs() < grace {
                    c = p.read(500)
                    if c != "" { total = total + c }
                }
                break
            }
        }
        # Burst-read with gaps: the pty buffer repeatedly fills while nobody
        # reads, exercising the parked-writer wake-up over and over.
        burst = time.timeMs() + 200
        while time.timeMs() < burst {
            c = p.read(200)
            if c != "" { total = total + c }
        }
        time.sleep(0.3)
    }
    p.wait()
    if fs.exists(exitPath) { childExit = fs.readFile(exitPath).trim() }
}

check("child completed despite the stalled reader", childDone && childExit == "0")
check("child output arrived in full (final marker)", total.contains("CHILD-DONE"))
p.close()

<: %"
{str(PASS)} passed, {str(FAIL)} failed\n"
if FAIL > 0 {
    <: "FAIL\n"
    exit(1)
}
<: "PASS\n"
