# Pin: the MAIN coroutine contending on a held mutex raises RuntimeError
# immediately (SPEC 13.13.1) instead of parking forever - the old guard
# compared against nullptr and never fired once main became a coroutine
# frame. A sub-coroutine contending still parks (and is covered by the
# all-asleep check when no unlocker exists).

import time

m = mutex()
m.lock()

# Sub-coroutine parks on the lock (legal park; the lock is held by main).
grabbed = channel(1)
co function() {
  m.lock()
  grabbed.send(1)
}
time.sleep(0.05)

# Main contention -> RuntimeError, and the queued sub-coroutine is untouched.
r = "no-throw"
try {
  m.lock()
} catch e {
  r = type(e).name
}
assert(r == "RuntimeError", "main mutex contention: " + r)

# The sub-coroutine's waiter entry survived the failed main attempt: after
# unlock the FIFO transfer hands the lock to it.
m.unlock()
assert(grabbed.recv() == 1, "queued sub-coroutine did not acquire after unlock")

# Non-contended main lock stays legal (fast path).
m2 = mutex()
m2.lock()
m2.unlock()

print("PASS main coroutine mutex contention guard")
