#!al
# Standalone reproduction of the container-observer safepoint deadlock
# (reviews/issues/issue_545_container_observer_safepoint_deadlock_20261221.md).
# A thread that holds the container mutex invokes a container observer
# callback; the callback enters the GC safepoint barrier and sleeps with
# the mutex held; every other executor then blocks acquiring that mutex
# instead of arriving at the barrier, so the barrier quorum never
# completes and SysMon aborts the process.
#
# The probe overlaps the three ingredients at high frequency: many
# coroutines, tracked containers whose read and write observers run
# callbacks, and allocation pressure that keeps GC requests pending.
# A healthy run prints DONE and exits 0; a reproduction aborts through
# SysMon (SIGABRT) or exits non-zero.

function Observe(d) {
    d.observeRead(function(c, k) {
        s = "read " + str(k)
        return void
    })
    d.observeWrite(function(c, op, k, nv, old) {
        s = "write " + op + " " + str(k)
        return void
    })
    return void
}

function Worker(round) {
    d = {}
    for i : range(40) {
        d["k" + str(i)] = {"v": i, "pad": "x" + str(i)}
    }
    Observe(d)
    n = 0
    for i : range(6000) {
        k = "k" + str(i % 40)
        d[k] = {"v": i, "pad": "y" + str(i)}
        e = d[k]
        n += e["v"]
        lst = d["k" + str((i + 1) % 40)]["pad"]
        n += lst.len
    }
    return n
}

function Main() {
    rounds = []
    for r : range(16) {
        rounds.append(co Worker(r))
    }
    done = 0
    for c : rounds {
        n = c.result
        done += 1
    }
    if done == rounds.len {
        print("DONE all " + str(done) + " coroutines finished\n")
        return void
    }
    print("TIMEOUT only " + str(done) + "/" + str(rounds.len)
        + " finished within budget -> deadlock reproduced\n")
    exit(1)
}

Main()
