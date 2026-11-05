#!al
# Crash-shape guard: the tide InputLoop/_ParseParams premature-free family.
# The downstream busts sat on a list built fresh per iteration (literal +
# append in branches + insert(0, -1) + return) whose method receiver was
# re-docked every iteration (InstCallMethodImm -> Slot::MakeObject on the
# receiver), crossed by a fused LoadLocalCallMethodImm on the hot path, a
# for-in whose body parks on a channel send, and a per-round reassignment
# of the list. Under GC pressure a stale alias to the freed generation must
# never survive into the next receiver dock or the fused eval-stack clear -
# that alias busts [SLABDEAD]/[CALLDEAD]/[SLABDBL] exactly like the
# downstream dumps (dead receiver on append/insert, dead-object ref through
# MakeObject).
#
# Shape (all required; each alone stays stable):
#   1. a fresh list built per round via the _ParseParams statement mix
#      (branch appends, insert(0, -1), return),
#   2. for-in over the returned list with a REAL park inside the body
#      (rendezvous-capacity send plus timeout select),
#   3. receiver re-docking on per-round temporaries (method calls whose
#      receiver object was allocated the same round),
#   4. a concurrent churner recycling freed node addresses (big strings +
#      growing containers).
#
# Expected: completes on every run; survivors read back intact. A premature
# free aborts with [SLABDEAD]/[CALLDEAD] (crash -> FAIL_CRASH).

import time
import os

singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"

evCh = channel(1)
# Nobody ever sends on tick: a recv select against it with a 1ms timeout is
# a real park (the coroutine blocks and other workers + GC run meanwhile).
tick = channel(1)
stats = {"churns": 0, "events": 0}
sink = []

class ParamParser {
    # Statement mirror of the downstream param parser: per-call fresh list,
    # branch appends, SGR insert(0, -1), return.
    function Parse(bs) {
        params = []
        cur = 0
        seen = false
        sgr = false
        i = 0
        n = len(bs)
        while i < n {
            b = bs[i]
            if b == 59 {
                params.append(cur)
                cur = 0
                seen = false
            } elif b == 60 && !seen {
                sgr = true
                seen = true
            } elif b >= 48 && b <= 57 {
                cur = cur * 10 + (b - 48)
                seen = true
            }
            i += 1
        }
        if seen {
            params.append(cur)
        }
        if sgr {
            params.insert(0, -1)
        }
        return params
    }
}

source = []
i = 0
while i < 64 {
    source.append(48 + (i % 10))
    if i % 5 == 0 {
        # Separator immediately followed by the SGR marker: the separator
        # resets `seen`, so the marker is taken and the insert(0, -1) path
        # runs every round.
        source.append(59)
        source.append(60)
    }
    i += 1
}

# Fields per round: mirror Parse's append/insert count over the same bytes,
# so the consumer's expected total is exact by construction.
function FieldsPerRound() {
    total = 0
    cur = 0
    seen = false
    sgr = false
    i = 0
    n = len(source)
    while i < n {
        b = source[i]
        if b == 59 {
            total += 1
            cur = 0
            seen = false
        } elif b == 60 && !seen {
            sgr = true
            seen = true
        } elif b >= 48 && b <= 57 {
            cur = cur * 10 + (b - 48)
            seen = true
        }
        i += 1
    }
    if seen {
        total += 1
    }
    if sgr {
        total += 1
    }
    return total
}

function Consumer(n) {
    got = 0
    while got < n {
        # tryRecv polling: the field path consumes delivered events without
        # blocking the producer for a full rendezvous every time, so the
        # producer's send parks only when the queue is momentarily full.
        r = evCh.tryRecv()
        if !r[1] {
            w = channelSelect([[tick, "recv"]], 1)
            continue
        }
        sink.append(r[0])
        got += 1
    }
    return got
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

parser = ParamParser()
# Park volume sizing (issue_263): every per-event 1ms select park waits out
# its deadline for real, and the Windows host resolves 1ms timers at ~15.6ms
# granularity - rounds are sized to keep the wall time inside the gc budget
# on the slow host (260 rounds x ~16 parks ~ 66s there, seconds elsewhere).
rounds = 260
churnRounds = 3000
if singleWorker {
    rounds = 200
    churnRounds = 2000
}
expected = rounds * FieldsPerRound()

consumer = co Consumer(expected)
churner = co Churner(churnRounds)

r = 0
while r < rounds {
    evs = parser.Parse(source)
    assert(len(evs) >= 2, "parsed params per round")
    for ev : evs {
        stats["events"] += 1
        # Capacity-1 send: parks whenever the consumer has not drained yet.
        evCh.send(ev)
        # Timeout park inside the iteration: GC boundaries cross here while
        # the for-in holds the fresh list in its source/elem slots.
        w = channelSelect([[tick, "recv"]], 1)
    }
    # Per-round reassignment: the previous generation's VM-side slots (for-in
    # source/elem, receiver dock temporaries) must all be released or owned.
    evs = void
    r += 1
}

res = consumer.wait(120000)
churner.wait(120000)

assert(res == expected, %"consumer drained {res}, expected {expected}")
assert(stats["events"] == expected, %"event count {stats['events']}")
assert(stats["churns"] == churnRounds, "churner must finish all rounds")

<: "PASS gc/list method receiver park churn"
