import pty
import os
import fs
import sys
import time

# Regression test for setRawMode clearing ISIG.
# See lang/c/vm/vm.cc EnableRaw: c_lflag must clear ISIG (in addition to
# ICANON|ECHO) so Ctrl-C is delivered as the 0x03 byte to readRaw, not as
# SIGINT. Previously ISIG was left set, so Ctrl-C during an agent turn (raw
# mode on, no SIGINT handler installed) terminated the process instead of
# letting interrupt.Request() cancel the turn and return to the prompt.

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
    fail("AL_TEST_BIN env not set (run.sh must export AL_TEST_BIN)")
}

# Child script: enter raw mode, signal readiness, read one byte, report it.
childScript = "import os\n"
childScript = childScript + "function main() {\n"
childScript = childScript + "    setRawMode(true)\n"
childScript = childScript + "    <: \"READY\\n\"\n"
childScript = childScript + "    b = readRaw(1)\n"
childScript = childScript + "    setRawMode(false)\n"
childScript = childScript + "    if b == void {\n"
childScript = childScript + "        <: \"GOT:void\\n\"\n"
childScript = childScript + "    } else {\n"
childScript = childScript + "        <: \"GOT:\" + str(ord(b)) + \"\\n\"\n"
childScript = childScript + "    }\n"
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
childPath = tmpDir + "/_al_rawmode_ctrlc_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([alBinary, childPath], 30, 80)

# Wait for child to enter raw mode and signal READY.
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

# Send Ctrl-C byte. With ISIG cleared the child reads 0x03; with the bug
# (ISIG set) the kernel raises SIGINT and the child is killed before it
# can report, so no "GOT:3" is ever produced.
p.write(chr(3))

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
expect(output.contains("GOT:3"), "expected readRaw to return chr(3) after Ctrl-C, got: " + output)
expect(p.wait() == 0, "child should exit cleanly with code 0, got wait=" + str(p.wait()))
<: "PASS: Ctrl-C delivered as 0x03 under raw mode (ISIG cleared)"
