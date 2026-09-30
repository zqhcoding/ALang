# Main-coroutine dual-mode blocking pins (SPEC 13.7): the main coroutine's
# cooperative blocking must make progress whenever a waker exists. The event
# loop pumps, other coroutines schedule, sync primitives complete.
# The broken side (blocking with NO possible waker = silent deadlock, e.g.
# contended mutex lock from main) is a known defect tracked separately.
import time

# main parks on an unbuffered recv; a coroutine wakes it
ch = channel(0)
function DeferredSender(c) {
    time.sleep(0.05)
    c.send(99)
    return "sent"
}
s = co DeferredSender(ch)
assert(ch.recv() == 99, "main recv woken by coroutine send")
assert(s.result == "sent", "sender finished")

# main sends to a receiver that is parked first (handshake-pinned order)
ready = channel(0)
data = channel(0)
function ParkedReceiver(rdy, d) {
    rdy.send(1)
    v = d.recv()
    return v + 1
}
pr = co ParkedReceiver(ready, data)
ready.recv()
data.send(41)
assert(pr.wait(3000) == 42, "main send handed off to parked receiver")

# main sleeps while a gated coroutine spins: the scheduler pumps and the
# coroutine makes progress during main's cooperative sleep
gate = atomic(0)
function GatedSpin(g) {
    n = 0
    while g.get() == 0 {
        yield
        n = n + 1
    }
    return n
}
gs = co GatedSpin(gate)
time.sleep(0.05)
gate.set(1)
n = gs.result
assert(n > 0, "coro progressed during main sleep: " + str(n))

# main waits on a waitGroup completed by a coroutine
wg = waitGroup()
wg.add(2)
function WgPart(w, ms) {
    time.sleep(ms)
    w.done()
    return ms
}
wa = co WgPart(wg, 0.02)
wb = co WgPart(wg, 0.04)
wg.wait()
assert(wa.result == 0.02 && wb.result == 0.04, "waitgroup wait from main")

# uncontended mutex lock/unlock from main is instantaneous
m = mutex()
m.lock()
m.unlock()

# main waits on a coroutine blocked on its own blocking I/O (dual-mode nest)
import os
function SysSleeper() {
    os.system("sleep 0.05")
    return "sys-done"
}
sy = co SysSleeper()
assert(sy.result == "sys-done", "coro blocking I/O observed from main")

<: "PASS audit main dualmode"
