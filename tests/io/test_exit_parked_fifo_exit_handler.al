# Edge case: exit handlers (registerExitHandler) must still run when exit() is
# called while a coroutine is parked in a dual-mode read on a FIFO with no
# writer.
#
# Verifies the SystemExit path order: parked background I/O does not prevent
# RunExitHandlers from running, and the process still exits cleanly.
#
# Expected: prints "calling exit" then "exit-handler-ran", exits with code 0,
# does not hang.
# Self-contained: stdlib only (fs/os/time).

import fs
import os
import time

os.popen("rm -f /tmp/fl_exit_fifo_eh; mkfifo /tmp/fl_exit_fifo_eh")

function ParkedReader() {
    x = fs.readFile("/tmp/fl_exit_fifo_eh")
    return x
}

function OnExit() {
    <: "exit-handler-ran\n"
}

registerExitHandler(OnExit)
co ParkedReader()
time.sleep(0.2)
<: "calling exit\n"
exit(0)
<: "unreachable\n"
