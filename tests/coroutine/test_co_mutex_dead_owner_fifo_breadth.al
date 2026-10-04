# Regression (dead-owner release, FIFO breadth): a mutex owner that died
# holding the lock must transfer ownership through the parked waiter queue
# in strict FIFO order - with several waiters each acquirer unlocks in
# turn and the next one takes over, and no fresh caller may jump the queue
# while the chain drains (SPEC 13.13.1).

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

w1 = co Waiter(1)
w2 = co Waiter(2)
w3 = co Waiter(3)
w4 = co Waiter(4)

spins = 0
while (w1.state != "waiting" || w2.state != "waiting" || w3.state != "waiting" || w4.state != "waiting") &&
      spins < 500000 {
    spins = spins + 1
}
assert(w1.state == "waiting" && w2.state == "waiting" && w3.state == "waiting" && w4.state == "waiting",
       "all four waiters must park on the held mutex before the owner dies")

# The owner faults while all four waiters are parked.
try {
    o.result
    assert(false, "owner must fault")
} catch e {
}

r1 = w1.wait(3000)
assert(r1 == "got:1", "waiter 1 woken by owner death: " + str(r1))
r2 = w2.wait(3000)
assert(r2 == "got:2", "waiter 2 woken in FIFO order: " + str(r2))
r3 = w3.wait(3000)
assert(r3 == "got:3", "waiter 3 woken in FIFO order: " + str(r3))
r4 = w4.wait(3000)
assert(r4 == "got:4", "waiter 4 woken in FIFO order: " + str(r4))

assert(order.len == 4, "all four waiters acquired: " + str(order.len))
i = 0
while i < order.len {
    assert(order[i] == i + 1, "strict FIFO acquisition order, got " + str(order))
    i = i + 1
}

<: "PASS test_co_mutex_dead_owner_fifo_breadth"
