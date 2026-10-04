# Regression: a mutex owner that faulted (or was cancelled) while holding the
# lock left already-parked waiters unwoken forever - the dead-owner reclaim
# only ran when a NEW lock()/tryLock() call arrived, and it then cleared the
# lock instead of transferring ownership, letting the fresh caller jump the
# FIFO queue. When the owner dies, the front waiter must receive the
# ownership transfer (FIFO preserved, SPEC 13.13.1) and the lock must not
# wedge. Completion bookkeeping must release mutexes held by dying frames.

import time

m = mutex()

function Owner() {
    m.lock()
    time.sleep(0.3)
    throw "owner dies while holding"
}

function Waiter(id) {
    m.lock()
    m.unlock()
    return "got:" + str(id)
}

o = co Owner()
time.sleep(0.1)

w1 = co Waiter(1)
w2 = co Waiter(2)

spins = 0
while (w1.state != "waiting" || w2.state != "waiting") && spins < 500000 {
    spins = spins + 1
}
assert(w1.state == "waiting" && w2.state == "waiting", "both waiters must park on the held mutex")

# The owner faults while both waiters are parked.
try {
    o.result
    assert(false, "owner must fault")
} catch e {
    # any fault class is fine - the waiters' fate is the point
}

# The waiters must be woken by the owner's death and acquire in FIFO order.
r1 = w1.wait(3000)
assert(r1 == "got:1", "first waiter woken by owner death: " + str(r1))
r2 = w2.wait(3000)
assert(r2 == "got:2", "second waiter woken in FIFO order: " + str(r2))

# The mutex is free again: a fresh acquirer must not block.
function Fresh() {
    m.lock()
    m.unlock()
    return "fresh"
}
f = co Fresh()
assert(f.wait(3000) == "fresh", "mutex reusable after owner death and waiter drain")

<: "PASS test_co_mutex_owner_fault_waiters"
