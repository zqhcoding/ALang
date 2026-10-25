# Test pty.wait() teardown window under host signal activity - SPEC 12.3.10
#
# The child traps SIGHUP and exits 0 after one second. A correct wait()
# holds its teardown window open until the child exits and returns 0. A
# collapsed window (every poll() interrupted by EINTR before its timeout
# elapses) reaches the hangup fallback within milliseconds; the trapped
# SIGHUP does not kill the child, the bounded reap spins out instantly and
# wait() returns -1 for a child that exits cleanly on its own.
import pty
import os
import sys
import time

if sys.platform != "windows" {
    sh = pty.spawn(["/bin/sh", "-c", "trap \"\" HUP; sleep 1; exit 0"], 30,
        100)
    t0 = time.timeMs()
    code = sh.wait()
    elapsed = time.timeMs() - t0
    # the child's own exit status, not a harness-induced signal death
    assert(code == 0)
    # the reap waited out the child's real lifetime instead of collapsing
    assert(elapsed >= 900)
    print("test_pty_wait_eintr_window: PASS")
} else {
    print("test_pty_wait_eintr_window: PASS (posix-only)")
}
