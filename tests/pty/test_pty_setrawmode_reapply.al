import pty
import os
import fs
import time

# Windows-only regression test (ConPTY raw-mode reapply).
# POSIX setRawMode is per-fd termios, so the Windows idempotence regression
# this guards against cannot occur.
if os.uname()["sysname"] != "Windows" {
    <: "SKIP: Windows-only test (ConPTY raw-mode reapply)"
    exit(0)
}

# Regression test for the EnableRaw idempotence semantics.
#
# Historically setRawMode(true) was a one-shot transition guarded by an
# internal "already raw" flag: while a process held raw mode continuously,
# a second setRawMode(true) call early-returned and never touched the
# console. That made "ensure raw" impossible - any external writer that
# clobbered the shared console mode stuck forever unless the caller knew
# to toggle off->on first.
#
# EnableRaw now captures its baseline only on the cooked->raw transition
# and re-applies the raw bits on every call, so setRawMode(true) means
# "make/keep input raw". This test exercises the double-call pattern:
# enable, run a shell spawn (which historically disturbed the shared
# console), then re-assert with a single plain setRawMode(true) before
# reading keys.
#
# NOTE on coverage: with the popen ConsoleModeGuard fix in place the spawn
# itself already heals the mode, so this test primarily guards the
# double-call invariant against regressions rather than discriminating
# old-vs-new runtime alone.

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
childScript = childScript + "    r = os.popen(\"cmd /c echo reapply_ok\", \"r\")\n"
childScript = childScript + "    if not r.contains(\"reapply_ok\") {\n"
childScript = childScript + "        exit(1)\n"
childScript = childScript + "    }\n"
childScript = childScript + "    # The semantic under test: ONE plain re-call, no off/on cycle.\n"
childScript = childScript + "    setRawMode(true)\n"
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
childPath = tmpDir + "/_al_setrawmode_reapply_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([alBinary, childPath], 30, 80)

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
    fail("child did not finish the spawn + reapply sequence")
}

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
expect(output.contains("GOT:27,91,65"), "expected Up arrow ESC [ A after double setRawMode(true), got: " + output)
expect(p.wait() == 0, "child should exit cleanly with code 0, got wait=" + str(p.wait()))
<: "PASS: repeated setRawMode(true) keeps raw input working (enforced invariant)"
