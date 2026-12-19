#!al
# Guard: cancelling a yield-parked coroutine under plain stress scheduling
# (AL_CO_SCHED_STRESS=on without AL_CO_MN=2) must deliver the CancelledError
# into the body's own catch within the one-slice budget. The freeze valve used
# to hold the injection for its full 2s window and surface the error as an
# unhandled coroutine fault. Run this file with AL_CO_SCHED_STRESS=on to
# exercise the failing environment.
import time

w = [0]
observed = [0]
target = co function() {
    while true {
        try {
            yield
        } catch e : CancelledError {
            observed[0] = 1
            return
        }
        w[0] = w[0] + 1
    }
}
t0 = time.monotonic()
time.sleep(0.1)
target.cancel()
deadline = time.monotonic() + 2.0
while observed[0] == 0 && time.monotonic() < deadline {
    time.sleep(0.02)
}
dt = time.monotonic() - t0
assert(observed[0] == 1, "cancel lands inside the body within the budget, took: " + str(dt))
assert(dt < 0.8, "cancel lands within a slice budget, took: " + str(dt))
println("PASS yield-parked cancel stress")
