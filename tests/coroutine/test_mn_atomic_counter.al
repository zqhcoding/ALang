#!al
# Regression: atomic() read-modify-write across parallel worker threads.
# 4 coroutines each bump the same atomic counter 250 times; the final value
# must be exactly 1000. Guards the atomic RMW arbitration that replaces
# informal shared-scalar counters.
import time

ctr = atomic(0)

function Bumper(base) {
    i = 0
    while i < 250 {
        ctr.add(1)
        i = i + 1
    }
}

w1 = co Bumper(0)
w2 = co Bumper(1)
w3 = co Bumper(2)
w4 = co Bumper(3)
w1.result
w2.result
w3.result
w4.result

if ctr.get() != 1000 {
    <: "FAIL: atomic counter is " + str(ctr.get()) + " expected 1000"
    exit(1)
}
<: "PASS"
