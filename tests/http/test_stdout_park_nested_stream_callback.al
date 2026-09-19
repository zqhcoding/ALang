# BUG REPRO: a nested stdout write - a callback running inside a native
# call, e.g. an http.post streaming chunk callback - used to spin forever
# waiting for stdout ownership when the owning coroutine was parked on a
# full output buffer. The parked owner can only resume through an
# event-loop pass plus actually running its coroutine, and both live on
# the very VM thread the nested spin is blocking, so the process wedges
# (VM watchdog: stale timer, no progress, abort).
#
# Scenario: this test spawns a CHILD al process on a pty. The child runs
# a writer coroutine that floods stdout until the pty buffer fills (the
# parent deliberately does not read for the first stretch), so the writer
# parks holding stdout ownership. The child then issues an http.post
# against an in-process mock server whose streaming chunk callback writes
# to stdout - a nested write competing with the parked owner. The parent
# then starts reading; the nested wait must pump the event loop and
# advance the woken owner so the callback's marker and the child's final
# marker both arrive, and the child must exit cleanly.
#
# Fix under test: the nested stdout-ownership wait drives the event loop
# and resumes the woken owner coroutine instead of spinning idle.
#
# Self-contained: stdlib only (http/time/pty/fs/os).

import http
import time
import fs
import os
import pty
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

q = chr(34)
nl = chr(10)

tmpDir = os.getEnv("TMPDIR", void)
if tmpDir == void { tmpDir = os.getEnv("TEMP", void) }
if tmpDir == void { tmpDir = "/tmp" }
childPath = tmpDir + "/al_park_nested_child.al"
exitPath = tmpDir + "/al_park_nested_child_exit.txt"

# Child source is assembled with chr(34) quotes because the parent's own
# string literals cannot escape double quotes. The child: an in-process
# mock http server (streaming response), a writer coroutine flooding
# stdout (parks on the full pty buffer while the parent does not read),
# and an http.post whose chunk callback performs the nested stdout write.
childSrc = "import http" + nl
childSrc = childSrc + "import time" + nl
childSrc = childSrc + "function Handle(req) {" + nl
childSrc = childSrc + "    return { " + q + "stream" + q + ": true, " + q + "contentType" + q + ": " + q + "text/plain" + q + " }" + nl
childSrc = childSrc + "}" + nl
childSrc = childSrc + "function Serve() {" + nl
childSrc = childSrc + "    http.serve(" + q + "127.0.0.1" + q + ", 19017, Handle)" + nl
childSrc = childSrc + "}" + nl
childSrc = childSrc + "co Serve()" + nl
childSrc = childSrc + "time.sleep(0.2)" + nl
childSrc = childSrc + "running = true" + nl
childSrc = childSrc + "function Writer() {" + nl
childSrc = childSrc + "    extern running" + nl
childSrc = childSrc + "    line = " + q + q + nl
childSrc = childSrc + "    for j : range(76) { line = line + " + q + "X" + q + " }" + nl
childSrc = childSrc + "    line = line + chr(10)" + nl
childSrc = childSrc + "    while running {" + nl
childSrc = childSrc + "        <: line" + nl
childSrc = childSrc + "    }" + nl
childSrc = childSrc + "}" + nl
childSrc = childSrc + "co Writer()" + nl
childSrc = childSrc + "time.sleep(0.8)" + nl
childSrc = childSrc + "function Cb(chunk) {" + nl
childSrc = childSrc + "    <: " + q + "NESTED-OK" + q + " + chr(10)" + nl
childSrc = childSrc + "    running = false" + nl
childSrc = childSrc + "    return true" + nl
childSrc = childSrc + "}" + nl
childSrc = childSrc + "function Fetch() {" + nl
childSrc = childSrc + "    return http.post(" + q + "http://127.0.0.1:19017/s" + q + ", " + q + "x" + q + ", {}, Cb)" + nl
childSrc = childSrc + "}" + nl
childSrc = childSrc + "f = co Fetch()" + nl
childSrc = childSrc + "time.sleep(0.3)" + nl
childSrc = childSrc + "http.streamWrite(" + q + "first" + q + ")" + nl
childSrc = childSrc + "time.sleep(0.5)" + nl
childSrc = childSrc + "http.streamEnd()" + nl
childSrc = childSrc + "r = f.result" + nl
childSrc = childSrc + "<: " + q + "CHILD-DONE" + q + " + chr(10)" + nl

fs.writeFile(childPath, childSrc)
alBin = os.getEnv("AL_TEST_BIN")
if alBin == void { alBin = sys.executable }
if fs.exists(exitPath) { fs.removeFile(exitPath) }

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

# Deliberately do NOT read for 1.5s: the child's writer fills the pty
# buffer and parks holding stdout ownership, and the chunk callback's
# nested stdout write lands inside this window. Without the fix the child
# wedges right here; with the fix the nested wait blocks on the event
# loop until the parent starts reading.
<: "parking (not reading the pty) for 1.5s...\n"
time.sleep(1.5)
<: "reading (slowly) for markers...\n"

total = ""
deadline = time.timeMs() + 20000
childDone = false
if onWindows {
    # Windows: drain tightly and watch poll(); output still queued when the
    # child (last slave holder) exits is discarded, so never fall behind.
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
        c = p.read(300)
        if c != "" { total = total + c }
        time.sleep(0.15)
    }
    p.wait()
    childExit = "-1"
    if fs.exists(exitPath) { childExit = fs.readFile(exitPath).trim() }
}
sawNested = total.contains("NESTED-OK")
sawDone = total.contains("CHILD-DONE")
check("nested callback marker arrived (deadlock broken)", sawNested)
check("child completed cleanly (final marker + exit 0)", sawDone && childDone && childExit == "0")
p.close()

<: %"\n{str(PASS)} passed, {str(FAIL)} failed\n"
if FAIL > 0 {
    <: "FAIL\n"
    exit(1)
}
<: "PASS\n"
