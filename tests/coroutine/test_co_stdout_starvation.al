#!al
# Test: a stdout write parked on a full output buffer resumes even when
# another coroutine keeps the scheduler continuously busy (no idle rounds).
#
# Regression for the stdout starvation class: with coroutine activity
# continuous (some coroutine executes instructions every round), the join
# pump takes its "work happened" branch and never blocks on the event
# loop, so a parked write's fd-writability wakeup used to be starved and
# the parked write never resumed. The pump now runs a time-gated blocking
# event pass whenever stdout parks exist, firing the writability wakeup.
#
# The writer parks mid-string (1.5MB through a 64KB pipe) while a busy
# counter spins instructions in parallel; the reader (os.popen) drains.
# The parked write must complete: the pipe content must end with the
# exact tail marker.

import os
import sys

parts = sys.argv[0].split("/")
parts.pop(parts.len - 1)
child = sys.executable + " " + parts.join("/") + "/test_co_stdout_starvation_writer.al"

out = os.popen(child, "r")
assert(out.len > 1000000)
assert(out.endsWith("TAIL_OK\n"))
assert(out.startsWith("W"))

<: "stdout starvation tests passed\n"
