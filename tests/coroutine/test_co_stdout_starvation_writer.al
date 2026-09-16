#!al
# Helper child process for test_co_stdout_starvation.al.
#
# A busy counter coroutine executes instructions continuously (never
# idles) while the writer coroutine's huge single write parks mid-string
# on the full output pipe. The stdout starvation guard in the join pump
# must still deliver the parked write's fd-writability wakeup.
#
# The writer sleeps once before its heavy phase so the co-expression
# priming returns first (a park inside the priming window strands the
# main coroutine - documented pre-existing behavior).

import time

function Emit() {
    time.sleep(0.05)
    s = "W".repeat(1500000)
    <: s
}

function Busy() {
    time.sleep(0.05)
    x = 0
    while x < 30000000 {
        x = x + 1
    }
    return x
}

w = co Emit()
b = co Busy()

w.result
b.result

<: "TAIL_OK\n"
