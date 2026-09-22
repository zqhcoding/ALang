import pty
import os
import fs
import sys
import time

# POSIX-only regression test (termios raw mode).
# The Windows console path delivers Enter as CR (0x0d) once
# ENABLE_PROCESSED_INPUT is cleared, so the termios flag regression this
# guards against cannot occur there.
if sys.platform == "windows" {
    <: "SKIP: POSIX-only test (termios input-translation flags)"
    exit(0)
}

# Regression test for the raw-mode input contract: with setRawMode(true) the
# bytes read from stdin must be exactly the bytes the keyboard (or pty
# master) wrote. The line-discipline input-translation flags (ICRNL and
# friends) must be cleared along with ICANON|ECHO|ISIG; otherwise the Enter
# key's CR (0x0d) is rewritten to LF (0x0a) and a raw-mode reader sees
# Ctrl+J instead of Enter, which breaks every TUI input handler.
#
# The child enables raw mode, reports READY, then reads four bytes and
# echoes their decimal codes. The parent writes CR, LF, 'x' and observes
# that CR stays 13 (not 10).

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
    alBinary = os.getEnv("HOME") + "/repo/alang/output/bin/al"
}

childScript = "setRawMode(true)\n"
childScript = childScript + "<: \"READY\\n\"\n"
childScript = childScript + "acc = \"\"\n"
childScript = childScript + "i = 0\n"
childScript = childScript + "while i < 3 {\n"
childScript = childScript + "    b = readRaw(1)\n"
childScript = childScript + "    if b == void { break }\n"
childScript = childScript + "    if acc.len > 0 { acc = acc + \",\" }\n"
childScript = childScript + "    acc = acc + str(ord(b))\n"
childScript = childScript + "    i = i + 1\n"
childScript = childScript + "}\n"
childScript = childScript + "<: \"GOT:\" + acc + \"\\n\"\n"
childScript = childScript + "setRawMode(false)\n"
childScript = childScript + "exit(0)\n"

childPath = "/tmp/_al_rawmode_cr_enter_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([alBinary, childPath], 30, 80)

output = ""
deadline = time.timeMs() + 10000
while time.timeMs() < deadline {
    chunk = p.read(100)
    if chunk.len > 0 {
        output = output + chunk
    }
    if output.contains("READY") {
        break
    }
    if not p.poll() {
        break
    }
    time.sleep(0.01)
}
expect(output.contains("READY"), "child did not signal READY, got: " + output)

# CR (Enter) must survive untranslated; LF and a plain char as controls.
p.write("\r\nx")

output = ""
deadline = time.timeMs() + 10000
while time.timeMs() < deadline {
    chunk = p.read(100)
    if chunk.len > 0 {
        output = output + chunk
    }
    if output.contains("GOT:") {
        break
    }
    if not p.poll() {
        break
    }
    time.sleep(0.01)
}
fs.removeFile(childPath)
expect(output.contains("GOT:13,10,120"), "expected CR,LF,x as 13,10,120 under raw mode, got: " + output)
expect(p.wait() == 0, "child should exit cleanly with code 0, got wait=" + str(p.wait()))
<: "PASS: raw mode keeps CR untranslated (Enter arrives as 0x0d)"
