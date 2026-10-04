# Regression (mutex dead owner, cancelled form): an owner CANCELLED while
# holding the lock left already-parked waiters unwoken forever - completion
# bookkeeping only detached the dying frame's WAITER entry, never released
# the lock it still OWNED, so the waiters had no unlocker and every later
# lock() reclamation let fresh callers jump the FIFO. When the owner dies
# (cancel included), the front waiter must receive the ownership transfer
# (FIFO preserved, SPEC 13.13.1).

import time

m = mutex()

function Owner() {
    m.lock()
    # Parked while holding: the cancel force-wakes this wait and the
    # CancelledError injection kills the owner with the lock still held.
    time.sleep(3)
    return "never"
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

ok = o.cancel()
assert(ok == true, "cancel accepted on the owner")

# The cancelled owner's fault must be observed (unobserved faults trigger
# the deferred fatal at exit).
try {
    v = o.result
    assert(false, "cancelled owner must fault, got " + str(v))
} catch e {
    assert(type(e).name == "CancelledError", "owner fault class: " + type(e).name)
}

# The owner's death must transfer the lock to the front waiter (FIFO).
r1 = w1.wait(3000)
assert(r1 == "got:1", "first waiter woken by owner cancel: " + str(r1))
r2 = w2.wait(3000)
assert(r2 == "got:2", "second waiter woken in FIFO order: " + str(r2))

# The mutex is free again: a fresh acquirer must not block.
function Fresh() {
    m.lock()
    m.unlock()
    return "fresh"
}
f = co Fresh()
assert(f.wait(3000) == "fresh", "mutex reusable after cancelled owner and waiter drain")

<: "PASS test_co_mutex_owner_cancelled_transfer"
