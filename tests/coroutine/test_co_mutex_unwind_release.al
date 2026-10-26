# Regression: a mutex acquired inside a frame that exits without unlock must
# not stay owned by the live coroutine. The dead-owner reclaim in
# lock()/tryLock() only fires for DONE owners, so a CAUGHT exception that
# unwinds past the critical section (or a plain return-without-unlock) used
# to wedge the lock forever while the owning coroutine kept running - every
# later lock()/tryLock() failed and the guarding structure (a timer heap, a
# cache map) silently starved. PopFrame now releases entries whose
# acquisition frame is gone: transferred to queued waiters (FIFO) or freed.

import time

m = mutex()

function LockAndThrow() {
    m.lock()
    throw RuntimeError("boom from inside the critical section")
}

function LockAndReturn() {
    m.lock()
    return "no unlock"
}

# --- Shape 1: exception unwinds past the critical section, caught above ---
# The lock() ran in LockAndThrow's own frame; the unwind pops that frame, so
# the release fires and the SAME coroutine can lock again immediately.
caught = 0
try {
    LockAndThrow()
    assert(false, "LockAndThrow must throw")
} catch e {
    assert(e.message.contains("boom"), "unexpected error: " + e.message)
    caught = caught + 1
}
assert(caught == 1, "exception must be caught with the coroutine alive")

m.lock()
m.unlock()

# --- Shape 2: normal return without unlock - the lock OUTLIVES the helper
# frame by contract (acquire-in-helper, use-in-caller is a legal idiom, so
# only exception unwinds release). The caller inherits ownership.
r = LockAndReturn()
assert(r == "no unlock", "LockAndReturn must return")

m.unlock()
m.lock()
m.unlock()

# --- Shape 3: the release transfers ownership to a queued waiter (FIFO) ---
tDone = channel(1)
wGot = channel(1)
holding = channel(1)

function Waiter() {
    m.lock()
    m.unlock()
    wGot.send(1)
    return "got"
}

# The lock lives in THIS helper frame: the unwind pops it, so the release
# fires while the waiter is still queued on the mutex.
function LockHoldAndThrow() {
    m.lock()
    holding.send(1)
    time.sleep(0.2)
    throw RuntimeError("boom from inside the critical section")
}

function Thrower() {
    try {
        LockHoldAndThrow()
    } catch e {
        assert(e.message.contains("boom"), "thrower catch: " + e.message)
    }
    # The coroutine SURVIVED the unwind: the lock was released on frame exit,
    # so a fresh acquire here must not block or depend on a dead-owner pass.
    m.lock()
    m.unlock()
    tDone.send(1)
    return "done"
}

t2 = co Thrower()
assert(holding.recv(3000) == 1, "thrower must hold the lock before the waiter starts")
w = co Waiter()
spins = 0
while w.state != "waiting" && spins < 500000 {
    spins = spins + 1
}
assert(w.state == "waiting", "waiter must park on the held mutex")
assert(wGot.recv(3000) == 1, "waiter woken by the unwind release transfer")
assert(tDone.recv(3000) == 1, "thrower completed after its catch")

# The mutex is usable by a fresh acquirer.
function Fresh() {
    m.lock()
    m.unlock()
    return "fresh"
}
f = co Fresh()
assert(f.wait(3000) == "fresh", "mutex reusable after frame-exit releases")

<: "PASS test_co_mutex_unwind_release"
