#!al
# Test: wg.add() with a negative delta that brings the counter to zero must
# release waiters (Go sync.WaitGroup semantics).
#
# done() decrements and wakes, but add() only adjusted the counter: a waiter
# parked in wg.wait() was never woken when add(-n) crossed the counter to
# zero, so the whole VM blocked forever on an event loop with no event
# sources. This test would time out before the fix; now the main coroutine
# is released and the waker's result is observable.

function WakerFn(wg) {
    yield       # let the main coroutine park on wg.wait() first
    wg.add(-1)  # counter 1 -> 0: must release waiters like done()
    return "w"
}

wg = waitGroup()
wg.add(1)
wk = co WakerFn(wg)
wg.wait()
<: "waiter released"
r = wk.result
assert(r == "w", %"waker result, got: {r}")
assert(wg.wait() == void, "wait returns immediately once the counter is zero")
<: "wg add wake tests passed"
