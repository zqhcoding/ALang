# Regression (parallel runtime): the worker assist loop in RunCoroUntilDone
# drives its target with the HeapFrame held only in a C++ local - pulled
# off every scheduler queue (MnPullIfQueued) and parked in no registry, so
# between slices the target was referenced by nothing the GC traces. A
# collection firing mid-drive swept the in-flight target (refcount does not
# protect against the sweep) and the next assist iteration touched freed
# memory. In-flight drive targets must be pinned/traced across the drive.
# The forced low GC threshold guarantees collections inside the drive; the
# two-observer shape makes the assist pull deterministic under stress
# (the first observer parks, the second catches the target queued between
# slices and pulls it).

function Churny(n) {
    sink = []
    i = 0
    while i < 6000 {
        sink.append({"i": i})
        i = i + 1
    }
    return n * 2
}

function ObserveA(t) {
    return t.result
}

function ObserveB(t) {
    return t.result
}

round = 0
while round < 6 {
    t = co Churny(round)
    a = co ObserveA(t)
    b = co ObserveB(t)
    ra = a.wait(5000)
    assert(ra == round * 2, "observer A saw the result (round " + str(round) + ": " + str(ra) + ")")
    rb = b.wait(5000)
    assert(rb == round * 2, "observer B saw the result (round " + str(round) + ": " + str(rb) + ")")
    assert(t.state == "done", "target completed")
    round = round + 1
}

<: "PASS test_co_mn_gc_assist_drive"
