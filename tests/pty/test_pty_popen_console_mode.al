import pty
import os
import fs
import time

# Windows-only regression test (ConPTY console mode behavior).
# On POSIX, raw-mode input is per-terminal, not shared kernel state, so
# the regression this guards against cannot occur. Skip cleanly.
if os.uname()["sysname"] != "Windows" {
    <: "SKIP: Windows-only test (ConPTY console mode)"
    exit(0)
}

# Root-cause regression test for dead keys after child-process spawns.
#
# Console input mode is shared kernel state across all processes attached to
# the console: children spawned by os.popen (cmd.exe / powershell.exe) reset
# it to cooked defaults during their startup, which silently breaks the
# parent's raw-mode input - readRaw never returns again and keystrokes are
# echoed as caret notation by the host line editor. OsPopen/OsSystem now save
# the console mode before spawning and restore it once the child exits
# (os_adapter.cc ConsoleModeGuard).
#
# Scenario (mirrors the LamA field failure): a raw-mode process runs a shell
# command, then reads special keys. Without the fix the arrow key is eaten by
# the host line editor and never delivered; with the fix it arrives intact.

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
childScript = childScript + "    <: \"READY\\n\"\n"
# Spawn a real child chain (cmd.exe): its startup clobbers the shared
# console input mode; the popen wrapper must restore it by pclose.
childScript = childScript + "    r = os.popen(\"cmd /c echo spawn_ok\", \"r\")\n"
childScript = childScript + "    if not r.contains(\"spawn_ok\") {\n"
childScript = childScript + "        <: \"POPNED:bad\\n\"\n"
childScript = childScript + "        exit(1)\n"
childScript = childScript + "    }\n"
childScript = childScript + "    <: \"POPNED\\n\"\n"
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
childPath = tmpDir + "/_al_popen_console_mode_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([alBinary, childPath], 30, 80)

# Phase 1: wait for READY (raw mode on).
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
    fail("child did not signal READY")
}

# Phase 2: wait for POPNED (shell spawn done - this is where the shared
# console mode used to be left cooked forever).
deadline = time.timeMs() + 10000
popped = false
while time.timeMs() < deadline {
    chunk = p.read(100)
    if chunk.contains("POPNED") {
        popped = true
        break
    }
    if not p.poll() {
        break
    }
    time.sleep(0.01)
}
if not popped {
    fs.removeFile(childPath)
    fail("child did not finish os.popen (or cmd output missing)")
}

# Phase 3: send an arrow key. With the fix the mode was restored at pclose,
# so readRaw receives the ESC [ A sequence.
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
fs.removeFile(childPath)
expect(output.contains("GOT:27,91,65"), "expected Up arrow ESC [ A (27,91,65) after popen, got: " + output)
expect(p.wait() == 0, "child should exit cleanly with code 0, got wait=" + str(p.wait()))
<: "PASS: raw-mode input survives an os.popen child spawn"
