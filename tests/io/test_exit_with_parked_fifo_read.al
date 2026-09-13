# BUG REPRO: exit() hangs forever when a coroutine is parked in a
# dual-mode read on a FIFO with no writer
#
# Description:
#   fs.readFile (dual-mode: a coroutine parks in a background-thread read)
#   on a FIFO whose open() never completes (no writer ever comes) leaves a
#   coroutine parked forever. A subsequent exit(0) prints its last output
#   and then HANGS: the process never terminates. Process exit must not
#   wait on pending dual-mode I/O -- for a terminal application this means
#   a single parked tool read makes the program unable to quit (the user's
#   terminal freezes after Ctrl-D / /exit).
#
# Observed output (output/bin/al, 3/3 runs, killed by external timeout):
#   calling exit
#   (process still alive after 10 s; timeout exit code 124)
#
# Expected output:
#   calling exit
#   (process exits immediately with exit code 0)
#
# Self-contained: stdlib only (fs/os/time).

import fs
import os
import time

# POSIX-only scenario: the parked coroutine needs a FIFO created by mkfifo(1)
# via os.popen. Windows has no writer-less FIFO equivalent (opening a pipe
# path fails immediately there), so the exit path under test cannot be
# exercised. Same guard as tests/http/test_http_serve_main_blocking.al.
if os.getEnv("OS") == "Windows_NT" {
    <: "SKIP (POSIX-only): test_exit_with_parked_fifo_read\n"
} else {

os.popen("rm -f /tmp/fl_exit_fifo_test; mkfifo /tmp/fl_exit_fifo_test")

function ParkedReader() {
    # open() on a FIFO for reading blocks until a writer appears; the
    # coroutine parks in the dual-mode background read and never returns.
    x = fs.readFile("/tmp/fl_exit_fifo_test")
    return x
}

co ParkedReader()
time.sleep(0.2)
<: "calling exit\n"
exit(0)
<: "unreachable\n"
}
