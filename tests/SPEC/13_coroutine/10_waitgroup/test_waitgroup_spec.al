#!al
# SPEC §13.10: waitGroup — coroutine synchronization
# waitGroup() creates a WaitGroup; add(n)/done()/wait() synchronize coroutines.

import net

function worker(id, wg) {
  net.sleep(1)
  wg.done()
}

wg = waitGroup()
wg.add(2)
co worker(1, wg)
co worker(2, wg)
wg.wait()
<: "waitGroup spec OK"
