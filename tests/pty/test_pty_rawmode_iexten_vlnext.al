import pty
import os
import fs
import sys
import time

# POSIX-only regression test (termios raw mode).
# Windows console mode has no VLNEXT/literal-next mechanism, so the line
# discipline defect guarded here cannot occur there.
if sys.platform == "windows" {
    <: "SKIP: POSIX-only test (termios IEXTEN line-discipline flags)"
    exit(0)
}

# Regression test for setRawMode clearing IEXTEN.
# See lang/c/vm/vm.cc EnableRaw: c_lflag must clear IEXTEN (in addition to
# ICANON|ECHO|ISIG) so raw-mode readers get every byte the keyboard sent.
# With IEXTEN still on, the line discipline consumes ^V (0x16, VLNEXT) -
# swallowing the byte AND arming literal-next so the FOLLOWING byte is
# delivered as-is - and ^O (0x0f, VDISCARD) toggles output discard. Downstream
# effect: Ctrl+V never reaches a POSIX TUI application (paste-by-keyboard
# dead) and the bytes are unrecoverable at any readRaw/readLine layer.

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

# Child script: enter raw mode, signal readiness, read two bytes and report
# each one's ordinal. With the bug the first read returns the byte AFTER the
# swallowed ^V, so GOT:22 is never produced.
childScript = "import os\n"
childScript = childScript + "function main() {\n"
childScript = childScript + "    setRawMode(true)\n"
childScript = childScript + "    <: \"READY\\n\"\n"
childScript = childScript + "    i = 0\n"
childScript = childScript + "    while i < 2 {\n"
childScript = childScript + "        b = readRaw(1)\n"
childScript = childScript + "        if b == void {\n"
childScript = childScript + "            <: \"GOT:void\\n\"\n"
childScript = childScript + "        } else {\n"
childScript = childScript + "            <: \"GOT:\" + str(ord(b)) + \"\\n\"\n"
childScript = childScript + "        }\n"
childScript = childScript + "        i = i + 1\n"
childScript = childScript + "    }\n"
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
    tmpDir = "/tmp"
}
childPath = tmpDir + "/_al_rawmode_iexten_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([alBinary, childPath], 30, 80)

# Wait for the child to enter raw mode and signal READY.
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

# ^V (0x16, VLNEXT) followed by 'Z'. Raw mode must deliver both bytes
# verbatim: GOT:22 then GOT:90. With IEXTEN left on the line discipline
# consumes 0x16 and arms literal-next, so the child sees only 90.
p.write(chr(22))
p.write("Z")

output = ""
deadline = time.timeMs() + 3000
while time.timeMs() < deadline {
    chunk = p.read(100)
    output = output + chunk
    if output.contains("GOT:22") && output.contains("GOT:90") {
        break
    }
    if not p.poll() {
        break
    }
    time.sleep(0.01)
}
fs.removeFile(childPath)
expect(output.contains("GOT:22"), "^V (0x16) must be delivered verbatim under raw mode, got: " + output)
expect(output.contains("GOT:90"), "'Z' must be delivered after ^V (no literal-next swallowing), got: " + output)
expect(p.wait() == 0, "child should exit cleanly with code 0, got wait=" + str(p.wait()))
<: "PASS: ^V and following byte delivered verbatim under raw mode (IEXTEN cleared)"
