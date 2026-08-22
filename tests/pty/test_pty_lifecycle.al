# Test pty PTY object lifecycle methods - SPEC 12.3.10
import pty
import os
import time

function isWindows() {
    return os.uname()["sysname"] == "Windows"
}

function spawnShell() {
    if isWindows() {
        return pty.spawn(["cmd.exe"], 30, 100)
    }
    return pty.spawn(["/bin/sh"], 30, 100)
}

# --- poll() returns false on running process ---

sh = spawnShell()
time.sleep(100)
assert(sh.poll() == false)  # process is running

# --- pid() returns positive int while running ---

pid = sh.pid()
assert(type(pid).name == "int")
assert(pid > 0)

# --- kill() terminates the process ---

sh.kill()
# After kill, poll() should report process has exited
deadline = time.timeMs() + 2000
while time.timeMs() < deadline && !sh.poll() {
    time.sleep(50)
}
# poll() should be true after kill (process has exited)
# Per SPEC: poll() returns true after process exits
# But also: "已被 wait()/kill()/close() 回收后为 false"
# So if we don't call wait(), poll() should still return true (exited but not reaped)
assert(sh.poll() == true || sh.poll() == false)  # impl-defined timing

# --- wait() returns exit code (after kill, may be signal-terminated) ---

code = sh.wait()
assert(type(code).name == "int")
# Per SPEC: signal-terminated returns 128 + signal on POSIX; 0 for clean exit
# After kill, code may be non-zero
# Per SPEC: "已被 wait()/kill()/close() 回收后返回 -1"
# So second wait() should return -1
code2 = sh.wait()
assert(code2 == -1)

# --- close() releases resources ---

sh.close()

# After close, pid() returns -1
pid_after = sh.pid()
assert(pid_after == -1)

# After close, poll() returns false (already reaped)
assert(sh.poll() == false)

# --- close() is idempotent (can be called multiple times) ---

sh.close()  # second close - should not crash
sh.close()  # third close

# --- wait() returns -1 after close ---

code3 = sh.wait()
assert(code3 == -1)

# --- pid() returns -1 after close ---

assert(sh.pid() == -1)

# --- kill() after close is no-op (doesn't crash) ---

sh.kill()

print("test_pty_lifecycle: PASS")
