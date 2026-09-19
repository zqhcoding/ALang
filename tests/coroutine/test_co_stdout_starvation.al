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

# Windows argv[0] carries backslash separators; find the real directory by
# taking whichever separator wins, instead of splitting on "/" only.
selfPath = sys.argv[0]
sepPos = selfPath.rfind("/")
altPos = selfPath.rfind("\\")
if altPos > sepPos { sepPos = altPos }
dir = "."
if sepPos > 0 { dir = selfPath.slice(0, sepPos) }
child = sys.executable + " " + dir + "/test_co_stdout_starvation_writer.al"

out = os.popen(child, "r")
assert(out.len > 1000000)
assert(out.endsWith("TAIL_OK\n"))
assert(out.startsWith("W"))

<: "stdout starvation tests passed\n"
