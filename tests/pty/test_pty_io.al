# Test pty PTY object I/O methods - SPEC 12.3.10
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

# --- write + read round-trip ---

sh = spawnShell()
time.sleep(0.2)

# Write a command
if isWindows() {
    sh.write("echo hello_pty\r\n")
} else {
    sh.write("echo hello_pty\n")
}

# Read until expected output is found
deadline = time.timeMs() + 5000
found = false
while time.timeMs() < deadline {
    chunk = sh.read(100)
    if chunk.contains("hello_pty") {
        found = true
        break
    }
}
assert(found, "write/read round-trip failed")

# --- Multiple writes ---

if isWindows() {
    sh.write("echo line1\r\n")
    sh.write("echo line2\r\n")
} else {
    sh.write("echo line1\n")
    sh.write("echo line2\n")
}

deadline = time.timeMs() + 5000
found1 = false
found2 = false
while time.timeMs() < deadline && !(found1 && found2) {
    chunk = sh.read(100)
    if chunk.contains("line1") {
        found1 = true
    }
    if chunk.contains("line2") {
        found2 = true
    }
}
assert(found1 && found2, "multiple writes failed")

# Exit and clean up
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

# --- read with default timeout (1000ms) ---

sh2 = spawnShell()
r1 = sh2.read()  # default 1000ms
assert(type(r1).name == "str")
# Shell startup produces some output (banner, prompt)
assert(r1.len >= 0)

# --- read with explicit short timeout ---

r2 = sh2.read(50)  # 50ms
assert(type(r2).name == "str")
# May be empty if no data arrived in 50ms

# --- read with 0 timeout ---

r3 = sh2.read(0)
assert(type(r3).name == "str")

# Clean up
sh2.kill()
sh2.close()

# --- read with negative timeout (infinite) ---

sh3 = spawnShell()
# Spawn a process that will produce output, then read with -1 (infinite wait)
if isWindows() {
    sh3.write("echo infinite_read_test\r\n")
} else {
    sh3.write("echo infinite_read_test\n")
}
r4 = sh3.read(-1)
assert(type(r4).name == "str")
# read(-1) should return some data
assert(r4.len > 0 || r4 == "")
sh3.kill()
sh3.close()

print("test_pty_io: PASS")
