# probe_stage.a - does the pty arm-then-park staging window open, and does a
# staged wake survive its context free? Runs N rounds of spawn(exiting sh) ->
# readBytes park (the pool job completes within microseconds of the Submit -
# instant EIO once the child dies) -> resume -> close. Run with AL_CO_TRACE=1:
# every [COROTRACE] unblock-staged line is a completion delivered while the
# parking thread was still RUNNING; a staged entry that later gets replayed
# against a REUSED context address is the wedge hazard shape from the terminal-pane teardown ticket.

import pty
import sys
import time

K = 200
started = time.monotonicMs()
for i : range(K) {
    sh = pty.spawn(["/bin/sh", "-c", "exit"], 30, 100)
    data = sh.readBytes(2000)
    sh.close()
}
print(%"rounds={K} ms={time.monotonicMs() - started}")
