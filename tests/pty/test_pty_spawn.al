p4 = void
# Test pty.spawn
import pty
import os
import sys
import time

function isWindows() {
    return sys.platform == "windows"
}

# --- Basic spawn with command + args ---

p1 = void
if isWindows() {
    p1 = pty.spawn(["cmd.exe", "/c", "echo", "spawn_test"], 24, 80)
} else {
    p1 = pty.spawn(["/bin/sh", "-c", "echo spawn_test"], 24, 80)
}
assert(p1 != void)
assert(type(p1).name == "object")
# Drain output until process exits
deadline = time.timeMs() + 5000
while time.timeMs() < deadline {
    p1.read(50)
    if p1.poll() {
        break
    }
}
assert(p1.wait() == 0)
p1.close()

p2 = void
# --- spawn with default rows/cols (no optional args) ---

if isWindows() {
    p2 = pty.spawn(["cmd.exe", "/c", "echo", "default_size"])
} else {
    p2 = pty.spawn(["/bin/sh", "-c", "echo default_size"])
}
assert(p2 != void)
deadline = time.timeMs() + 5000
while time.timeMs() < deadline {
    p2.read(50)
    if p2.poll() {
        break
    }
}
p2.wait()
p2.close()

# --- spawn with only rows arg ---

    p3 = void
if isWindows() {
    p3 = pty.spawn(["cmd.exe", "/c", "echo", "rows_only"], 30)
} else {
    p3 = pty.spawn(["/bin/sh", "-c", "echo rows_only"], 30)
}
assert(p3 != void)
deadline = time.timeMs() + 5000
while time.timeMs() < deadline {
    p3.read(50)
    if p3.poll() {
        break
    }
}
p3.wait()
p3.close()

# --- spawn with explicit rows and cols ---

if isWindows() {
    p4 = pty.spawn(["cmd.exe", "/c", "echo", "explicit"], 50, 200)
} else {
    p4 = pty.spawn(["/bin/sh", "-c", "echo explicit"], 50, 200)
}
assert(p4 != void)
size = p4.getSize()
assert(size["rows"] == 50)
assert(size["cols"] == 200)
deadline = time.timeMs() + 5000
while time.timeMs() < deadline {
    p4.read(50)
    if p4.poll() {
        break
    }
}
p4.wait()
p4.close()

# --- Type mismatch error paths ---

# Non-list argv
try {
    pty.spawn("echo", 24, 80)
    assert(false, "spawn should throw on non-list argv")
} catch e {
    assert(true)
}

try {
    pty.spawn(42, 24, 80)
    assert(false, "spawn should throw on non-list argv")
} catch e {
    assert(true)
}

try {
    pty.spawn(void, 24, 80)
    assert(false, "spawn should throw on non-list argv")
} catch e {
    assert(true)
}

# Empty list (no command)
try {
    pty.spawn([], 24, 80)
    assert(false, "spawn should throw on empty argv")
} catch e {
    assert(true)
}

# Non-string element in argv
try {
    pty.spawn([42], 24, 80)
    assert(false, "spawn should throw on non-string argv element")
} catch e {
    assert(true)
}

try {
    pty.spawn(["echo", 42], 24, 80)
    assert(false, "spawn should throw on non-string argv element")
} catch e {
    assert(true)
}

# No args (impl-defined; may throw or return void)
try {
    pty.spawn()
    # If no throw, result is impl-defined
} catch e {
    assert(true)
}

# Invalid command (non-existent executable)
# This may or may not throw; impl-defined
try {
    pty.spawn(["/nonexistent/command/xyz123"], 24, 80)
    # If no throw, the process exits with error code
    assert(true)
} catch e {
    assert(true)
}

print("test_pty_spawn: PASS")
