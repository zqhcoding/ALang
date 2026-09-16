#!al
# SPEC §13.10: waitGroup — coroutine synchronization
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
