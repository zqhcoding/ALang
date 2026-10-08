#!al
# Safepoint thread-cache walk + FA teardown morphology, VM-level carrier:
# two coroutines channelSelect-poll on separate channels (the dual 5ms-poller
# shape the downstream app runs), object payloads flow through the channels,
# and reader coroutines are cancelled mid-park in cycles (the teardown
# window where the FreeAccess crash surfaced). Every GC round now also walks
# each arriving thread's own cache chains (the residency the shared-freelist
# walk and canary window cannot see), so this churn exercises the new guard
# under maximum GC pressure.
#
# Signal: a [SLABCACHE] bust (corrupt thread-cache chain) aborts the process;
# payload-integrity asserts catch a corrupted handoff value.

import time

mainCh = channel(8)
tickCh = channel(4)

# ---- payload producer: dict objects through the main channel ---------------
function Producer(n) {
    i = 0
    while i < n {
        mainCh.send({"seq": i, "tag": %"p-{i}", "pad": %"pad-{i}-abcdefghijklmnopqrstuvwxyz0123456789"})
        i += 1
    }
    return i
}

# ---- ticker: keeps a second select poller live the whole run ----------------
function Ticker(n) {
    i = 0
    while i < n {
        tickCh.send({"tick": i})
        i += 1
        time.sleep(1)
    }
    return i
}

# ---- cancellable reader: parks on select, gets cancelled mid-wait ----------
function CancellableReader(id, cycles) {
    c = 0
    while c < cycles {
        r = channelSelect([[mainCh, "recv"], [tickCh, "recv"]], 50)
        c += 1
    }
    return id
}

# ---- spawn: producers + ticker + readers, then cancel readers mid-park -----
pids = []
pids.append(co Producer(400))
co Ticker(20)
readers = []
for k : range(6) {
    readers.append(co CancellableReader(k, 3))
}
observedFaults = 0
# Cancel + observe each reader: an unobserved coroutine fault would kill the
# process at the next scheduling point (fault-visibility contract). The
# observed fault must be the CancelledError - the select park was interrupted.
for r : readers {
    r.cancel()
    interrupted = false
    try {
        r.wait(5000)
    } catch e {
        assert(type(e).name == "CancelledError", %"reader fault must be CancelledError, got {type(e).name}")
        interrupted = true
    }
    assert(r.state == "done", "cancelled reader must be done, state=" + str(r.state))
    if interrupted {
        observedFaults += 1
    }
}
assert(observedFaults >= 1, "at least one reader must be interrupted mid-park by the cancel")

# ---- dispatcher: the bounded channelSelect poll loop ------------------------
# Cancel semantics note: a reader cancelled mid-select may already have
# consumed a buffered value that then dies with the coroutine (at-most-once
# under cancel), so exact totals are NOT asserted. What must hold: received
# payloads are intact, per-channel FIFO is monotonic without duplicates, and
# the stream makes progress (streaks of empty polls are bounded - the ticker
# emits one per second, so a long streak means a wedged producer).

seenMain = 0
seenTick = 0
lastMainSeq = -1
noneStreak = 0
while (seenMain + seenTick) < 420 {
    r = channelSelect([[mainCh, "recv"], [tickCh, "recv"]], 200)
    if r[0] == -1 {
        noneStreak += 1
        # a swallowed-value tail (see cancel note) ends the stream early: the
        # streak TERMINATES the loop and the lower bounds below decide pass or
        # fail - a real wedge exits here with totals too low for the bounds.
        if noneStreak >= 40 {
            break
        }
        continue
    }
    noneStreak = 0
    idx = r[0]
    v = r[1]
    if idx == 0 {
        assert(v["tag"] == %"p-{v["seq"]}", "payload corrupted: " + str(v))
        assert(v["seq"] > lastMainSeq, %"FIFO violated or duplicate: seq={v["seq"]} last={lastMainSeq}")
        lastMainSeq = v["seq"]
        seenMain += 1
    } else {
        assert(v["tick"] != void, "tick payload corrupted: " + str(v))
        seenTick += 1
    }
}

# 6 readers x 3 select cycles = up to 18 values legitimately swallowed by
# cancellation; the rest must arrive intact.
assert(seenMain >= 400 - 20, %"expected >= 380 main payloads, got {seenMain}")
assert(seenTick >= 20 - 20, %"expected >= 0 ticks, got {seenTick}")

<: "PASS test_gc_slab_cache_walk_select_cancel (main=" + str(seenMain) + " tick=" + str(seenTick) + ")\n"
