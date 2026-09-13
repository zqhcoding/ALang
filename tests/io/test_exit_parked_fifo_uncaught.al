# Edge case: an UNCAUGHT exception terminates the process while a coroutine
# is parked in a dual-mode read on a FIFO with no writer.
#
# The unhandled-exception path (report + exit(EXIT_FAILURE)) must not wait on
# the parked background read either.
#
# Expected: the error report mentions "boom with parked reader", exits with
# code 1, does not hang.
# Self-contained: stdlib only (fs/os/time).

import fs
import os
import sys
import time

# POSIX-only scenario: the parked coroutine needs a FIFO created by mkfifo(1)
# via os.popen. Windows has no writer-less FIFO equivalent (opening a pipe
# path fails immediately there), so the exit path under test cannot be
# exercised. Same guard as tests/http/test_http_serve_main_blocking.al.
if sys.platform == "windows" {
  <: "SKIP (POSIX-only): test_exit_parked_fifo_uncaught\n"
} else {

os.popen("rm -f /tmp/fl_exit_fifo_ue; mkfifo /tmp/fl_exit_fifo_ue")

function ParkedReader() {
    x = fs.readFile("/tmp/fl_exit_fifo_ue")
    return x
}

co ParkedReader()
time.sleep(0.2)
throw "boom with parked reader"
}
