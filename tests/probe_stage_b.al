# probe_stage_b - M:N shape: worker coros run spawn -> readBytes park ->
# close rounds while the main coro churns allocations. The pool job for an
# exiting child completes within microseconds of the Submit, racing the
# parking worker's Submit -> WAITING publication window (SIGURG preemption +
# main-coros churn). AL_CO_TRACE lines of interest:
#   unblock-staged  - completion arrived while the parking thread was RUNNING
#   teardown-replay - staged entry consumed at park teardown
#   unblock-reject(foreign) - a ctx mismatch against the pending wait slot

import pty
import sys
import time

done = {"n": 0}
errs = {"n": 0}

K = 400

function OneRound() {
    extern done
    extern errs
    sh = pty.spawn(["/bin/sh", "-c", "exit"], 30, 100)
    try {
        data = sh.readBytes(2000)
    } catch e {
        errs["n"] += 1
    }
    sh.close()
    done["n"] += 1
    return void
}

started = time.monotonicMs()
i = 0
while i < K {
    co function() {
        OneRound()
    }
    junk = {}
    j = 0
    while j < 60 {
        junk[%"k{j}"] = %"value-{j}-payload-padding-for-preemption-pressure"
        j += 1
    }
    i += 1
}

deadline = time.monotonicMs() + 30000
while done["n"] < K && time.monotonicMs() < deadline {
    time.sleep(0.01)
}
print(%"rounds={done['n']}/{K} errs={errs['n']} ms={time.monotonicMs() - started}")
