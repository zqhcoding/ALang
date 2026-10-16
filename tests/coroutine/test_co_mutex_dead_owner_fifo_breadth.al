# Regression (dead-owner release, FIFO breadth): a mutex owner that died
# holding the lock must transfer ownership through the parked waiter queue
# in strict arrival order, and a fresh caller arriving mid-drain must not
# jump the parked queue (SPEC 13.13.1).
#
# Arrival order must be established DETERMINISTICALLY: each waiter is
# spawned only after the previous one is confirmed parked on the mutex.
# Spawning all waiters back-to-back and expecting spawn order to survive
# is not a valid expectation under the M:N scheduler - independent first
# slices are claimed by different workers and may reach m.lock() in any
# order, so the parked order (and with it the FIFO handoff) legally
# follows whichever slice parked first. The confirmed-park ladder pins
# the arrival order to [1, 2, 3, 4] and turns the FIFO contract into a
# deterministic assertion.

import time

m = mutex()
order = []

function Owner() {
    m.lock()
    time.sleep(0.3)
    throw "owner dies while holding"
}

function Waiter(id) {
    m.lock()
    time.sleep(0.05)
    extern order
    order = order + [id]
    m.unlock()
    return "got:" + str(id)
}

o = co Owner()
time.sleep(0.1)

# Ladder: spawn, confirm parked, spawn the next - the arrival order of the
# waiters queue is then exactly [1, 2, 3, 4].
w = []
i = 1
while i <= 4 {
    extern w
    w = w + [co Waiter(i)]
    spins = 0
    while w[w.len - 1].state != "waiting" && spins < 500000 {
        spins = spins + 1
    }
    assert(w[w.len - 1].state == "waiting",
           "waiter " + str(i) + " must park on the held mutex before the next spawns")
    i = i + 1
}

# The owner faults while all four waiters are parked.
try {
    o.result
    assert(false, "owner must fault")
} catch e {
}

# A fresh caller arrives mid-drain (waiter 1 is transferring through the
# chain): it must park behind [2, 3, 4] and acquire last.
f = co Waiter(5)
spins = 0
while f.state != "waiting" && spins < 500000 {
    spins = spins + 1
}
assert(f.state == "waiting", "fresh caller must park behind the queued waiters")

r1 = w[0].wait(3000)
assert(r1 == "got:1", "waiter 1 woken by owner death: " + str(r1))
r2 = w[1].wait(3000)
assert(r2 == "got:2", "waiter 2 woken in FIFO order: " + str(r2))
r3 = w[2].wait(3000)
assert(r3 == "got:3", "waiter 3 woken in FIFO order: " + str(r3))
r4 = w[3].wait(3000)
assert(r4 == "got:4", "waiter 4 woken in FIFO order: " + str(r4))
r5 = f.wait(3000)
assert(r5 == "got:5", "fresh caller acquires after the queued waiters: " + str(r5))

assert(order.len == 5, "all five waiters acquired: " + str(order.len))
i = 0
while i < order.len {
    assert(order[i] == i + 1, "strict FIFO acquisition order, got " + str(order))
    i = i + 1
}

<: "PASS test_co_mutex_dead_owner_fifo_breadth"
