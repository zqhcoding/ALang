#!al
# Crash-shape guard: App::InputLoop field shape - a producer for-ins a fresh
# list and SENDS each element through a small bus (the send parks mid-loop
# when the bus is full), while a consumer pulls values through the recv /
# tryRecv pair path and passes them to a method call (InstCallMethodImm arg
# slots). GC boundaries cross parked sends; the victim address churns at
# many lifetimes per millisecond.
#
# Expected: completes on every run; a premature RC free under a live holder
# aborts with [SLABDEAD] (crash -> FAIL_CRASH).

import time
import os

singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"

bus = channel(2)
done = channel(1)
tick = channel(1)

stats = {"produced": 0}

function MakeEvs(seq) {
    # Fresh list per round (the lexer.Feed return shape): new container, new
    # element objects, address churn between rounds.
    evs = []
    j = 0
    while j < 4 {
        evs.append({"t": %"evt-{seq}-{j}", "seq": seq, "n": j})
        j += 1
    }
    return evs
}

function Producer(rounds) {
    i = 0
    while i < rounds {
        evs = MakeEvs(i)
        for ev : evs {
            # Send PARKS inside the for-in body whenever the bus is full:
            # the iteration state (temp slot, iterator, loop var) lives
            # across the park and its GC rounds.
            bus.send(ev)
            stats["produced"] += 1
        }
        i += 1
    }
    done.send(true)
    return rounds
}

padBase = ""
k = 0
while k < 384 {
    padBase = padBase + "x"
    k += 1
}

function Churner(rounds) {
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
        i += 1
    }
    return rounds
}

counters = []
function Consumer(id, n) {
    got = 0
    while got < n {
        r = bus.tryRecv()
        if !r[1] {
            w = channelSelect([[tick, "recv"]], 1)
            continue
        }
        ev = r[0]
        # Method-call arg slot on the received value (InstCallMethodImm):
        # the touch reads and writes attrs, then the slot dies.
        ev["seen"] = id
        if ev["t"].len == 0 {
            assert(false, %"{id}: received event lost content")
        }
        if ev["t"][0] != 'e' {
            assert(false, %"{id}: event corrupted: {ev['t']}")
        }
        got += 1
    }
    return [got]
}

roundsN = 900
consumers = 2
if singleWorker {
    roundsN = 600
}

prod = co Producer(roundsN)
churner = co Churner(roundsN * 2)

cons = []
ci = 0
while ci < consumers {
    cons.append(co Consumer(ci, roundsN * 2))
    ci += 1
}

totalGot = 0
for c : cons {
    res = c.wait(240000)
    totalGot += res[0]
}
prod.wait(240000)
churner.wait(240000)

# Bus drained: nothing left.
r = bus.tryRecv()
assert(!r[1], "bus must be empty at the end")

assert(totalGot == roundsN * 4, %"expected {roundsN * 4} events, got {totalGot}")
assert(stats["produced"] == roundsN * 4, "producer must finish all rounds")

<: "PASS gc/mn send-park for-in churn soak"
