#!al
# Helper child process for test_co_stdout_lock.al.
#
# Four coroutines each emit one long marker string (400KB, far beyond the
# 64KB pipe buffer) to stdout, so each marker's single write parks
# mid-string on a full output buffer and resumes after the reader drains.
# With cooperative stdout writes serialized (one in-flight write owner at
# a time), every marker reaches stdout as ONE contiguous byte run: a
# parked write's remainder can never be separated from its prefix by
# another coroutine's output. This is the invariant TUI programs depend
# on - a split ANSI escape sequence renders as literal garbage on a
# terminal because the second half lands wherever the cursor was moved
# to in between.

import time

function Emit(tag, n) {
    s = tag.repeat(n)
    <: s + "_END\n"
}

a = co Emit("A", 90000)
b = co Emit("B", 90000)
a.result
b.result

# Second round, reversed spawn order: ownership hand-over must also work
# cleanly between subsequent writers.
c = co Emit("C", 90000)
d = co Emit("D", 90000)
c.result
d.result

<: "TAIL_OK\n"
