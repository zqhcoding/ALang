# Regression (stale park registration): mutex.lock() pushed its waiter
# entry BEFORE CoroBlock, and a CoroBlock refusal (blocking inside a nested
# native callback - here a list.map() callback) left the entry registered.
# The holder's later unlock() transferred ownership to that stale entry,
# which the victim can never consume (it is no longer parked on the mutex),
# so the mutex wedged forever and every later locker timed out. Every park
# site must unwind its registration when CoroBlock refuses.

import time

m = mutex()
arr = [1, 2, 3]

holder = co function() {
    m.lock()
    time.sleep(0.2)
    m.unlock()
    return "held"
}

# The victim parks on the held mutex inside the nested native callback:
# the entry is pushed, CoroBlock refuses, and the catch swallows the clear
# nested-yield error. The callback then spins past the holder's unlock so
# the victim is alive-but-not-waiting when the stale transfer lands.
victim = co function() {
    got = ""
    r = arr.map(function(x) {
        try {
            m.lock()
            m.unlock()
        } catch e {
            got = type(e).name
        }
        t0 = time.timeMs()
        while time.timeMs() - t0 < 250 {
        }
        return x
    })
    return got
}

time.sleep(0.4)

# Fresh acquirer: red = TimeoutError (the stale transfer wedged the mutex).
f = co function() {
    m.lock()
    m.unlock()
    return "ok"
}
r = f.wait(2000)
assert(r == "ok", "mutex must stay usable after a refused nested park (got " + str(r) + ")")

<: "PASS test_co_mutex_stale_waiter_nested_block"
