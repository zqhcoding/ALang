#!al
# FIFO open + read under GC pressure (wait-point end-to-end guard): fs.open
# on a FIFO blocks in open(2) until a writer arrives, and file.read waits
# for data - both are inline blocking syscalls on the executor thread, both
# wrapped in the native wait-point protocol. While the reader worker sits in
# the blocked open, the main coroutine churns allocations to force GC
# barrier rounds: each round must complete (the blocked worker counts as
# quiescent). Without the wrapping the quorum stalls and the watchdog
# (AL_VM_WATCHDOG_TIMEOUT=2, pinned via this test's .env) aborts the process
# inside the 2.5s churn window - a completed run is the green signal.
#
# POSIX only: FIFOs are the deterministic unbounded-block shape; Windows
# named pipes have their own semantics (no coverage here).

import os
import fs
import time
import sys

if sys.platform == "windows" {
    <: "SKIP: mkfifo/FIFO semantics are POSIX-only\n"
    exit(0)
}

if os.getEnv("AL_VM_WATCHDOG_TIMEOUT") == "" {
    <: "SKIP: run through the suite runner (needs AL_VM_WATCHDOG_TIMEOUT=2)\n"
    exit(0)
}
if os.getEnv("AL_CO_MAXPROCS") == "1" {
    # The shape requires two executors: the reader blocks its executor inside
    # the FIFO open while the main coroutine churns. In single-worker mode the
    # blocked open would occupy the ONLY executor thread - the churn and the
    # writer could never run (a test-design property, not a runtime defect:
    # with one executor there is no quorum to stall either).
    <: "SKIP: single-worker mode has no second executor to churn while the reader blocks\n"
    exit(0)
}
if os.getEnv("AL_CO_MN") == "0" {
    # Same property for the single-worker FORM (AL_CO_MN=0, the suite's
    # Single-Worker Round): the runtime never promotes, so the reader's
    # blocked open occupies the only executor and the writer's os.system
    # submission starves behind it. The shape is meaningless there.
    <: "SKIP: AL_CO_MN=0 never promotes - no second executor for the reader/churn shape\n"
    exit(0)
}

fifo = "/tmp/al_fifo_wait_point_guard." + str(os.pid())
if fs.exists(fifo) {
    fs.removeFile(fifo)
}

# mkfifo runs on a pool thread (os.system parks) - the executor is free.
rc = os.system("mkfifo " + fifo)
assert(rc == 0, "mkfifo failed: " + str(rc))

payload = "hello-fifo-wait-point"

readerDone = channel(1)
readerResult = channel(1)

co function() {
    # Blocks in open(2) until the writer side opens - the wrapped syscall.
    # The fixed-count read path is FIFO-safe (the to-EOF path seeks, which a
    # pipe rejects); fread returns at the writer's close (EOF).
    f = fs.open(fifo, "r")
    data = f.read(65536)
    f.close()
    readerResult.send(data)
    readerDone.send(1)
}

# GC pressure window: barrier rounds fire while the reader blocks in
# open(2). Without the wait point the first round stalls the quorum and the
# watchdog aborts here.
t0 = time.monotonicMs()
scratch = []
i = 0
while time.monotonicMs() - t0 < 2500 {
    scratch.append(%"churn-{i}")
    if scratch.len > 2000 {
        scratch = []
    }
    i += 1
}

# Writer arrives on a pool thread: its open("w") completes the FIFO
# rendezvous with the reader's blocked open("r").
rc = os.system("printf '" + payload + "' > " + fifo)
assert(rc == 0, "writer failed: " + str(rc))

readerDone.recv(30000)
data = readerResult.recv(30000)

assert(data == payload, "fifo content mismatch: got '" + data + "'")

fs.removeFile(fifo)

<: "PASS test_fs_fifo_wait_point"
