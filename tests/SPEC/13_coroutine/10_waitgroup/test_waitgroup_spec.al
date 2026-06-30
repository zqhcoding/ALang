#!al
# SPEC §13.10: waitGroup — coroutine synchronization
# waitGroup() creates a WaitGroup; add(n)/done()/wait() synchronize coroutines.

import time

function worker(id, wg) {
  time.sleep(1)
  wg.done()
}

wg = waitGroup()
wg.add(2)
co worker(1, wg)
co worker(2, wg)
wg.wait()
<: "waitGroup spec OK"
