#!al
# Regression: stdin-parked coroutines are registered in stdinBlockedCoros_
# with no per-frame erase anywhere - neither the cancel injection nor the
# DONE bookkeeping removes the entry, so a cancelled stdin reader left a
# dangling raw frame pointer in the registry. The frame was freed as soon
# as its handle dropped, and the next feedInput then called CoroUnblock on
# freed memory (UAF) or on an innocent coroutine whose slab slot got
# reused (stolen or corrupted wake). Cancelling a stdin reader must erase
# its registry entry; subsequent readers must see every fed line exactly
# once.
#
# The child (test_co_stdin_cancel_parked_child.al) runs with a live but
# empty pipe on stdin ("sleep 8 |") so its reader genuinely parks; the
# child cancels one reader, drops its handle, parks four fresh readers and
# feeds four lines. The stale registry entry must not consume or corrupt
# any wake.
#
# POSIX only: the child's stdin is built with a shell pipeline. Windows
# keeps the console input path and skips this scenario.

import os
import sys

if sys.platform == "windows" {
    <: "SKIP: POSIX-only test (pipe stdin via shell pipeline)\n"
    exit(0)
}

selfPath = sys.argv[0]
parts = selfPath.split("/")
parts.pop(parts.len - 1)
childPath = parts.join("/") + "/test_co_stdin_cancel_parked_child.al"

out = os.popen("sleep 8 | " + sys.executable + " " + childPath + " go", "r")

assert(out.find("PASS: stdin cancel registry clean") >= 0, "child failed: " + out)

<: "PASS test_co_stdin_cancel_parked\n"
