#!al
# Crash-shape guard: channel-delivered containers walked with for-in while
# the loop BODY parks, with subscript churn and big-string address-reuse
# pressure running concurrently. This is the tide/freeaccess killer mix:
# MnWorkerLoop -> RunCoroSlice -> InstForInAdvance -> SlotDestroySlow ->
# GcUnref on a freed "list" whose only holders were coroutine frame slots.
#
# Shape (all four required; each alone stays stable):
#   1. producers delivering FRESH list values through a channel,
#   2. for-in over each delivered list with a real park inside the body
#      (blocked recv with timeout) - GC boundaries cross parked iterations,
#   3. subscript/method churn on the iterated value between advances,
#   4. a concurrent churner (big strings + growing containers) recycling
#      freed node addresses within the same millisecond.
#
# Expected: completes on every run. A premature RC free under a live holder
# aborts with [SLABDEAD] (crash -> FAIL_CRASH); the stress rounds also run
# with AL_MARK_VERIFY=1 so silent stale-reference corruption surfaces as a
# symbolized failure instead of passing.

import time
import os

singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"

chunks = channel(64)
done = channel(2)
# Nobody ever sends on tick: a recv select against it with a 1ms timeout is
# a real park (the coroutine blocks and other workers + GC run meanwhile).
tick = channel(1)

stats = {"churns": 0}

function MakeChunk(seq) {
    # Fresh list per send: the receiver iterates a NEW container whose
    # address the churner can recycle while the iteration is parked.
    return [%"cell-{seq}-a", %"cell-{seq}-b", %"cell-{seq}-c", %"cell-{seq}-d"]
}

function Producer(n) {
    i = 0
    while i < n {
        chunks.send(MakeChunk(i))
        i += 1
    }
    done.send(true)
    return n
}

function Churner(rounds) {
    # Big-string + growing-container churn: freed nodes recycle fast so a
    # premature free busts at the next touch instead of lingering.
    padBase = ""
    k = 0
    while k < 384 {
        padBase = padBase + "x"
        k += 1
    }
    i = 0
    while i < rounds {
        blobs = []
        j = 0
        while j < 24 {
            s = %"pad-{i}-{j}-" + padBase
            blobs.append({"k": s, "v": [s, s]})
            j += 1
        }
        assert(blobs.len == 24, "churn container must hold all entries")
        stats["churns"] += 1
        i += 1
    }
    return rounds
}

function Consumer(id, n) {
    # Per-consumer local counters only: a shared stats dict incremented from
    # several workers loses updates (read-modify-write races), which would
    # fake chunk loss in the assertions below.
    got = 0
    cells = 0
    while got < n {
        # tryRecv polling (the field path): tide/freeaccess consume terminal
        # chunks via the non-blocking tryRecv dispatch, whose result-pair
        # construction allocates BETWEEN the value pop and the pair push.
        r = chunks.tryRecv()
        if !r[1] {
            # Nothing ready: yield so other workers and the GC run.
            w = channelSelect([[tick, "recv"]], 1)
            continue
        }
        chunk = r[0]
        idx = 0
        for cell : chunk {
            # Park INSIDE the iteration: blocked recv with a timeout, so the
            # coroutine parks between advances (GC boundary crosses here).
            w = channelSelect([[tick, "recv"]], 1)
            # Subscript churn on the iterated value between advances.
            if chunk[idx].len == 0 || cell.len == 0 {
                assert(false, %"{id}: iterated cell lost content at {idx}")
            }
            if cell[0] != 'c' {
                assert(false, %"{id}: cell corrupted: {cell}")
            }
            cells += 1
            idx += 1
        }
        if chunk.len != 4 {
            assert(false, %"{id}: delivered chunk shrunk to {chunk.len}")
        }
        got += 1
    }
    return [got, cells]
}

pn = 150
cn = 100
churnRounds = 3000
if singleWorker {
    pn = 120
    cn = 80
    churnRounds = 2000
}

producers = []
pi = 0
while pi < 2 {
    producers.append(co Producer(pn))
    pi += 1
}
churner = co Churner(churnRounds)

consumers = []
ci = 0
while ci < 3 {
    consumers.append(co Consumer(ci, cn))
    ci += 1
}

# Final consistency: every delivered chunk was consumed whole and intact.
# Consumer.wait returns [got, cells]; counting through the shared dict
# raced across workers before, so sum the per-consumer results instead.
totalGot = 0
totalCells = 0
for c : consumers {
    res = c.wait(120000)
    totalGot += res[0]
    totalCells += res[1]
}
for p : producers {
    p.wait(120000)
}
churner.wait(120000)

assert(totalGot == 2 * pn, %"expected {2 * pn} chunks, got {totalGot}")
assert(totalCells == 2 * pn * 4, %"expected {2 * pn * 4} cells, got {totalCells}")
assert(stats["churns"] == churnRounds, "churner must finish all rounds")

# The tick channel must still be empty (timeout parks, no deliveries).
tk = channelSelect([[tick, "recv"]], 0)
assert(tk[0] != 0, "tick channel must never deliver")

<: "PASS gc/mn channel for-in park churn soak"
