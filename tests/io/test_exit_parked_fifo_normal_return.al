# Edge case: main() finishes with a NORMAL RETURN (no exit() call) while a
# coroutine is parked in a dual-mode read on a FIFO with no writer.
#
# The scheduler loop returns as soon as main is DONE; the parked coroutine is
# abandoned. Process teardown must not wait on the parked background read.
#
# Expected: prints "main-done", exits with code 0, does not hang.
# Self-contained: stdlib only (fs/os).

import fs
import os
import sys

# POSIX-only scenario: the parked coroutine needs a FIFO created by mkfifo(1)
# via os.popen. On Windows there is no writer-less FIFO: readFile would fail
# immediately instead of parking, so the abandoned-coroutine teardown path
# under test cannot be exercised. Same guard as
# tests/http/test_http_serve_main_blocking.al.
if sys.platform == "windows" {
  <: "SKIP (POSIX-only): test_exit_parked_fifo_normal_return\n"
} else {

os.popen("rm -f /tmp/fl_exit_fifo_nr; mkfifo /tmp/fl_exit_fifo_nr")

function ParkedReader() {
    x = fs.readFile("/tmp/fl_exit_fifo_nr")
    return x
}

co ParkedReader()
<: "main-done\n"
}
