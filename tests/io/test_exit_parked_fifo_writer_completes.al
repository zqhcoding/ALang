# Edge case: the parked read COMPLETES before exit() - a writer appears on
# the FIFO while the coroutine is parked, the dual-mode read returns data,
# and only then does main call exit(0).
#
# Verifies the normal completion path is intact: a writer arriving during a
# parked read still unblocks the coroutine and delivers the written bytes
# (regression guard for the exit-hang fix - the fix must not discard pending
# completions).
#
# Results cross the coroutine boundary via a shared list (method calls mutate
# the shared object; plain name assignment inside a coroutine binds locally
# and is not visible to main).
#
# Expected: prints "read-ok: hello-fifo", exits with code 0.
# Self-contained: stdlib only (fs/os/time).

import fs
import os
import sys
import time

# POSIX-only scenario: the rendezvous needs a FIFO created by mkfifo(1) via
# os.popen. Windows has no writer-less FIFO equivalent (opening a pipe path
# fails immediately there), so the parked-read completion path under test
# cannot be exercised. Same guard as
# tests/http/test_http_serve_main_blocking.al.
if sys.platform == "windows" {
  <: "SKIP (POSIX-only): test_exit_parked_fifo_writer_completes\n"
} else {

os.popen("rm -f /tmp/fl_exit_fifo_wc; mkfifo /tmp/fl_exit_fifo_wc")

resultBox = []

function Reader() {
    resultBox.push(fs.readFile("/tmp/fl_exit_fifo_wc"))
}

# Spawn the writer detached from popen's command pipe: its stdio is fully
# redirected to /dev/null so it does not hold the pipe's write end (the popen
# fgets loop would otherwise wait for the blocked child), and the outer shell
# exits immediately, leaving the child blocked in open() until the reader
# below appears.
os.popen("sh -c 'printf hello-fifo > /tmp/fl_exit_fifo_wc' < /dev/null > /dev/null 2>&1 &")

co Reader()
time.sleep(1.0)
assert(len(resultBox) == 1)
assert(resultBox[0] == "hello-fifo")
<: %"read-ok: {resultBox[0]}\n"
exit(0)
}
