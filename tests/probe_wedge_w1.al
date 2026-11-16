# Repro probe for the close-vs-stuck-writer wedge: spawn an infinite pty
# writer whose slave-side output nobody reads, then close it. TerminateChild
# should SIGTERM (interrupt the stuck write), reap within the 50ms pacing,
# and stay bounded around ~2s in the worst (SIGKILL + master hangup) case.
# A wedge here means the blocking reap in the close path can exceed every
# bound - the VM-thread wedge shape from the terminal-pane teardown ticket (probe writes its own timing).

import pty
import sys
import time

ROUNDS = 12
worst = 0.0
i = 1
while i <= ROUNDS {
    sh = pty.spawn(["/bin/sh", "-c", "yes"], 30, 100)
    t0 = time.monotonicMs()
    sh.close()
    dt = time.monotonicMs() - t0
    if dt > worst {
        worst = dt
    }
    print(%"round {i}: close {dt} ms (worst {worst} ms)")
    i += 1
}

print(%"done rounds={ROUNDS} worst={worst} ms")
