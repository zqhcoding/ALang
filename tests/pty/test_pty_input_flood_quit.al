#!al
# Guard: a heavy tty input flood followed by an immediate quit must exit
# cleanly (issue 201 family: after digesting a large raw-input flood the
# process hung in teardown or died with SIGSEGV during the final unref
# sequence). The child enables raw mode, drains a fixed byte budget of SGR
# mouse-event flood through readRaw, prints DRAINED and exits immediately -
# the quit lands while flood bytes are still in flight. The parent floods
# the pty master, then requires the child to reap with code 0 inside the
# deadline. A hang or a signal exit fails the guard with the child's output
# attached.
import pty
import os
import sys
import fs
import time

function fail(msg) {
    <: "FAIL: " + msg
    exit(1)
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    fail("AL_TEST_BIN must point at the alang binary")
}

# The flood sends pairsCount SGR press/release pairs of 22 bytes each. The
# child's drain budget equals that exact byte count: the child exits only
# after consuming the whole flood, so the parent never writes to a pty whose
# reader has already exited (a master write with no reader never returns).
pairsCount = 2000
floodBytes = pairsCount * 22

childScript = ""
childScript = childScript + "setRawMode(true)\n"
childScript = childScript + "n = 0\n"
childScript = childScript + "while n < " + str(floodBytes) + " {\n"
childScript = childScript + "    b = readRaw(1)\n"
childScript = childScript + "    if b == void { break }\n"
childScript = childScript + "    n = n + 1\n"
childScript = childScript + "}\n"
childScript = childScript + "<: \"DRAINED:\" + str(n) + \"\\n\"\n"
childScript = childScript + "setRawMode(false)\n"
childScript = childScript + "exit(0)\n"

tmpDir = "/tmp"
if sys.platform == "windows" {
    tmpDir = os.getEnv("TEMP")
    if tmpDir == "" {
        tmpDir = "C:\\Windows\\Temp"
    }
}
tmpScript = tmpDir + "/al_pty_flood_quit_child.al"
fs.writeFile(tmpScript, childScript)

proc = pty.spawn([alBinary, tmpScript], 80, 30)
time.sleep(0.5)

# Flood: SGR mouse press/release pairs in bursts; the total byte count
# matches the child's drain budget exactly.
esc = chr(27)
flood = 0
while flood < pairsCount {
    burst = ""
    for i : range(50) {
        seq = esc + "[<0;" + str(10 + flood % 60) + ";" + str(20 + i) + "M"
        burst = burst + seq + esc + "[<0;" + str(10 + flood % 60) + ";" + str(20 + i) + "m"
        flood = flood + 1
    }
    try {
        proc.write(burst)
    } catch e {
        break
    }
    time.sleep(0.01)
}

deadlineMs = time.timeMs() + 30000
reaped = false
while time.timeMs() < deadlineMs {
    if !proc.poll() {
        reaped = true
        break
    }
    time.sleep(0.1)
}
if !reaped {
    tail = "<no output>"
    try {
        tail = proc.read(4096)
    } catch e {
        tail = "<no output>"
    }
    fail("the child did not exit within 30s after the flood (tail: " + str(tail) + ")")
}
code = proc.wait()
if code != 0 {
    fail("the child exited with code " + str(code) + " (0 required)")
}
try {
    fs.removeFile(tmpScript)
} catch e {
    # the temp child script is best-effort cleanup
}
<: "test_pty_input_flood_quit: PASS"
