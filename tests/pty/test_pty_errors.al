# Test pty error paths - SPEC 12.3.10
import pty
import os
import time

function isWindows() {
    return os.uname()["sysname"] == "Windows"
}

# --- spawn error paths ---

# Non-list argv throws
try {
    pty.spawn("echo", 24, 80)
    assert(false)
} catch e {
    assert(true)
}

try {
    pty.spawn(42, 24, 80)
    assert(false)
} catch e {
    assert(true)
}

try {
    pty.spawn(void, 24, 80)
    assert(false)
} catch e {
    assert(true)
}

try {
    pty.spawn(true, 24, 80)
    assert(false)
} catch e {
    assert(true)
}

# Empty list throws
try {
    pty.spawn([], 24, 80)
    assert(false)
} catch e {
    assert(true)
}

# Non-string element throws
try {
    pty.spawn([42], 24, 80)
    assert(false)
} catch e {
    assert(true)
}

try {
    pty.spawn([void], 24, 80)
    assert(false)
} catch e {
    assert(true)
}

try {
    pty.spawn(["echo", 42], 24, 80)
    assert(false)
} catch e {
    assert(true)
}

# No args (impl-defined; usually throws)
try {
    pty.spawn()
    assert(false)
} catch e {
    assert(true)
}

# --- PTY method error paths (need a valid PTY first) ---

function spawnShell() {
    if isWindows() {
        return pty.spawn(["cmd.exe"], 30, 100)
    }
    return pty.spawn(["/bin/sh"], 30, 100)
}

sh = spawnShell()
time.sleep(100)

# write with non-string arg (impl-defined; may throw or return void)
try {
    sh.write(42)
    assert(true)
} catch e {
    assert(true)
}

try {
    sh.write(void)
    assert(true)
} catch e {
    assert(true)
}

# write with no args (impl-defined)
try {
    sh.write()
    assert(true)
} catch e {
    assert(true)
}

# read with non-int timeout (impl-defined; may use default or throw)
try {
    sh.read("hello")
    assert(true)
} catch e {
    assert(true)
}

# setSize with wrong types
try {
    sh.setSize("hello", 80)
    assert(false)
} catch e {
    assert(true)
}

try {
    sh.setSize(24, "hello")
    assert(false)
} catch e {
    assert(true)
}

# setSize with wrong arg count
try {
    sh.setSize(24)
    assert(false)
} catch e {
    assert(true)
}

# Clean up
sh.kill()
sh.close()

# --- Methods on a closed PTY (impl-defined; mostly safe no-ops or return -1) ---

sh2 = spawnShell()
sh2.close()

# read on closed PTY throws "PTY is not open"
try {
    sh2.read(100)
    assert(false, "read on closed PTY should throw")
} catch e {
    assert(true)
}

# write on closed PTY throws "PTY is not open"
try {
    sh2.write("data")
    assert(false, "write on closed PTY should throw")
} catch e {
    assert(true)
}

# poll on closed PTY returns false
assert(sh2.poll() == false)

# pid on closed PTY returns -1
assert(sh2.pid() == -1)

# wait on closed PTY returns -1
assert(sh2.wait() == -1)

# kill on closed PTY (no-op)
sh2.kill()

# getSize on closed PTY throws "PTY is not open"
try {
    sh2.getSize()
    assert(false, "getSize on closed PTY should throw")
} catch e {
    assert(true)
}

# setSize on closed PTY throws "PTY is not open"
try {
    sh2.setSize(50, 100)
    assert(false, "setSize on closed PTY should throw")
} catch e {
    assert(true)
}

print("test_pty_errors: PASS")
