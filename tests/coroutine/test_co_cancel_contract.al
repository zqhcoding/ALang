# Cooperative cancellation contract pins (SPEC 13.2.3): cancel return
# values across states, injection at the next dispatch point (catchable),
# parked-waiter detachment leaving resources usable, finally running.
# Deterministic by construction: a gated yield-loop cannot finish before
# the gate opens, so cancel() is always observed by a live coroutine.
import os
import time

# cancel of a live yield-looping coroutine: true + CancelledError injection
gate = atomic(0)
function GatedYielder(g) {
    try {
        while g.get() == 0 {
            yield
        }
        return "finished"
    } catch e {
        return "cancelled:" + type(e).name
    }
}
y = co GatedYielder(gate)
time.sleep(0.02)
assert(y.cancel() == true, "cancel of a live coroutine returns true")
gate.set(1)
r = y.wait(3000)
assert(r == "cancelled:CancelledError", "cancel injected at next dispatch, got " + str(r))
assert(y.cancel() == false, "cancel after completion returns false")

# cancel of a READY (never-dispatched) coroutine: the fault is observable.
# Under stress scheduling the coroutine may complete before cancel() lands;
# the contract covers both outcomes deterministically: cancel()==true means
# the cancellation WILL be observed (a cancel that lands after the body
# finished but before DONE discards the result - honest delivery), and
# cancel()==false means the coroutine already completed and delivers its
# result.
function Quick() {
    return 1
}
y2 = co Quick()
cancelled = y2.cancel()
if cancelled == true {
    try {
        y2.result
        assert(false, "cancelled coroutine must not deliver a result")
    } catch e {
        assert(type(e).name == "CancelledError", "ready-cancel rethrow: " + type(e).name)
    }
} else {
    assert(y2.result == 1, "coro that finished before cancel delivers its result")
}

# cancel of a coroutine parked on mutex.lock: waiter detached, mutex usable
mm = mutex()
mm.lock()
function MutexWaiter(mx) {
    try {
        mx.lock()
        mx.unlock()
        return "got-lock"
    } catch e {
        return "cancelled-waiting:" + type(e).name
    }
}
mw = co MutexWaiter(mm)
time.sleep(0.02)
assert(mw.cancel() == true, "cancel of a mutex-parked coroutine")
assert(mw.wait(3000) == "cancelled-waiting:CancelledError", "mutex waiter cancelled")
mm.unlock()
mu2 = mutex()
mu2.lock()
mu2.unlock()

# cancel of a coroutine parked on waitGroup.wait
wgc = waitGroup()
wgc.add(1)
function WgPark(w) {
    try {
        w.wait()
        return "wg-done"
    } catch e {
        return "cancelled-wg:" + type(e).name
    }
}
wc = co WgPark(wgc)
time.sleep(0.02)
assert(wc.cancel() == true, "cancel of a waitgroup-parked coroutine")
assert(wc.wait(3000) == "cancelled-wg:CancelledError", "waitgroup waiter cancelled")
wgc.done()

# cancel of a coroutine parked in channelSelect: select detached, channel fine
chA = channel(0)
function SelPark(ch) {
    try {
        channelSelect([[ch, "recv"]], 5000)
        return "sel-ready"
    } catch e {
        return "cancelled-sel:" + type(e).name
    }
}
sc = co SelPark(chA)
time.sleep(0.02)
assert(sc.cancel() == true, "cancel of a select-parked coroutine")
assert(sc.wait(3000) == "cancelled-sel:CancelledError", "select waiter cancelled")
chB = channel(1)
chB.send(5)
assert(chB.recv() == 5, "channel usable after a select cancel")

# CancelledError is a RuntimeError subclass and finally still runs
logc = []
function CancelCatchFinally() {
    extern logc
    try {
        time.sleep(5)
        return "never"
    } catch e : RuntimeError {
        logc.append("catch:" + type(e).name)
    } finally {
        logc.append("fin")
    }
    return "handled"
}
cf = co CancelCatchFinally()
time.sleep(0.02)
assert(cf.cancel() == true, "cancel of the sleeping coroutine")
assert(cf.wait(3000) == "handled", "cancel caught by RuntimeError parent")
assert(logc.len == 2 && logc[0] == "catch:CancelledError" && logc[1] == "fin", "catch+finally order")

<: "PASS audit cancel"
