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
