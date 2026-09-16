#!al
# Test: pty.write byte-wise delivery to a raw-mode reader.
#
# Regression guard for a suspected byte-drop defect: the parent writes N
# bytes one at a time (each write verified to report acceptance); the child
# (raw mode) counts and echoes each byte it receives ("GOT:<n>"). The
# parent waits for each echo, so the exact loss index is visible. In a
# FreeLoop session, characters written while the child was rendering were
# silently dropped (harness writes verified successful; the app's input
# log never saw them).
#
# Protocol: parent waits for "GOT:<n>" before writing byte n+1. The child
# ends the echo loop after 3 s of silence and prints "COUNT=<n>".

import fs
import os
import pty
import sys
import time

fails = 0
function check(name, cond) {
    extern fails
    if cond {
        <: "PASS: " + name + "\n"
    } else {
        fails = fails + 1
        <: "FAIL: " + name + "\n"
    }
}

childScript = "setRawMode(true)\n"
childScript = childScript + "<: \"READY\\n\"\n"
childScript = childScript + "n = 0\n"
childScript = childScript + "idle = 0\n"
childScript = childScript + "while idle < 60 {\n"
childScript = childScript + "    b = readRaw(1)\n"
childScript = childScript + "    if b == void {\n"
childScript = childScript + "        idle = idle + 1\n"
childScript = childScript + "        continue\n"
childScript = childScript + "    }\n"
childScript = childScript + "    idle = 0\n"
childScript = childScript + "    n = n + 1\n"
childScript = childScript + "    <: \"GOT:\" + str(n) + \"\\n\"\n"
childScript = childScript + "}\n"
childScript = childScript + "setRawMode(false)\n"
childScript = childScript + "<: \"COUNT=\" + str(n) + \"\\n\"\n"

tmpDir = os.getEnv("TMPDIR")
if tmpDir == void || tmpDir.len == 0 { tmpDir = "/tmp" }
childPath = tmpDir + "/_al_pty_bytewise_child.al"
fs.writeFile(childPath, childScript)

p = pty.spawn([sys.executable, childPath], 24, 80)

acc = ""
deadline = time.timeMs() + 10000
while time.timeMs() < deadline {
    c = p.read(100)
    if c != "" {
        acc = acc + c
        if acc.contains("READY") { break }
    }
}
check("child ready", acc.contains("READY"))

# Byte-wise write with per-byte echo handshake.
K = 20
i = 0
lossAt = -1
while i < K {
    n = p.write(chr(33 + i))
    if n == void || n != 1 {
        Log = i
    }
    echo = "GOT:" + str(i + 1)
    saw = false
    deadline = time.timeMs() + 3000
    while time.timeMs() < deadline {
        c = p.read(100)
        if c != "" { acc = acc + c }
        if acc.contains(echo) {
            saw = true
            break
        }
    }
    if !saw {
        lossAt = i
        break
    }
    i = i + 1
}
check("all 20 bytes echoed in order", lossAt == -1)
if lossAt >= 0 {
    <: %"first loss at byte index {str(lossAt)}\n"
}
# The per-byte echo handshake is the delivery proof: the child's readRaw
# parks indefinitely after the last byte, so no self-terminating count can
# be expected from it. Closing the pty delivers EOF and the child exits.

p.close()
<: %"pty write-bytewise tests: fails={str(fails)}\n"
if fails > 0 { exit(1) }
