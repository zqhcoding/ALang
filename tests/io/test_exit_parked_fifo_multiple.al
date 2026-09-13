# Edge case: MULTIPLE coroutines parked in dual-mode reads on different FIFOs
# (each with no writer) followed by exit(0).
#
# Verifies the exit path is independent of how many background reads are
# parked (each Submit occupies one blocking-work-queue worker).
#
# Expected: prints "calling exit", exits with code 0, does not hang.
# Self-contained: stdlib only (fs/os/time).

import fs
import os
import time

os.popen("rm -f /tmp/fl_exit_fifo_m1 /tmp/fl_exit_fifo_m2; mkfifo /tmp/fl_exit_fifo_m1 /tmp/fl_exit_fifo_m2")

function ParkedReader(path) {
    x = fs.readFile(path)
    return x
}

co ParkedReader("/tmp/fl_exit_fifo_m1")
co ParkedReader("/tmp/fl_exit_fifo_m2")
time.sleep(0.2)
<: "calling exit\n"
exit(0)
<: "unreachable\n"
