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

# POSIX-only scenario: the parked coroutine needs a FIFO created by mkfifo(1)
# via os.popen. Windows has no writer-less FIFO equivalent (opening a pipe
# path fails immediately there), so the exit path under test cannot be
# exercised. Same guard as tests/http/test_http_serve_main_blocking.al.
if os.getEnv("OS") == "Windows_NT" {
    <: "SKIP (POSIX-only): test_exit_parked_fifo_exit_handler\n"
} else {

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
}
