# waitGroup contract pins (SPEC 13.10): zero-counter wait, underflow error,
# negative delta crossing zero, multiple waiters, reuse after drain.
# Excluded here (known defect, see reviews/issues/): add() with a negative
# delta below zero silently drives the counter negative (Go panics there).
import time

# wait on a zero counter returns immediately
wg0 = waitGroup()
wg0.wait()

# done() over-adds -> ValueError
wg = waitGroup()
try {
    wg.done()
    assert(false, "done underflow must throw")
} catch e {
    assert(type(e).name == "ValueError", "underflow: " + type(e).name)
}

# negative delta crossing zero wakes waiters (Go Add semantics)
wg2 = waitGroup()
wg2.add(2)
wg2.add(-2)
wg2.wait()

# add requires an int
try {
    wg2.add("x")
    assert(false, "add non-int must throw")
} catch e {
    assert(type(e).name == "TypeError", "add non-int: " + type(e).name)
}

# multiple waiters all wake on the single done()
wg3 = waitGroup()
wg3.add(1)
woke = []
function WgWaiter(w, id) {
    extern woke
    w.wait()
    woke.append(id)
    return id
}
ws = [co WgWaiter(wg3, 1), co WgWaiter(wg3, 2), co WgWaiter(wg3, 3)]
time.sleep(0.02)
assert(woke.len == 0, "waiters parked before done()")
wg3.done()
r3 = waitAll(ws)
assert(woke.len == 3, "all waiters woke, got " + str(woke.len))
assert(r3.len == 3 && r3[0] == 1 && r3[1] == 2 && r3[2] == 3, "waiter results in order")

# add while waiters are parked (dynamic work), then drain
wg4 = waitGroup()
wg4.add(1)
function LateAdder(w) {
    w.add(1)
    time.sleep(0.02)
    w.done()
    w.done()
    return "added"
}
la = co LateAdder(wg4)
lw = co WgWaiter(wg4, 9)
assert(lw.wait(3000) == 9, "waiter woke after dynamic add/drain")
assert(la.wait(3000) == "added", "late adder finished")

# reuse after the counter returns to zero
wg5 = waitGroup()
wg5.add(1)
wg5.done()
wg5.wait()
wg5.add(1)
function Finisher(w) {
    time.sleep(0.01)
    w.done()
    return 9
}
f5 = co Finisher(wg5)
wg5.wait()
assert(f5.result == 9, "waitGroup reusable after drain")

<: "PASS audit waitgroup"
