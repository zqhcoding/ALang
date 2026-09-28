# Test signal module: SIGWINCH end to end (SPEC 12.3.13)
#
# Semantic part runs on every platform (Windows carries a synthetic SIGWINCH
# resolved from console WINDOW_BUFFER_SIZE_EVENT records; POSIX gets the
# kernel signal). The event part spawns the interpreter under a pty, has a
# coroutine parked in waitSignal("SIGWINCH"), resizes the pty, and requires
# the waiter to wake - the exact path ATUI's resize loop depends on.
import signal
import pty
import os
import fs
import sys
import time

function fail(msg) {
    <: "FAIL: " + msg
    exit(1)
}
function expect(cond, msg) {
    if not cond {
        fail(msg)
    }
}

# --- semantic part ---

foundWinch = false
for nm : signal.names() {
    if nm == "SIGWINCH" {
        foundWinch = true
    }
}
expect(foundWinch, "names() must contain SIGWINCH")
expect(signal.number("SIGWINCH") == signal.number("WINCH"), "bare name must canonicalize")
if sys.platform == "windows" {
    expect(signal.number("SIGWINCH") == 28, "windows SIGWINCH number must be 28")
}

signal.enableSignals(["SIGWINCH"])
expect(signal.waitSignal("SIGWINCH", 0) == false, "nothing pending right after enable")
signal.disableSignals(["SIGWINCH"])
signal.enableSignals(["SIGWINCH"])

# --- event part: resize wakes a parked coroutine inside a pty child ---

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    fail("AL_TEST_BIN env not set (run.sh/run.ps1 must export AL_TEST_BIN)")
}

# Child: park a coroutine in waitSignal while the main coroutine keeps the
# event loop pumping; report the wait result on its pty stdout. The main
# coroutine must stay alive joining the waiter - a top-level waitSignal would
# block the VM thread and no console record could ever be drained. All output
# is emitted from the main coroutine: the waiter returns its result instead of
# printing, so the console write happens with no other coroutine parked on it.
childScript = "import signal\n"
childScript = childScript + "signal.enableSignals([\"SIGWINCH\"])\n"
childScript = childScript + "<: \"READY\\n\"\n"
childScript = childScript + "function W() {\n"
childScript = childScript + "    return signal.waitSignal(\"SIGWINCH\", 10000)\n"
childScript = childScript + "}\n"
childScript = childScript + "w = co W()\n"
childScript = childScript + "r = w.result\n"
childScript = childScript + "<: \"WINCH:\" + str(r) + \"\\n\"\n"
childScript = childScript + "if r {\n"
childScript = childScript + "    exit(0)\n"
childScript = childScript + "}\n"
childScript = childScript + "exit(1)\n"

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
childPath = tmpDir + "/_al_signal_winch_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([alBinary, childPath], 30, 80)

deadline = time.timeMs() + 5000
ready = false
while time.timeMs() < deadline {
    chunk = p.read(100)
    if chunk.contains("READY") {
        ready = true
        break
    }
    time.sleep(0.01)
}
expect(ready, "child never reported READY")

# Let the waiter coroutine park before the resize fires.
time.sleep(0.3)

p.setSize(40, 120)

deadline = time.timeMs() + 10000
woke = false
while time.timeMs() < deadline {
    chunk = p.read(100)
    if chunk.contains("WINCH:true") {
        woke = true
        break
    }
    if chunk.contains("WINCH:false") || chunk.contains("FAIL") {
        break
    }
    time.sleep(0.01)
}
expect(woke, "pty resize must wake the parked SIGWINCH waiter")

p.kill()
p.close()

print("test_signal_winch: PASS")
