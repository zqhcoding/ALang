#!al
# Guard: cancelling stdout writers mid-churn must not strand the stdout
# wakeup chain (the dead-waiter / dead-owner face of the cooperative
# stdout stream). Spawns stdout_churn_app.al under a pty, parks its writers
# with a slow-reader backpressure window, lets the fixture cancel them all
# and perform its own final write, then asserts the app exits 0 within
# budget. A wedged child (stranded wake - the pre-fix watchdog-kill face)
# is killed at the deadline and fails the guard.
import pty
import os
import sys
import time

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    alBinary = sys.executable
}
childPath = "tests/pty/stdout_churn_app.al"

p = pty.spawn([alBinary, childPath], 80, 24)

# Slow reader for the first ~2s: keep the buffer mostly full so the writers
# park/drain/re-park; then drain at full speed. p.poll() is true while the
# child runs, false once it exits.
got = 0
deadline = time.timeMs() + 20000
fastAt = time.timeMs() + 2000
wedged = true
while time.timeMs() < deadline {
    if !p.poll() {
        wedged = false
        break
    }
    if time.timeMs() >= fastAt {
        time.sleep(0.005)
    } else {
        time.sleep(0.05)
    }
    c = p.read(8192)
    if c.len > 0 {
        got += c.len
    }
}
if wedged {
    p.kill()
    st = p.wait()
    assert(false, %"stdout cancel-wakeup guard: child wedged past budget (kill status={st}, drained={got}B)")
}
status = p.wait()
assert(status == 0, %"stdout cancel-wakeup guard: fixture exited {status} (3 = stranded wake; drained={got}B)")
assert(got > 1024, %"stdout cancel-wakeup guard: expected writer output through the pty, got {got}B")
<: %"PASS cancel-wakeup ({got}B drained)\n"
