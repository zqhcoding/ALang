# Test pty.setSize/getSize - SPEC 12.3.10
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

# --- getSize returns dict with rows/cols ---

sh = spawnShell()
time.sleep(0.1)
size = sh.getSize()
assert(type(size).name == "dict")
assert(size.contains("rows"))
assert(size.contains("cols"))
assert(type(size["rows"]).name == "int")
assert(type(size["cols"]).name == "int")

# Initial size matches spawn args (30, 100)
assert(size["rows"] == 30)
assert(size["cols"] == 100)

# --- setSize changes the terminal size ---

sh.setSize(50, 200)
size2 = sh.getSize()
assert(size2["rows"] == 50)
assert(size2["cols"] == 200)

# --- setSize with various values ---

sh.setSize(1, 1)
size3 = sh.getSize()
assert(size3["rows"] == 1)
assert(size3["cols"] == 1)

sh.setSize(100, 500)
size4 = sh.getSize()
assert(size4["rows"] == 100)
assert(size4["cols"] == 500)

# --- setSize round-trip ---

for r : [10, 20, 30, 40, 50] {
    sh.setSize(r, r * 2)
    s = sh.getSize()
    assert(s["rows"] == r)
    assert(s["cols"] == r * 2)
}

# Clean up
sh.kill()
sh.close()

# --- getSize after close (impl-defined; may return last-set or empty) ---

sh2 = spawnShell()
sh2.setSize(80, 24)
sh2.close()

# After close, getSize throws "PTY is not open"
try {
    sh2.getSize()
    assert(false, "getSize on closed PTY should throw")
} catch e {
    assert(true)
}

# --- Type mismatch error paths ---

sh3 = spawnShell()
time.sleep(0.1)

# setSize with non-int args
try {
    sh3.setSize("hello", 80)
    assert(false, "setSize should throw on non-int")
} catch e {
    assert(true)
}

try {
    sh3.setSize(24, "hello")
    assert(false, "setSize should throw on non-int")
} catch e {
    assert(true)
}

try {
    sh3.setSize(void, 80)
    assert(false, "setSize should throw on non-int")
} catch e {
    assert(true)
}

# Wrong arg count
try {
    sh3.setSize(24)  # missing cols
    assert(false, "setSize should throw with wrong arg count")
} catch e {
    assert(true)
}

try {
    sh3.setSize()
    assert(false, "setSize should throw with no args")
} catch e {
    assert(true)
}

# getSize ignores extra args
r = sh3.getSize(42)
assert(type(r).name == "dict")

sh3.kill()
sh3.close()

print("test_pty_size: PASS")
