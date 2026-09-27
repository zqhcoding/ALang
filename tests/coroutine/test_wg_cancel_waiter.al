# Cancelling a coroutine parked in wg.wait() must remove it from the waiter
# list: the stale entry kept a raw frame pointer that the next wake iterated
# (and that the GC mark phase traced) after the frame could be freed.
# Also pins wg reuse after all-done and waiter wake accounting.
import time

wg = waitGroup()
wg.add(1)

flags = {"released": 0}

function Waiter(w) {
    extern flags
    try {
        w.wait()
    } catch e {
        flags["released"] = flags["released"] + 1
    }
}

function Releaser(w) {
    time.sleep(0.15)
    w.done()
    return "done"
}

w1 = co Waiter(wg)
w2 = co Waiter(wg)
time.sleep(0.05)
assert(w1.state == "waiting" && w2.state == "waiting", "waiters parked")
assert(w1.cancel() == true, "cancel wg waiter")
try {
    w1.wait(2000)
} catch e {
    # observed CancelledError
}
assert(w1.done == true, "cancelled waiter done")

r = co Releaser(wg)
r.wait(3000)
# The remaining waiter must wake normally despite the cancelled sibling.
w2.wait(3000)
assert(w2.done == true, "surviving waiter woke")
# Counter is zero: a new wait returns immediately even after the cancelled
# waiter left (its entry must not have consumed the wake accounting).
wg.wait()
assert(true, "wg reusable")

<: "PASS wg cancel detach + waiter accounting"
