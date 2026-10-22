#!al
# Crash-shape guard: GC safepoint quorum stall with an IDLE MAIN THREAD.
# The tide field face (al_watchdog_dump.log): gcRequested_=1,
# safepointCount_=9/10, the main thread parked inside
# MnEnterSafepointIfRequested's cv wait WITHOUT being counted (idle path),
# its wake sources (timer dispatches) blocked by the very barrier it waits
# on -> 9/10 quorum forever -> watchdog abort at 32s.
#
# Shape (all required):
#   - the main coroutine repeatedly parks on short sleeps -> the main
#     thread spends its life in RunCoroUntilDone's idle/pump windows,
#   - worker coros storm channels + map/filter callbacks + the stdlib
#     logging formatter (the field chain: Dispatcher -> Logger.debug ->
#     _Formatter._renderTokens),
#   - AL_GC_THRESHOLD=1: collections fire constantly, barrier rounds
#     overlap the idle windows.
#
# Expected: completes on every run. A quorum stall hangs the process and
# the runner budget turns it into FAIL; the watchdog abort prints
# "GC safepoint barrier straggler" (grep for it in the driver on FAIL).

import time
import logging as logmod

logger = logmod.getLogger("idle_gc_repro")

bus = channel(4)
done = channel(8)
scratch = {"rounds": 0, "mapped": 0}

function Worker(id, n) {
    i = 0
    dbl = function (x) {
        return x * 2
    }
    while i < n {
        # fresh container + channel storm (parks on a full bus)
        evs = [{"k": i, "t": %"-{id}-{i}"}]
        for ev : evs {
            bus.send(ev)
        }
        # map/filter callbacks under GC pressure (the eval-stack rooting
        # shape the handler family uses)
        doubled = [1, 2, 3, 4].map(dbl)
        filtered = [1, 2, 3, 4, 5, 6].filter(function (x) {
            return x % 2 == 0
        })
        assert(doubled.len == 4 && filtered.len == 3, "map/filter must stay correct")
        scratch["mapped"] += 1
        # the stdlib logging formatter hot path (string churn + handlers)
        logger.debug(%"w{id} iter {i} doubled={doubled.len}")
        # idle window: park the coroutine, arm a timer, let the main thread
        # go idle between bursts
        time.sleep(0)
        i += 1
    }
    done.send(id)
    return id
}

workers = []
wi = 0
while wi < 9 {
    workers.append(co Worker(wi, 80))
    wi += 1
}

# The main-thread pattern: bursts of work interleaved with real idle
# windows (blocked recv with a deadline + short sleeps arm event-loop
# timers, so the main thread lives in RunCoroUntilDone's pump).
rounds = 0
consumed = 0
while rounds < 300 {
    r = channelSelect([[bus, "recv"]], 2)
    if r[0] == 0 {
        consumed += 1
    }
    time.sleep(0.001)
    rounds += 1
    if rounds % 100 == 0 {
        scratch["rounds"] = rounds
    }
}

for w : workers {
    w.wait(120000)
}

assert(consumed > 0, "main must have consumed events")
assert(scratch["mapped"] > 0, "callbacks must have run")

<: "PASS eventloop/mn idle gc soak"
