#!al
# Cross-coroutine close vs recv-wake race (the parked-recv lifetime window).
#
# A recv park hands its SocketContext to the wake: CoroUnblock stores the
# ctx pointer in the parked frame, and the resumed tcpRecv re-reads it via
# api->resumeContext. A tcpClose on ANOTHER coroutine racing the wake
# (data arrival or the timeout timer) used to free the ctx inside that
# wake->resume window - the resumed tcpRecv then read freed memory (the
# ASan report pointed at the resume branch's first ctx field read). The
# close side's UnwatchFd/DelTimer dispatch waits cannot close this window:
# they cover the callback, not the later resume.
#
# Per round one coroutine parks in tcpRecv (short timeout so both wake
# shapes - echo data and timer - occur) while a second coroutine closes the
# same connection with a swept jitter. Expected: every round completes and
# the process exits clean; no crash / ASan report.

import socket
import time

host = "127.0.0.1"
port = 18473

listener = socket.tcpListen(host, port)
assert(listener != void, "tcpListen failed")

done = atomic(0)
outcome = {"data": 0, "void": 0, "error": 0}

# Parks in tcpRecv; wakes on the echo data or the 50ms timeout. The close
# races both wake shapes across rounds.
function Reader(idx, conn) {
    extern outcome, done
    try {
        d = socket.tcpRecv(conn, 0.05)
        if d == void {
            outcome["void"] = outcome["void"] + 1
        } else {
            outcome["data"] = outcome["data"] + 1
        }
    } catch e {
        outcome["error"] = outcome["error"] + 1
    }
    done.add(1)
}

# Closes the SAME connection from a different coroutine. The jitter sweeps
# the close into the data-arrival / timeout / resume window; round-robin
# scheduling migrates these coroutines so both interleaving orders occur.
function Closer(conn, jitterSec) {
    extern done
    if jitterSec > 0.0 {
        time.sleep(jitterSec)
    }
    socket.tcpClose(conn)
    done.add(1)
}

rounds = 160
for r : range(rounds) {
    # A connect can transiently fail on a loaded host (the accumulated
    # per-round connection containers plus scheduling pressure stretch the
    # 2s budget); the failure surfaces as a thrown ConnectionError, not a
    # void return. The race premise is close-vs-recv, not connect success,
    # so retry a bounded number of times, catching the throw, before failing
    # the round.
    conn = void
    for attempt : range(5) {
        try {
            conn = socket.tcpConnect(host, port, 2.0)
        } catch e {
            conn = void
        }
        if conn != void {
            break
        }
        time.sleep(0.05)
    }
    assert(conn != void, "connect failed")
    socket.tcpSend(conn, "wake-" + str(r))
    jitter = 0.0002 * (r % 10)
    a = co Reader(r, conn)
    b = co Closer(conn, jitter)
    a.wait(10000)
    b.wait(10000)
}

assert(done.get() == rounds * 2, "all coros finished: " + str(done.get()))
<: "PASS socket close-vs-recv-wake race " + str(outcome)
