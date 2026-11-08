#!al
# SPEC 14.10: waitGroup -- coroutine synchronization
# waitGroup() creates a WaitGroup; add(n)/done()/wait() synchronize coroutines.

import time

function Worker(id, wg) {
  time.sleep(0.001)
  wg.done()
}

wg = waitGroup()
wg.add(2)
co Worker(1, wg)
co Worker(2, wg)
wg.wait()
<: "waitGroup spec OK"

# add() with a negative delta that brings the counter to zero releases the
# waiters, same as done() (Go sync.WaitGroup.Add semantics).
wg2 = waitGroup()
wg2.add(1)
function Adder(wg) {
  yield
  wg.add(-1)
}
co Adder(wg2)
wg2.wait()
<: "add negative delta wakes waiters"

# Fault-counter contract (14.10 rule 5): a coroutine that faults before its
# done() leaks the counter unit - the fault stays observable through the
# handle, the bare counter can only be drained via the timeout form, and a
# manual done() returns the group to a waitable zero.
function Faulty() {
  x = void
  print(x.y)
}
wg3 = waitGroup()
wg3.add(1)
h = co Faulty()
sawFault = false
try {
  h.wait(5000)
} catch e {
  sawFault = true
}
assert(sawFault, "fault rethrown through the handle")
timedOut = false
try {
  wg3.wait(200)
} catch e : TimeoutError {
  timedOut = true
}
assert(timedOut, "faulted coroutine leaks the counter unit")
wg3.done()
wg3.wait()
<: "fault counter contract pinned"
