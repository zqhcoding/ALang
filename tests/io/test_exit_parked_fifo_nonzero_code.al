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

# POSIX-only scenario: the parked coroutine needs a FIFO created by mkfifo(1)
# via os.popen. Windows has no writer-less FIFO equivalent (opening a pipe
# path fails immediately there), so the exit path under test cannot be
# exercised. Same guard as tests/http/test_http_serve_main_blocking.al.
if os.getEnv("OS") == "Windows_NT" {
    <: "SKIP (POSIX-only): test_exit_parked_fifo_nonzero_code\n"
} else {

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
}
