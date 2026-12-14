#!al
# pty module lifecycle validation
import pty
import os
import time

function isWindows() {
    return os.uname()["sysname"] == "Windows"
}

# Spawn a simple command
# conditional init: p is pre-declared so the branch assignments assign
# through (block scoping -- a branch-created name dies at block exit)
p = void
if isWindows() {
    p = pty.spawn(["cmd.exe", "/c", "echo", "pty_spec_test"], 24, 80)
} else {
    p = pty.spawn(["/bin/sh", "-c", "echo pty_spec_test"], 24, 80)
}
assert(p != void)
assert(type(p).name == "object")

# pid() returns positive int
pid = p.pid()
assert(type(pid).name == "int")
assert(pid > 0)

# Read output until expected or timeout
output = ""
deadline = time.timeMs() + 5000
while time.timeMs() < deadline {
    chunk = p.read(100)
    output += chunk
    if output.contains("pty_spec_test") {
        break
    }
}
assert(output.contains("pty_spec_test"))

# wait() returns exit code (0 for successful echo)
# Drain until process exits
deadline2 = time.timeMs() + 5000
while time.timeMs() < deadline2 && p.poll() {
    p.read(50)
}
code = p.wait()
assert(code == 0)

# Second wait() returns -1 (already reaped)
assert(p.wait() == -1)

# close() releases resources
p.close()

# After close, pid() returns -1
assert(p.pid() == -1)

# After close, poll() returns false (already reaped)
assert(!p.poll())

# --- Interactive shell lifecycle ---

function spawnShell() {
    if isWindows() {
        return pty.spawn(["cmd.exe"], 30, 100)
    }
    return pty.spawn(["/bin/sh"], 30, 100)
}

sh = spawnShell()
time.sleep(0.2)

# poll() returns true on running process
assert(sh.poll())

# setSize/getSize round-trip
sh.setSize(40, 120)
size = sh.getSize()
assert(size["rows"] == 40)
assert(size["cols"] == 120)

# write + read round-trip
if isWindows() {
    sh.write("echo hello_pty\r\n")
} else {
    sh.write("echo hello_pty\n")
}
deadline3 = time.timeMs() + 5000
found = false
while time.timeMs() < deadline3 {
    chunk = sh.read(100)
    if chunk.contains("hello_pty") {
        found = true
        break
    }
}
assert(found)

# Exit and clean up
if isWindows() {
    sh.write("exit\r\n")
} else {
    sh.write("exit\n")
}
deadline4 = time.timeMs() + 5000
while time.timeMs() < deadline4 && sh.poll() {
    sh.read(50)
}
assert(sh.wait() == 0)
sh.close()

# --- kill() terminates ---

sh2 = spawnShell()
time.sleep(0.1)
sh2.kill()
# After kill, poll() should report exited (within timeout)
deadline5 = time.timeMs() + 2000
while time.timeMs() < deadline5 && sh2.poll() {
    time.sleep(0.05)
}
# wait() returns exit code (may be signal-terminated)
code2 = sh2.wait()
assert(type(code2).name == "int")
# Second wait returns -1
assert(sh2.wait() == -1)
sh2.close()
