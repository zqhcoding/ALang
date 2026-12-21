#!al
# Guard: GC collection rounds complete while worker coroutines read and
# write observed containers.
#
# A container read or write invokes its observer callbacks while the
# executing thread holds the global container lock. When a collection round
# is requested during a callback, that thread used to park at the GC
# barrier with the lock still held: every other worker blocked on the lock
# in the middle of a container operation instead of arriving at the
# barrier, the quorum never completed, and the process froze until the
# watchdog aborted it. A thread holding the container lock now defers its
# barrier arrival until the lock is released.
#
# Each phase registers one observer combination on a fresh dict per worker,
# runs the workers, and requests explicit collection rounds from main while
# the workers are inside their callbacks. Every worker must finish and
# return its checksum; a frozen process fails the test by timeout or abort.
import gc
import time

function Attach(d, withWrite, withRead) {
    if withWrite {
        d.observeWrite(function(c, op, k, nv, old) {
            s = "write " + op + " " + str(k)
            return void
        })
    }
    if withRead {
        d.observeRead(function(c, k) {
            s = "read " + str(k)
            return void
        })
    }
    return void
}

function Worker(round, withWrite, withRead) {
    d = {}
    for i : range(40) {
        d["k" + str(i)] = {"v": i, "pad": "x" + str(i)}
    }
    Attach(d, withWrite, withRead)
    n = 0
    for i : range(3000) {
        k = "k" + str(i % 40)
        d[k] = {"v": i, "pad": "y" + str(i)}
        e = d[k]
        n += e["v"]
        lst = d["k" + str((i + 1) % 40)]["pad"]
    }
    return n
}

function Phase(name, withWrite, withRead) {
    workers = []
    for r : range(8) {
        workers.append(co Worker(r, withWrite, withRead))
    }
    # The rounds are requested while the workers churn: each one parks the
    # executors at the barrier and must complete although some worker is
    # inside an observer callback at that moment.
    for i : range(4) {
        time.sleep(0.01)
        gc.collect()
    }
    sum = 0
    for c : workers {
        sum += c.result
    }
    # Each worker sums the values it wrote back: 0 + 1 + ... + 2999.
    assert(sum == 8 * 4498500, name + ": every worker finished with its checksum, sum=" + str(sum))
}

Phase("write observer", true, false)
Phase("read observer", false, true)
Phase("both observers", true, true)

<: "PASS observer GC barrier"
