#!al
# Regression: exit() must terminate the VM even when a live coroutine keeps
# requeueing itself on a worker thread. MnShutdownWorkers used to wait for
# every scheduler queue to drain before joining the workers; a busy-loop
# coroutine requeues itself forever, the queues never empty, and the process
# hung after exit() instead of returning to the OS. The fatal exit paths now
# stop the workers at the next slice boundary (drain=false) rather than
# waiting for queued work to finish.
#
# Pass condition: PASS is printed and the process exits with code 0 promptly.
# Before the fix this script hung forever right after printing PASS.

import time

function BusyLoop() {
    n = 0
    while true {
        n = n + 1
    }
}

co BusyLoop()

# Let a worker pick the coroutine up and enter its slice loop, so shutdown
# meets a provably non-empty queue and a mid-slice busy coroutine.
time.sleep(0.05)

<: "PASS"
exit(0)
<: "FAIL: exit(0) did not terminate the process"
exit(1)
