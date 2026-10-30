# SPEC 13.13.1 mutex frame-unwind release contract: an exception unwinding
# past the critical section releases the mutex registered on the discarded
# acquisition frame (FIFO transfer to waiters, or freed); a NORMAL return
# must NOT release - a lock acquired in a helper frame outlives it by
# contract (the caller runs the critical section and unlocks).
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

# Exception unwinds past the critical section: the SAME coroutine can lock
# again immediately (the unwind released the registration).
caught = 0
try {
    LockAndThrow()
    assert(false, "LockAndThrow must throw")
} catch e {
    assert(e.message.contains("boom"), "unexpected error: " + e.message)
    caught = caught + 1
}
assert(caught == 1, "exception caught with the coroutine alive")
m.lock()
m.unlock()

# Normal return without unlock: the lock OUTLIVES the helper frame by
# contract (acquire-in-helper, use-in-caller is a legal idiom, so only
# exception unwinds release). The caller inherits ownership: the SAME
# coroutine's unlock() succeeds (a spurious release at the helper's return
# would make this unlock raise "non-owner").
r = LockAndReturn()
assert(r == "no unlock", "LockAndReturn must return")
m.unlock()
m.lock()
m.unlock()

<: "PASS"
