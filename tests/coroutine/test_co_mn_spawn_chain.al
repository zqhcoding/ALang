#!al
# Nested spawn-chain stress (freeloop's Monitor->reader shape): main spawns
# coordinators, each coordinator spawns workers, every worker mutates a shared
# dict-held ring list and reports through a channel. Guards cross-thread
# container identity and wake plumbing through TWO spawn generations.
#
# Always-on regression guard: the former "stall" was the racy shared bump
# counter (lost updates are legal under the Go-like shared-state contract);
# the channel delivered got=180 every run - the report count is the pass
# condition. The main-coro double-run this test exposed is fixed by the
# RunCoroSlice entry CAS (single ownership boundary).
import time
import os

bus = {"ring": [], "bumped": 0}
reports = channel(64)

function Worker(gen, id) {
    extern bus
    extern reports
    i = 0
    while i < 20 {
        bus["ring"].append(gen * 100 + id * 10 + i)
        if bus["ring"].len > 8 {
            bus["ring"].pop(0)
        }
        bus["bumped"] = bus["bumped"] + 1
        reports.send(gen * 1000 + id * 10 + i)
        i = i + 1
    }
}

function Coordinator(gen) {
    ws = []
    id = 0
    while id < 3 {
        ws.append(co Worker(gen, id))
        id = id + 1
    }
    for w : ws {
        w.result
    }
}

co Coordinator(1)
co Coordinator(2)
co Coordinator(3)

got = 0
deadline = time.timeMs() + 15000
while got < 180 && time.timeMs() < deadline {
    try {
        reports.recv()
        got = got + 1
    } catch e {
        break
    }
}

# bus["bumped"] is a read-modify-write on a shared dict from 9 workers:
# lost updates are legal under the documented Go-like shared-state contract
# (the container lock serializes single ops, not RMW sequences), so it is
# advisory only. The 180 channel reports are the exact ground truth and the
# authoritative pass condition.
if got != 180 {
    <: "FAIL: reports received=" + str(got) + " expected 180 (bumped=" + str(bus["bumped"]) + ")"
    exit(1)
}
for entry : bus["ring"] {
    if entry < 100 || entry >= 400 {
        <: "FAIL: ring corrupted entry: " + str(entry)
        exit(1)
    }
}
<: "PASS"
