# Regression guard: the classify-rethrow path (a coroutine fault delivered
# to its observer by unwinding out of the drive loop) used to run the FULL
# FinishCoro before the rethrow - consuming the readyQueue_ entry's
# ownership reference while the entry stayed queued. The stale entry then
# aliased a frame whose accounting was already closed (freed or re-sliced
# with a cleared stack) and corrupted the heap during later rotations.
# The rethrow path must run only the primitive-state teardowns; the queue
# sweep's FinishCoro completes the bookkeeping when the entry is popped.
#
# The pump parks (time.sleep) after each cancel-wait keep the rotation
# running while the finished frame's queue entry is still pending, and the
# allocation pressure reuses its slab slot - the corruption window the
# full-suite churn test exposed.

import time

function BgChurn(tag) {
    i = 0
    while i < 400 {
        ev = {"tag": tag, "n": i}
        s = "x".repeat(64)
        i += 1
        yield
    }
    return void
}

function ParkedReader(stall) {
    while true {
        channelSelect([[stall, "recv"]], 30000)
    }
    return void
}

# background churn keeps the readyQueue_ rotating while the probe runs
b1 = co BgChurn("b1")
b2 = co BgChurn("b2")

round = 0
while round < 12 {
    stall = channel(1)
    reader = co ParkedReader(stall)
    spins = 0
    while reader.state != "waiting" && spins < 500 {
        yield
        spins += 1
    }
    reader.cancel()
    try {
        reader.wait(5000)
        assert(false, "cancelled reader must rethrow at .wait")
    } catch e {
        assert(type(e).name == "CancelledError", "cancel class: " + type(e).name)
    }
    # allocation pressure + a pump park: reuse the finished frame's slab
    # slot while the rotation still sweeps its queue entry
    j = 0
    while j < 40 {
        junk = [j, j + 1, "s".repeat(48)]
        j += 1
    }
    time.sleep(0.02)
    round += 1
}

# post-churn allocation pressure: a corrupted queue entry / freed frame
# aliases fresh allocations and crashes here or at exit
j = 0
while j < 300 {
    junk = [j, j + 1, "s".repeat(32)]
    j += 1
}

assert(b1.state != "failed", "churner b1 healthy")
assert(b2.state != "failed", "churner b2 healthy")

<: "PASS test_co_fault_rethrow_queued_frame"
