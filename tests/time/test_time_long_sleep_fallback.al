#!al
# The >49.7-day sleep fallback: sleeps beyond the uint32 millisecond timer
# range submit to the blocking pool with a full double-precision duration.
# The pool closure slept on a never-assigned field (a calloc zero), so a
# 60-day sleep completed instantly. The probe starts the long sleep and
# asserts it is still running after a real wait window - the process then
# exits while the pool worker sleeps (the queue never joins its workers,
# so the exit is immediate).

import time

longSlept = [0]
h = co function() {
    time.sleep(60.0 * 86400.0)
    longSlept[0] = 1
}
# A buggy fallback completes the coroutine within milliseconds.
try {
    h.wait(300)
    assert(longSlept[0] == 0 && false, "the 60-day sleep must not complete early")
} catch e : TimeoutError {
    # Expected: the sleeper is still parked on the pool fallback.
}
assert(longSlept[0] == 0, "the 60-day sleep must not complete early")
print("PASS time long-sleep fallback")
