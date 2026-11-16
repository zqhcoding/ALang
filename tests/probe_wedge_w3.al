# Wedge probe W3: the discriminating face for the release wedge dumps.
# Child = /bin/sh trapping TERM (survives the 2s grace) while stuck writing
# to a slave whose master nobody drains. TerminateChild then SIGKILLs it,
# closes the master (hangup) and enters the blocking reap. If the SIGKILL
# or the hangup fails to unblock the stuck write, the blocking waitpid
# wedges the VM thread - the exact PtyClose -> TerminateChild+600 shape of
# every watchdog dump of the wedge family.

import pty
import sys
import time

ROUNDS = 6
i = 1
while i <= ROUNDS {
    sh = pty.spawn(["/bin/sh", "-c", "trap '' TERM; yes"], 30, 100)
    t0 = time.monotonicMs()
    sh.close()
    dt = time.monotonicMs() - t0
    print(%"round {i}: close {dt} ms")
    i += 1
}

print("done w3")
