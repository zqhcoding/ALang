#!al
# Crash-shape guard: the tide App timer-heap shape (App::After / CancelTimer
# / _NextDeadline). A class holds a list attr of timer dicts; a hot method
# for-ins the attr list while OTHER calls mutate it (append + cancelled-entry
# drops), the loop body reads subscripts, and the whole thing runs under GC
# pressure at threshold 1. The field bust was the for-in advance destroy in
# _NextDeadline hitting an already-freed node.
#
# Expected: completes on every run; a premature RC free aborts with
# [SLABDEAD] (crash -> FAIL_CRASH).

import time
import os

singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"

padBase = ""
k = 0
while k < 384 {
    padBase = padBase + "x"
    k += 1
}

class TimerHeap {
    _timers = []
    _seq = 0
    fired = 0

    function SeqCount() {
        return _seq
    }

    function ListLen() {
        return _timers.len
    }

    function After(ms) {
        _seq += 1
        t = {"id": _seq, "deadline": time.monotonicMs() + ms, "every": 0, "cancelled": false}
        _timers.append(t)
        # Tide republishes the deadline after EVERY heap mutation.
        this.NextDeadline()
        return t
    }

    function Cancel(h) {
        if h != void {
            h["cancelled"] = true
            this.NextDeadline()
        }
        return void
    }

    function NextDeadline() {
        # The field shape verbatim: for-in over the attr list, subscript
        # reads in the body, mutation through aliases stays visible.
        best = -1
        for t : _timers {
            if t["cancelled"] {
                continue
            }
            if best < 0 || t["deadline"] < best {
                best = t["deadline"]
            }
        }
        return best
    }

    function TouchFirst() {
        if _timers.len > 0 {
            _timers[0]["deadline"] = time.monotonicMs() + 5
        }
        return void
    }

    function FireDue(now) {
        # Drops due + cancelled entries while callers may be mid-iteration.
        keep = []
        for t : _timers {
            if t["cancelled"] {
                continue
            }
            if t["deadline"] <= now {
                fired += 1
                if t["every"] > 0 {
                    t["deadline"] = now + t["every"]
                    keep.append(t)
                }
            } else {
                keep.append(t)
            }
        }
        _timers = keep
        return fired
    }
}

heap = TimerHeap()

roundsN = 4000
if singleWorker {
    roundsN = 2500
}

# GC pressure alongside the churn (the tide app allocates continuously).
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

churner = co Churner(roundsN)

# After/Cancel churn with a small live set: timers fire and drop constantly
# while NextDeadline re-iterates the attr list after every mutation.
i = 0
while i < roundsN {
    h1 = heap.After(5 + i % 30)
    h2 = heap.After(50 + i % 70)
    if i % 3 == 0 {
        heap.Cancel(h1)
    }
    if i % 7 == 0 {
        heap.Cancel(h2)
    }
    if i % 5 == 0 {
        heap.FireDue(time.monotonicMs() + 100)
    }
    # Subscript churn on surviving entries (InstLoadSubscript face), done
    # through a method so the private attr stays inside the class.
    heap.TouchFirst()
    i += 1
}

churner.wait(240000)

assert(heap.SeqCount() == roundsN * 2, %"expected {roundsN * 2} timers, got {heap.SeqCount()}")
assert(heap.fired > 0, "timers must have fired")
assert(heap.ListLen() >= 0, "timer list must stay addressable")

<: "PASS gc/timer heap churn soak"
