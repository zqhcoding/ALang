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
# The shape also doubles as the stress-mode double-run amplifier for the
# scheduler enqueue paths: every rendezvous is a park + wake, so
# AL_CO_SCHED_STRESS=on must complete without the double-run guard firing.

# 1M rendezvous: the quadratic-prune regression still blows the budget by
# orders of magnitude, while the fixed-runtime pass fits the runner's
# per-test budget even under load (2M raced it on a busy machine).
# Budget: the ASan tree paces the stress-mode micro-slice rendezvous to
# ~11k/s (~89s for 1M, ~52s without stress), so the internal wait cannot
# stay at 45s - it is sized to the slowest sanctioned configuration
# (ASan + stress, runner ASan ceiling 120s). The quadratic regression
# overshoots any such budget by orders of magnitude, so the separation
# stays intact.
N = 1000000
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
got = cs.wait(110000)
elapsed = time.monotonicMs() - t0
cp.wait(5000)
assert(got == N, "expected every ping to be received, got: " + str(got))
assert(elapsed < 110000, "park registry prune is quadratic: " + str(elapsed) + "ms for " + str(N) + " parks")
<: "PASS park-registry-dedup"
