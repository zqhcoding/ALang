import pty
import os
import fs
import sys
import time

# Windows-only regression test (ConPTY stdin starvation under coroutines).
# The RunAndBlock scheduling quirk this guards against is specific to the
# Windows console input watcher; POSIX uses poll on the tty fd directly.
if sys.platform != "windows" {
    <: "SKIP: Windows-only test (ConPTY stdin starvation)"
    exit(0)
}

# Regression test for stdin starvation under continuous coroutine activity.
#
# RunAndBlock's scheduling pump has two paths: when any coroutine executes
# instructions during a round (totalInsts > 0) it only processes posts and
# expired timers, leaving fd/stdin delivery to the fully-stalled RunEventLoop
# path that runs exclusively when ALL coroutines are waiting. A coroutine
# whose timer keeps re-expiring (time.sleep(0) in a loop) therefore keeps
# every round "active" forever - the fully-stalled path never runs, the stdin
# watcher callback never fires, and a concurrent reader blocks on readRaw
# indefinitely even though its keypresses arrived.
#
# The starvation guard in RunAndBlock time-gates a non-blocking PollStdinOnce
# (50 ms spacing, armed only while a stdin reader waits) so delivery resumes
# under sustained activity. This test reproduces the exact pattern: a spinner
# coroutine sleeping(0) spins while the main coroutine reads keys under pty.
#
# Validity: verified against the pre-guard runtime - the arrow key times out
# (GOT empty) without the guard and is delivered promptly with it.

function fail(msg) {
    <: "FAIL: " + msg
    exit(1)
}
function expect(cond, msg) {
    if not cond {
        fail(msg)
    }
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    fail("AL_TEST_BIN env not set (run.ps1 must set AL_TEST_BIN)")
}

childScript = "import os\n"
childScript = childScript + "import time\n"
childScript = childScript + "\n"
childScript = childScript + "# Shared dict: plain module vars are copied into coroutine scope.\n"
childScript = childScript + "st = {\"n\": 0}\n"
childScript = childScript + "\n"
childScript = childScript + "function Busy() {\n"
childScript = childScript + "    while true {\n"
childScript = childScript + "        st[\"n\"] = st[\"n\"] + 1\n"
childScript = childScript + "        time.sleep(0)\n"
childScript = childScript + "    }\n"
childScript = childScript + "}\n"
childScript = childScript + "\n"
childScript = childScript + "function main() {\n"
childScript = childScript + "    setRawMode(true)\n"
childScript = childScript + "    <: \"READY\\n\"\n"
childScript = childScript + "    co Busy()\n"
childScript = childScript + "    <: \"BUSY\\n\"\n"
childScript = childScript + "    # Read generously: ConPTY may interleave its own mode-sync\n"
childScript = childScript + "    # sequences (e.g. ESC[?1003;1006l) around real key events.\n"
childScript = childScript + "    acc = \"\"\n"
childScript = childScript + "    i = 0\n"
childScript = childScript + "    while i < 24 {\n"
childScript = childScript + "        if acc.contains(\"27,91,65\") { break }\n"
childScript = childScript + "        b = readRaw(1)\n"
childScript = childScript + "        if b == void { break }\n"
childScript = childScript + "        if acc.len > 0 { acc = acc + \",\" }\n"
childScript = childScript + "        acc = acc + str(ord(b))\n"
childScript = childScript + "        i = i + 1\n"
childScript = childScript + "    }\n"
childScript = childScript + "    <: \"GOT:\" + acc + \"\\n\"\n"
childScript = childScript + "    setRawMode(false)\n"
childScript = childScript + "    exit(0)\n"
childScript = childScript + "}\n"
childScript = childScript + "main()\n"

tmpDir = os.getEnv("TMPDIR")
if tmpDir == void || tmpDir.len == 0 {
    tmpDir = os.getEnv("TEMP")
}
if tmpDir == void || tmpDir.len == 0 {
    tmpDir = os.getEnv("TMP")
}
if tmpDir == void || tmpDir.len == 0 {
    if sys.platform == "windows" {
        fail("no temporary directory configured: TMPDIR, TEMP, and TMP are unset")
    }
    tmpDir = "/tmp"
}
childPath = tmpDir + "/_al_stdin_starvation_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([alBinary, childPath], 30, 80)

# Wait until the busy spinner is running alongside the parked reader.
deadline = time.timeMs() + 3000
busy = false
while time.timeMs() < deadline {
    chunk = p.read(100)
    if chunk.contains("BUSY") {
        busy = true
        break
    }
    if not p.poll() {
        break
    }
    time.sleep(0.01)
}
if not busy {
    fail("child did not reach BUSY state")
}

# Let the starvation window establish: sustained activity with the reader
# parked. Under the pre-guard runtime a key written here is lost forever.
time.sleep(0.4)

p.write(chr(27) + "[A")

output = ""
deadline = time.timeMs() + 3000
while time.timeMs() < deadline {
    chunk = p.read(100)
    output = output + chunk
    if output.contains("GOT:") {
        break
    }
    if not p.poll() {
        break
    }
    time.sleep(0.01)
}
# ConPTY may interleave its own mode/DA sequences around real key events;
# the invariant under test is that ESC[A reaches readRaw at all.
expect(output.contains("27,91,65"), "expected Up arrow ESC [ A despite busy spinner, got: " + output)
expect(p.wait() == 0, "child should exit cleanly with code 0, got wait=" + str(p.wait()))
# Remove the script only after wait(): the child holds its script handle
# until exit, and Windows refuses to delete an open file.
fs.removeFile(childPath)
<: "PASS: stdin delivered while a sleep(0) spinner keeps rounds active"
