#!al
# Test: wg.done() waking a parked waiter must not duplicate its readyQueue_
# entry (coroutine refcount corruption).
#
# A coroutine parked in wg.wait() stays in readyQueue_ while CORO_WAITING
# (nothing removes it; CoroUnblock dedups for this reason). The done() wake
# loop pushed the waiter again without dedup, so the queue held the same
# HeapFrame twice. The DONE sweep then GcUnrefs once per queue entry while
# the queue owns only ONE reference total, so the second unref steals a
# reference from another holder and drops the coroutine to zero while the
# user's handle still points at it. The freed HeapFrame slab block is then
# reused LIFO by the next coroutine spawn, so the stale handle aliases the
# new coroutine: .state reads "ready" instead of "done".
#
# The scenario lives inside a function on purpose: module vars are copied
# into every coroutine's root frame (module-var sync), which would add
# extra references and mask the stolen one. Locals keep the holder set at
# exactly queue + user handle.

function WaiterFn(wg) {
    wg.wait()
    return 42
}

function FinisherFn(wg) {
    yield       # let the waiter coroutine run and park on wg.wait() first
    wg.done()   # wake: waiter pushed again without dedup (duplicate entry)
    return "f"
}

function Probe() {
    return 7
}

function MainScenario() {
    wg = waitGroup()
    wg.add(1)
    f = co FinisherFn(wg)
    w = co WaiterFn(wg)
    fr = f.result
    assert(fr == "f", %"finisher result, got: {fr}")

    wr = w.result
    assert(wr == 42, %"waiter result, got: {wr}")

    # Force HeapFrame reuse of the freed block (slab freelist is LIFO, and
    # the only HeapFrame freed since w is w itself).
    p = co Probe()
    assert(w.state == "done", %"stale handle aliased a reused HeapFrame after the waiter was freed early (w.state={w.state})")
    assert(w.result == 42, %"stale handle must still see the waiter result, got: {w.result}")
}

MainScenario()
<: "wg wake refcount tests passed"
