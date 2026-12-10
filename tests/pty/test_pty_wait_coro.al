#!al
# pty.wait(): coroutine-aware. Inside a `co` the wait parks the
# calling coroutine and dispatches the drain-and-reap window to a background
# thread - the event loop and other coroutines keep running while a child is
# being reaped. The main-coroutine (synchronous) path keeps the old blocking
# behavior and return codes.
import pty
import sys
import time

function isWindows() {
    return sys.platform == "windows"
}

# --- 1) coroutine path: wait() parks while the event loop stays live ---

# Spawn a child that exits on its own after ~0.8s with a known code.
# Windows has no sleep in cmd: ping -n 2 waits one interval (~1s) first.
sh = void
if isWindows() {
    sh = pty.spawn(["cmd.exe", "/c", "ping -n 2 127.0.0.1 > NUL & exit 7"], 30, 100)
} else {
    sh = pty.spawn(["/bin/sh", "-c", "sleep 0.8; exit 7"], 30, 100)
}
assert(sh.poll(), "child should be alive right after spawn")

ticks = 0
coWait = co {
    return sh.wait()
}

# Drive the event loop while the wait is parked: a live loop lets this
# coroutine keep ticking for the duration of the child's 0.8s lifetime.
t0 = time.monotonic()
while !coWait.done && time.monotonic() - t0 < 10.0 {
    ticks += 1
    time.sleep(0.05)
}
assert(coWait.done, "co wait finished")
code = coWait.result
elapsed = time.monotonic() - t0
assert(code == 7, "co wait() exit code, got " + str(code) + " (state " + str(coWait.state) + ")")
assert(elapsed >= 0.7, "wait must cover the child lifetime, elapsed " + str(elapsed))
assert(elapsed < 5.0, "wait must not hang, elapsed " + str(elapsed))
assert(ticks >= 8, "event loop stayed live during co wait(): ticks=" + str(ticks))

# --- 2) one-shot semantics: a second wait() returns -1 ---
sh2 = sh
code2 = sh2.wait()
assert(code2 == -1, "second wait() must return -1, got " + str(code2))

# --- 3) synchronous path: an already-exited child returns its code ---
if isWindows() {
    sh2 = pty.spawn(["cmd.exe", "/c", "exit 5"], 30, 100)
} else {
    sh2 = pty.spawn(["/bin/sh", "-c", "exit 5"], 30, 100)
}
deadline = time.timeMs() + 3000
while time.timeMs() < deadline && sh2.poll() {
    time.sleep(0.05)
}
code3 = sh2.wait()
assert(code3 == 5, "sync wait() on exited child, got " + str(code3))
code4 = sh2.wait()
assert(code4 == -1, "sync second wait() must return -1, got " + str(code4))

<: "PASS"
