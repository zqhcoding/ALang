import pty
import os
import fs
import sys
import time

# Crash-path terminal restore guard: when a process dies abnormally while in
# raw mode (signal handlers _Exit past atexit, so the atexit restore never
# runs), the crash forensics entry must undo setRawMode(true) BEFORE exiting.
# Vehicle: a pty child enables raw mode and wedges the main coroutine; the
# watchdog aborts it (SIGABRT -> forensics -> _Exit). The parent then reads
# the slave line's termios through `stty` - cooked mode must be back
# (icanon/echo present); if the crash left raw mode on, both are absent.

function fail(msg) {
    <: "FAIL: " + msg
    exit(1)
}

if sys.platform == "windows" {
    <: "SKIP: POSIX-only (tcsetattr/stty verification)\n"
    exit(0)
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    fail("AL_TEST_BIN env not set (run.sh must export AL_TEST_BIN)")
}

# Child: raw mode on, then the deterministic watchdog wedge - a channel
# recv with no sender arms nothing on the event loop, so the quiescent-pump
# check aborts (SIGABRT -> crash forensics -> _Exit) after the timeout.
childScript = "function main() {\n"
childScript = childScript + "    setRawMode(true)\n"
childScript = childScript + "    ch = channel(0)\n"
childScript = childScript + "    x = ch.recv()\n"
childScript = childScript + "}\n"
childScript = childScript + "main()\n"

tmpDir = os.getEnv("TMPDIR")
if tmpDir == void || tmpDir.len == 0 {
    tmpDir = "/tmp"
}
childPath = tmpDir + "/_al_rawmode_crash_child.al"
statePath = tmpDir + "/_al_rawmode_crash_stty.txt"
fs.writeFile(childPath, childScript)
if fs.exists(statePath) {
    fs.removeFile(statePath)
}

# sh -c wrapper: after the child dies (crash path), capture the pty slave's
# termios - stty reads the controlling terminal, which is the pty line the
# child ran on. The watchdog env makes the quiescent-pump check abort at 1s.
cmd = "AL_VM_WATCHDOG=on AL_VM_WATCHDOG_TIMEOUT=1 " + alBinary + " " + childPath + "; stty -a > " + statePath + " 2>&1"
p = pty.spawn(["/bin/sh", "-c", cmd], 30, 80)

deadline = time.timeMs() + 15000
state = ""
while time.timeMs() < deadline {
    p.read(100)
    if fs.exists(statePath) {
        state = fs.readFile(statePath)
        if state.len > 0 {
            break
        }
    }
}
p.wait()

assert(state.len > 0, "stty state file missing or empty - child may not have died in time")
assert(state.find("icanon") >= 0, "terminal left in raw mode after crash (icanon absent): " + state)
assert(state.find("echo ") >= 0 || state.find("echo;") >= 0, "echo not restored after crash: " + state)

<: "PASS test_pty_rawmode_crash_restore\n"
