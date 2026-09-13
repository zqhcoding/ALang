# Edge case: exit(N) with a NON-ZERO code while a coroutine is parked in a
# dual-mode read on a FIFO with no writer.
#
# Verifies the parked background I/O does not block the process exit path and
# the requested exit code is relayed unchanged (SystemExit .code = 3).
#
# Expected: prints "calling exit 3", exits with code 3, does not hang.
# Self-contained: stdlib only (fs/os/time).

import fs
import os
import time

os.popen("rm -f /tmp/fl_exit_fifo_nz; mkfifo /tmp/fl_exit_fifo_nz")

function ParkedReader() {
    # open() on a FIFO for reading blocks until a writer appears; the
    # coroutine parks in the dual-mode background read and never returns.
    x = fs.readFile("/tmp/fl_exit_fifo_nz")
    return x
}

co ParkedReader()
time.sleep(0.2)
<: "calling exit 3\n"
exit(3)
<: "unreachable\n"
