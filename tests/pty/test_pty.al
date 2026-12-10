# pty module cross-platform functional tests.
# Runs under both Linux/macOS (forkpty) and Windows (ConPTY).
import pty
import os
import sys
import time

function isWindows() {
    return sys.platform == "windows"
}

function spawnShell() {
    p = void
if isWindows() {
        return pty.spawn(["cmd.exe"], 30, 100)
    }
    return pty.spawn(["/bin/sh"], 30, 100)
}

function readUntil(p, timeoutMs, expected) {
    output = ""
    deadline = time.timeMs() + timeoutMs
    while time.timeMs() < deadline {
        chunk = p.read(100)
        output += chunk
        if expected != "" && output.contains(expected) {
            return output
        }
    }
    return output
}

# Drain the PTY until the child exits. A child shell blocked on write (its
# output queue backed up because the master wasn't being read) cannot finish
# exiting, so wait() alone would hang. Read chunks until poll() reports the
# child has exited, then wait() can reap it immediately.
function drainUntilExit(p, timeoutMs) {
    deadline = time.timeMs() + timeoutMs
    while time.timeMs() < deadline {
        p.read(50)
        if p.poll() {
            return
        }
    }
}

function fail(msg) {
    <: "FAIL: " + msg
    exit(1)
}

function expect(cond, msg) {
    if not cond {
        fail(msg)
    }
}

# --- 1. spawn + pid + read + wait ---
p = void
if isWindows() {
    p = pty.spawn(["cmd.exe", "/c", "echo", "pty_ok"], 24, 80)
} else {
    p = pty.spawn(["/bin/sh", "-c", "echo pty_ok"], 24, 80)
}
expect(p != void, "spawn returned void")
expect(p.pid() > 0, "pid() > 0")
out = readUntil(p, 5000, "pty_ok")
expect(out.contains("pty_ok"), "read() did not return expected output")
expect(p.wait() == 0, "wait() != 0 for echo")
expect(p.wait() == -1, "second wait() != -1")
p.close()
expect(!p.poll(), "poll() should be false after close")
<: "  PASS: spawn/pid/read/wait/close"

# --- 2. interactive shell: write/read roundtrip, setSize/getSize, wait ---
sh = spawnShell()
time.sleep(0.2)
sh.setSize(40, 120)
size = sh.getSize()
expect(size["rows"] == 40, "getSize rows != 40")
expect(size["cols"] == 120, "getSize cols != 120")
sh.write("echo hello_pty\r\n")
out2 = readUntil(sh, 5000, "hello_pty")
expect(out2.contains("hello_pty"), "interactive write->read failed")
sh.write("exit\r\n")
drainUntilExit(sh, 5000)
expect(sh.wait() == 0, "interactive wait() != 0")
sh.close()
<: "  PASS: interactive write/read + setSize/getSize + wait"

# --- 3. read(-1) blocks until data arrives ---
sh2 = spawnShell()
result = sh2.read(-1)
expect(result != "", "read(-1) did not return data")
sh2.write("exit\r\n")
drainUntilExit(sh2, 5000)
sh2.wait()
sh2.close()
<: "  PASS: read(-1) infinite wait"

# --- 4. kill() ---
sh3 = spawnShell()
time.sleep(0.1)
sh3.kill()
expect(!sh3.poll(), "poll() should be false after kill")
expect(sh3.wait() == -1, "wait() != -1 after kill")
sh3.close()
<: "  PASS: kill"

<: "ALL PTY TESTS PASSED"
exit(0)
