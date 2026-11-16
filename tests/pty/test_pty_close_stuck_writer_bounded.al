#!al
# pty.close() against a child that ignores SIGTERM while stuck writing to a
# full pty slave: the close path must stay bounded. TerminateChild runs the
# 2s SIGTERM grace, SIGKILL, drains the master queue and closes the master,
# then reaps through a bounded WNOHANG window - a blocking waitpid there is
# the VM-thread wedge face of the terminal-pane teardown (every watchdog
# dump in the wedge family lands at that call's retry check). This file
# pins the bounded-close contract for the TERM-ignored shape; the close
# may take the full grace+reap budget (~5s worst case) but must return.

import pty
import sys
import time

FAIL = 0

function Check(name, cond) {
    extern FAIL
    if !cond {
        print("FAIL: " + name)
        FAIL += 1
    } else {
        print("ok: " + name)
    }
    return void
}

function isWindows() {
    return sys.platform == "windows"
}

if !isWindows() {
    # Wrapper shell traps TERM (survives the 2s grace) and runs a writer
    # child stuck on a full slave buffer (nobody drains the master).
    sh = pty.spawn(["/bin/sh", "-c", "trap '' TERM; yes; echo after"], 30, 100)
    t0 = time.monotonicMs()
    sh.close()
    dt = time.monotonicMs() - t0
    Check("close of TERM-ignoring stuck writer returned", true)
    Check("close stayed bounded (< 12s budget)", dt < 12000)
    print(%"close took {dt} ms")

    # The object is inert after the close: a second close is a no-op that
    # must also return promptly (no re-terminate of a stale pid).
    t1 = time.monotonicMs()
    sh.close()
    dt2 = time.monotonicMs() - t1
    Check("second close returned", true)
    Check("second close bounded (< 3s)", dt2 < 3000)
}

if FAIL == 0 {
    print("test_pty_close_stuck_writer_bounded: PASS")
} else {
    print("test_pty_close_stuck_writer_bounded: FAIL")
}
if FAIL > 0 {
    assert(false)
}
