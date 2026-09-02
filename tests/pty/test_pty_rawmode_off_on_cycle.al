import pty
import os
import fs
import time

# Windows-only regression test (ConPTY raw/cooked mode cycle).
# POSIX raw mode is a per-fd termios setting, not shared kernel state.
if os.uname()["sysname"] != "Windows" {
    <: "SKIP: Windows-only test (ConPTY raw/cooked cycle)"
    exit(0)
}

# Regression guard for the raw->cooked->raw mode cycle.
#
# DisableRaw now hands back a deterministic legacy cooked console mode by
# stripping ENABLE_VIRTUAL_TERMINAL_INPUT (a raw-mode artifact EnableRaw
# adds), instead of restoring the captured baseline verbatim. This test
# exercises the full off->on cycle around a shell spawn and asserts that
# special-key delivery keeps working across it - catching any regression
# that breaks mode restoration in either direction.

function fail(msg) {
    <: "FAIL: " + msg
    exit(1)
}
function expect(cond, msg) {
    if not cond {
        fail(msg)
    }
}

alBinary = os.getEnv("ALANG_BIN")
if alBinary == void || alBinary.len == 0 {
    fail("ALANG_BIN env not set (run.ps1 must set ALANG_BIN)")
}

childScript = "import os\n"
childScript = childScript + "function main() {\n"
childScript = childScript + "    setRawMode(true)\n"
childScript = childScript + "    <: \"RAW1\\n\"\n"
childScript = childScript + "    setRawMode(false)\n"
childScript = childScript + "    r = os.popen(\"cmd /c echo cycle_ok\", \"r\")\n"
childScript = childScript + "    if not r.contains(\"cycle_ok\") {\n"
childScript = childScript + "        exit(1)\n"
childScript = childScript + "    }\n"
childScript = childScript + "    setRawMode(true)\n"
childScript = childScript + "    <: \"RAW2\\n\"\n"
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
    if os.uname()["sysname"] == "Windows" {
        fail("no temporary directory configured: TMPDIR, TEMP, and TMP are unset")
    }
    tmpDir = "/tmp"
}
childPath = tmpDir + "/_al_rawmode_cycle_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([alBinary, childPath], 30, 80)

# Wait for RAW2: raw re-enabled after the cooked phase + shell spawn.
deadline = time.timeMs() + 10000
phase2 = false
while time.timeMs() < deadline {
    chunk = p.read(100)
    if chunk.contains("RAW2") {
        phase2 = true
        break
    }
    if not p.poll() {
        break
    }
    time.sleep(0.01)
}
if not phase2 {
    fs.removeFile(childPath)
    fail("child did not reach RAW2 (cycle broken)")
}

p.write(chr(27) + "[B")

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
expect(output.contains("GOT:27,91,66"), "expected Down arrow ESC [ B after off->on cycle, got: " + output)
expect(p.wait() == 0, "child should exit cleanly with code 0, got wait=" + str(p.wait()))
<: "PASS: raw -> cooked -> raw cycle keeps special-key input working"
