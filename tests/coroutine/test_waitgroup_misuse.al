#!al
# Positive pins: waitGroup edge behavior (SPEC 13.10).
# - done() exceeding add() raises a catchable ValueError
# - wait() on a zero counter returns immediately
# - add(-1) below zero raises ValueError (Go Add panics; SPEC 13.10 declares
#   Go consistency - the counter can never go negative)
# - a blocking wait() is woken by a coroutine's done()

wg = waitGroup()
assert(wg.wait() == void, "wait on zero counter returns immediately")

caught = false
try {
    wg.done()
    print("unreachable")
} catch e {
    caught = true
    assert(type(e).name == "ValueError", "over-done must be ValueError, got " + type(e).name)
    assert(e.message == "wg.done() called more times than wg.add()", "over-done message, got: " + e.message)
}
assert(caught, "done() exceeding add() must raise")

wg2 = waitGroup()
negCaught = false
try {
    wg2.add(-1)
    print("unreachable")
} catch e {
    negCaught = true
    assert(type(e).name == "ValueError", "add below zero must be ValueError, got " + type(e).name)
}
assert(negCaught, "add(-1) below zero must raise")
assert(wg2.wait() == void, "counter still zero after the rejected add")
print("negative counter rejected")

# blocking wait woken by a coroutine
wg3 = waitGroup()
wg3.add(1)
order = []
function WorkerW(tag) {
    wg3.done()
    order.append(tag)
    return tag
}
w1 = co WorkerW("a")
wg3.wait()
assert(w1.result == "a", "worker completed")
assert(wg3.wait() == void, "wait returns immediately after the counter reached zero")

# two waiters on the same waitGroup
wg4 = waitGroup()
wg4.add(1)
hits = 0
function SecondWaiter() {
    extern hits
    wg4.wait()
    hits += 1
    return hits
}
w2 = co SecondWaiter()
wg4.done()
assert(w2.result == 1, "coroutine waiter released when the counter hit zero")

<: "PASS: waitGroup edges"
