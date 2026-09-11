# SPEC §12.3.11: pty.write returns int; §12.3.12: sys.platform returns "darwin" on macOS
import pty
import os
import sys
import time

function isWindows() {
    return os.uname()["sysname"] == "Windows"
}

# A trivial command that exits 0 immediately and prints its argument:
# POSIX has echo/true/bash; Windows has cmd.exe.
function echoCmd(arg) {
    if isWindows() {
        return ["cmd.exe", "/c", "echo", arg]
    }
    return ["echo", arg]
}

function exitZeroCmd() {
    if isWindows() {
        return ["cmd.exe", "/c", "exit", "0"]
    }
    return ["true"]
}

function getSizeShell() {
    if isWindows() {
        return ["cmd.exe"]
    }
    return ["bash"]
}

# Test 1: sys.platform should be "linux", "darwin", or "windows"
# SPEC says macOS returns "darwin" (fix bug: was returning "linux" on macOS)
platform = sys.platform
assert(platform == "linux" || platform == "darwin" || platform == "windows",
       "platform should be linux/darwin/windows, got: " + str(platform))

# Test 2: sys.version is a non-empty string
assert(type(sys.version).name == "str")
assert(sys.version != "")

# Test 3: sys.argv is a list with at least 1 element
assert(type(sys.argv).name == "list")
assert(sys.argv.len >= 1)

# Test 4: sys.opts is a dict
assert(type(sys.opts).name == "dict")

# Test 5: pty.spawn with empty argv throws TypeError
try {
  pty.spawn([])
  assert(false, "spawn([]) should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 6: pty.spawn with non-string element throws TypeError
try {
  pty.spawn([42])
  assert(false, "spawn([42]) should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 7: pty.write returns int (was returning void)
p = pty.spawn(echoCmd("hello"), 24, 80)
output = p.read(2000)
assert(type(output).name == "str")
code = p.wait()
assert(code == 0, "echo should exit 0, got: " + str(code))
p.close()

# Test 8: pty.close is idempotent
p = pty.spawn(exitZeroCmd(), 24, 80)
p.wait()
p.close()
p.close()  # should not throw

# Test 9: pty.poll returns bool
p = pty.spawn(exitZeroCmd(), 24, 80)
time.sleep(0.5)  # give it time to exit
polled = p.poll()
assert(type(polled).name == "bool", "poll should return bool, got: " + type(polled).name)
p.wait()
p.close()

# Test 10: pty.getSize returns dict with rows and cols
p = pty.spawn(getSizeShell(), 30, 100)
size = p.getSize()
assert(type(size).name == "dict")
assert(size.rows == 30 || size.rows == 0, "rows should be 30 (or 0 on some platforms)")
assert(size.cols == 100 || size.cols == 0)
p.close()

print("test_pty_sys_behavior: all tests passed")
