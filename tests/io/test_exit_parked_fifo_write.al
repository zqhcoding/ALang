# Edge case: exit() while a coroutine is parked in a dual-mode WRITE on a
# FIFO with no reader.
#
# fs.writeFile on a FIFO blocks in open() until a reader appears - the same
# parked-forever shape as the read case, exercising the write dispatch path
# of the blocking work queue.
#
# Expected: prints "calling exit", exits with code 0, does not hang.
# Self-contained: stdlib only (fs/os/time).

import fs
import os
import sys
import time

# POSIX-only scenario: the parked writer needs a FIFO created by mkfifo(1)
# via os.popen. On Windows there is no writer-less FIFO: writeFile would just
# create a regular file and return, so the exit path under test cannot be
# exercised. Same guard as tests/http/test_http_serve_main_blocking.al.
if sys.platform == "windows" {
  <: "SKIP (POSIX-only): test_exit_parked_fifo_write\n"
} else {

os.popen("rm -f /tmp/fl_exit_fifo_wr; mkfifo /tmp/fl_exit_fifo_wr")

function ParkedWriter() {
    # open() on a FIFO for writing blocks until a reader appears; the
    # coroutine parks in the dual-mode background write and never returns.
    fs.writeFile("/tmp/fl_exit_fifo_wr", "payload")
}

co ParkedWriter()
time.sleep(0.2)
<: "calling exit\n"
exit(0)
<: "unreachable\n"
}
