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

# POSIX-only scenario: the parked coroutines need FIFOs created by mkfifo(1)
# via os.popen. Windows has no writer-less FIFO equivalent (opening a pipe
# path fails immediately there), so the exit path under test cannot be
# exercised. Same guard as tests/http/test_http_serve_main_blocking.al.
if os.getEnv("OS") == "Windows_NT" {
    <: "SKIP (POSIX-only): test_exit_parked_fifo_multiple\n"
} else {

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
}
