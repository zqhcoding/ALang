#!al
# Fixture app for the stdout cancel-wakeup guard: four writers churn
# multi-chunk stdout writes under a full pty buffer (park on EAGAIN, wake on
# partial drains, re-park) while the main coroutine cancels them all
# mid-churn and then performs its own final write. Every cancellation must
# not strand the surviving waiters or the final writer: the app exits 0
# within its deadline; exit 3 marks a stranded wake (the watchdog-kill face
# of the stdout wakeup chain).
import time
import os

setRawMode(true)

payload = ""
k = 0
while k < 2048 {
    payload = payload + "x"
    k += 1
}

handles = []

function Writer(id) {
    i = 0
    while i < 500 {
        <: %"W{id}#{i}:{payload}\n"
        i += 1
    }
    return id
}

function Sleeper() {
    i = 0
    while i < 300 {
        time.sleep(0.02)
        i += 1
    }
    return 0
}

j = 0
while j < 4 {
    handles.append(co Writer(j))
    j += 1
}
co Sleeper()

# Let the writers park/drain/re-park under backpressure, then cancel them
# all mid-churn fire-and-forget (their slices die later, while the main
# coroutine is parked in its own write - the interleave that exercised the
# pre-fix strand).
time.sleep(0.8)
j = 0
while j < handles.len {
    handles[j].cancel()
    j += 1
}

# The main coroutine's own final write must still complete (no stranded
# wakeup from the cancelled writers' reaping). Only after it completes are
# the cancellation faults observed, so no fault stays unobserved at exit.
deadline = time.timeMs() + 6000
<: "main-exit\n"
j = 0
while j < handles.len {
    try {
        handles[j].wait(3000)
    } catch e {
        # Cancelled writer: expected.
    }
    j += 1
}
setRawMode(false)
exit(0)
