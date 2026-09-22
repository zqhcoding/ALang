import time

# Regression: the native-park registry must hold at most one entry per
# coroutine frame. A coroutine parked on a native wait re-parks the SAME
# frame on every wait call, and without per-frame dedup the registry grew by
# one duplicate entry per park. The completion-time prune (also run at
# process exit) then erased the duplicates one-by-one - a quadratic memmove
# storm that burned a core for minutes before a program with a long-running
# wait loop (e.g. repeated pty.read calls) could finish.
#
# The ping-pong below parks the spinner coroutine once per iteration; the
# runtime bound fails long before completion when the registry is quadratic.

N = 2000000
ch = channel(0)

function Pinger(c) {
    i = 0
    while i < N {
        c.send(1)
        i += 1
    }
    return N
}

function Spinner(c) {
    i = 0
    n = 0
    while i < N {
        v = c.recv()
        if v == 1 {
            n += 1
        }
        i += 1
    }
    return n
}

cp = co Pinger(ch)
cs = co Spinner(ch)
t0 = time.monotonicMs()
got = cs.wait(20000)
elapsed = time.monotonicMs() - t0
cp.wait(5000)
assert(got == N, "expected every ping to be received, got: " + str(got))
assert(elapsed < 20000, "park registry prune is quadratic: " + str(elapsed) + "ms for " + str(N) + " parks")
<: "PASS park-registry-dedup"
