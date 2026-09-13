# Regression guard: pty:write must preserve multibyte UTF-8 (CJK).
# SPEC 12.3.11 `pty:write(data)` documents "str auto UTF-8 encoded" and
# returns actual bytes written. The lama repo (agent/lama/tests/
# e2e_resume_picker.al) once claimed "libpty.write silently drops non-ASCII
# bytes, so CJK rename input cannot be injected through the pty." That claim
# is stale: this test verifies the native pty write path (PtyWrite uses a
# byte count and loops write() until all bytes are sent) transmits CJK
# byte-for-byte, both as a whole string and character-by-character (the exact
# lama injection pattern). Confirmed passing — keep it as a regression guard.
import pty
import os
import sys
import time

function isWindows() {
    return sys.platform == "windows"
}

function spawnShell() {
    if isWindows() {
        return pty.spawn(["cmd.exe"], 30, 100)
    }
    return pty.spawn(["/bin/sh"], 30, 100)
}

function ReadUntil(p, timeoutMs, needle) {
    acc = ""
    deadline = time.timeMs() + timeoutMs
    while time.timeMs() < deadline {
        chunk = p.read(100)
        if chunk != "" {
            acc += chunk
            if needle != "" && acc.contains(needle) {
                return acc
            }
        }
    }
    return acc
}

fails = 0
function check(name, cond) {
    extern fails
    if cond {
        <: "PASS: " + name
    } else {
        fails = fails + 1
        <: "FAIL: " + name
    }
}

CJK = "你好"

# --- Form 1: whole-string write ---
sh = spawnShell()
time.sleep(0.2)
if isWindows() {
    sh.write("echo " + CJK + "\r\n")
} else {
    sh.write("echo " + CJK + "\n")
}
out = ReadUntil(sh, 5000, CJK)
check("whole-string CJK write round-trips", out.contains(CJK))

# --- Form 2: character-by-character write (lama injection pattern) ---
if isWindows() {
    sh.write("echo \r\n")
} else {
    sh.write("echo \n")
}
time.sleep(0.2)
for i : range(CJK.len) {
    sh.write(CJK[i])
    time.sleep(0.03)
}
sh.write("\r")
out2 = ReadUntil(sh, 5000, CJK)
check("per-char CJK write round-trips", out2.contains(CJK))

# Clean up
if isWindows() {
    sh.write("exit\r\n")
} else {
    sh.write("exit\n")
}
deadline = time.timeMs() + 5000
while time.timeMs() < deadline && !sh.poll() {
    sh.read(50)
}
sh.wait()
sh.close()

if fails > 0 {
    <: "test_pty_cjk_write: FAIL"
    exit(1)
}
<: "test_pty_cjk_write: PASS"
exit(0)
