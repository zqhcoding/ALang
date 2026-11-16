# Wedge probe W4: close-vs-in-flight-pool-read. A parked readBytes job holds
# the master open-file description alive from a pool thread while the main
# coro closes the pty. close(fd) then releases only the descriptor number -
# the tty hangup waits for the LAST reference, so a child stuck in a tty
# write (or its exit-path flush) never sees EIO and the close path's
# blocking reap can wait forever. This is the app's PumpLoop x CloseActive
# shape; a wedge (close never returning) reproduces the wedge face from the terminal-pane teardown ticket.

import pty
import sys
import time

done = {"n": 0}
ROUNDS = 10
i = 1
while i <= ROUNDS {
    sh = pty.spawn(["/bin/sh"], 30, 100)
    sh.write("yes\n")
    co function() {
        sh.readBytes(4096)
        done["n"] += 1
    }
    time.sleep(0.05)
    t0 = time.monotonicMs()
    sh.close()
    dt = time.monotonicMs() - t0
    print(%"round {i}: close {dt} ms (reaped {done['n']}/{i})")
    i += 1
}

print("done w4")
