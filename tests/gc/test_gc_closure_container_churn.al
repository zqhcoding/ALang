#!al
# Crash-shape guard: closures flowing through container slots under GC
# pressure - the tide timer-heap shape's missing ingredient. Timer dicts
# hold callable values ("fn"), the closures capture `this` and loop state,
# they are called from the container (t["fn"]()), cancelled entries drop
# the callable while other coros churn, all at threshold-level GC rates.
# CallableExt refs live in a separate refcount domain from GcRef, so a
# lost release here corrupts the closure's captured cells and every GC
# object they anchor.
#
# Expected: completes on every run; a premature free aborts with [SLABDEAD]
# or corrupts a captured cell into a wild-pointer crash (both FAIL).

import time
import os

singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"

scratch = {"hits": 0, "last": -1}
 seen = {"n": 0}

class TimerHeap {
    _timers = []
    _seq = 0
    called = 0

    function After(tag, fn) {
        _seq += 1
        t = {"id": _seq, "tag": tag, "fn": fn, "cancelled": false}
        _timers.append(t)
        this.Poll()
        return t
    }

    function Touch(tag, seq) {
        return void
    }

    function Poll() {
        # _NextDeadline shape: hot for-in over the attr list.
        live = 0
        for t : _timers {
            if !t["cancelled"] {
                live += 1
            }
        }
        return live
    }

    function SeqCount() {
        return _seq
    }

    function FireDue() {
        keep = []
        for t : _timers {
            if t["cancelled"] {
                continue
            }
            fn = t["fn"]
            fn(t["tag"])
            called += 1
            keep.append(t)
        }
        _timers = keep
        return called
    }
}

heap = TimerHeap()

padBase = ""
k = 0
while k < 256 {
    padBase = padBase + "x"
    k += 1
}

function Churner(rounds) {
    i = 0
    while i < rounds {
        blobs = []
        j = 0
        while j < 12 {
            s = %"pad-{i}-{j}-" + padBase
            blobs.append({"k": s, "v": [s, s]})
            j += 1
        }
        assert(blobs.len == 12, "churn container must hold all entries")
        i += 1
    }
    return rounds
}

roundsN = 3000
if singleWorker {
    roundsN = 1800
}
# Stress scheduling collapses slices ~100x, so the full round count makes
# this soak the ASan GC-stress round's widest test by far (measured past the
# 240s budget). The coverage is the closure-through-container shape at
# threshold-level GC pressure, not a fixed iteration count: under stress the
# round count scales down and the shape (timer dicts holding closures,
# cancelled entries dropping callables, threshold-driven collections) still
# spans many collections over.
if os.getEnv("AL_CO_SCHED_STRESS", "") == "on" {
    roundsN = 800
}

churner = co Churner(roundsN)

i = 0
while i < roundsN {
    # me = this capture (the tide _ArmFlushTimer shape) + loop-state capture.
    me = heap
    seq = i
    h = heap.After(%"t-{i}", function (tag) {
        me.Touch(tag, seq)
        scratch["hits"] += 1
        scratch["last"] = seq
    })
    if i % 3 == 0 {
        h["cancelled"] = true
    }
    heap.FireDue()
    i += 1
}

churner.wait(240000)

assert(heap.SeqCount() == roundsN, %"expected {roundsN} timers, got {heap.SeqCount()}")
assert(scratch["hits"] > 0, "closures must have been called")
assert(scratch["last"] >= 0, "closure captures must survive")

<: "PASS gc/closure container churn soak"
