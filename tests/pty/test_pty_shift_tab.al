import pty
import os
import fs
import sys
import time

# Regression test for Shift+Tab on the console-records input path.
# DrainConsoleRecords (lang/c/vm/vm.cc) translates character-less key events
# into the escape sequences a real terminal emits. The table historically
# covered arrows/Home/End/PgUp/PgDn/Ins/Del but NOT VK_TAB, so Shift+Tab
# (a character-less VK_TAB key event with SHIFT_PRESSED) was silently
# dropped and BackTab never reached readRaw. Plain Tab normally arrives as
# a '\t' character event and never hits the table.
#
# Best-effort end-to-end coverage: under ConPTY the pseudo-console parser
# may hand unrecognized VT sequences through the pipe instead of synthesizing
# records; either delivery path must produce ESC[Z bytes to readRaw.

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

# Child script: enter raw mode, signal readiness, report the first three
# raw bytes as comma-separated decimal char codes.
childScript = "import os\n"
childScript = childScript + "function main() {\n"
childScript = childScript + "    setRawMode(true)\n"
childScript = childScript + "    <: \"READY\\n\"\n"
childScript = childScript + "    acc = \"\"\n"
childScript = childScript + "    i = 0\n"
childScript = childScript + "    while i < 3 {\n"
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
childPath = tmpDir + "/_al_shift_tab_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([alBinary, childPath], 30, 80)

# Wait for the child to park on readRaw in raw mode.
deadline = time.timeMs() + 3000
ready = false
while time.timeMs() < deadline {
    chunk = p.read(100)
    if chunk.contains("READY") {
        ready = true
        break
    }
    if not p.poll() {
        break
    }
    time.sleep(0.01)
}
if not ready {
    fs.removeFile(childPath)
    fail("child did not signal READY (raw mode setup failed)")
}

# Send Shift+Tab as a terminal would: ESC [ Z.
p.write(chr(27) + "[Z")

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
fs.removeFile(childPath)
expect(output.contains("GOT:27,91,90"), "expected Shift+Tab as ESC [ Z (27,91,90), got: " + output)
expect(p.wait() == 0, "child should exit cleanly with code 0, got wait=" + str(p.wait()))
<: "PASS: Shift+Tab delivered as ESC [ Z through raw-mode input"
