# Wedge probe: the pty close path vs a SIGTERM-ignoring child. interactive /bin/sh ignores SIGTERM by POSIX convention,
# so the close path must run the full 2s grace + SIGKILL + master hangup +
# blocking reap. With an endless writer installed and nobody draining the
# master, the child sits in a full-slave-buffer write. Bounded close here is
# ~2.1s per round; a wedge (or >> 2.5s) means the SIGKILL + hangup failed to
# produce a reapable child - the release-build wedge face of that ticket.

import pty
import sys
import time

ROUNDS = 8
i = 1
while i <= ROUNDS {
    sh = pty.spawn(["/bin/sh"], 30, 100)
    sh.write("yes\n")
    t0 = time.monotonicMs()
    sh.close()
    dt = time.monotonicMs() - t0
    print(%"round {i}: close {dt} ms")
    i += 1
}

print("done")
