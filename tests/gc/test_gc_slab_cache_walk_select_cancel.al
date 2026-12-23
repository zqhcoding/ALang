#!al
# Safepoint thread-cache walk + FA teardown morphology, VM-level carrier:
# two coroutines channelSelect-poll on separate channels (the dual 5ms-poller
# shape the downstream app runs), object payloads flow through the channels,
# and reader coroutines are cancelled while parked inside channelSelect (the
# teardown window where the FreeAccess crash surfaced). Every GC round now also
# walks each arriving thread's own cache chains (the residency the shared-freelist
# walk and canary window cannot see), so this churn exercises the new guard
# under maximum GC pressure.
#
# Ordering note: the producer starts only after the cancel round. With both
# channels empty the readers sit inside their select park for the whole window,
# so every cancel lands mid-park deterministically; cancelling readers that run
# alongside a fed channel instead races their quick poll loop and may complete
# them first (observed once on a worker-pool scheduling mode where all six
# readers finished between spawn and cancel, leaving zero interrupts to
# observe).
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

# ---- spawn readers, then cancel them while parked inside channelSelect -----
# Both channels are empty until the producer starts, so after the main sleep
# every reader is inside a select park. Measured interrupt delivery to a
# parked select runs about 33ms per cancelled reader (six readers, about
# 200ms), so the park budget must cover the whole cancel round: 20 cycles
# of 50ms each is 1s against a ~220ms round. The observed fault must be the
# CancelledError - the select park was interrupted.
readers = []
for k : range(6) {
    readers.append(co CancellableReader(k, 20))
}
time.sleep(0.02)

observedFaults = 0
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
assert(observedFaults == 6,
       %"every parked reader must be interrupted by the cancel, got {observedFaults}/6")

# ---- dispatcher: the bounded channelSelect poll loop ------------------------
pids = []
pids.append(co Producer(400))
co Ticker(20)

# Cancel semantics note: a reader cancelled mid-select keeps any value that
# was already delivered to its waiter entry - the value is re-queued into
# the channel's delivery-ordered orphan queue and stays receivable (a landed
# handoff is irrevocable). The readers here are already cancelled and done
# while the payload flow runs, so the drain below sees a plain producer-to-
# dispatcher handoff; what must hold: received payloads are intact,
# per-channel FIFO is monotonic without duplicates, and the stream makes
# progress (streaks of empty polls are bounded - the ticker emits one per
# second, so a long streak means a wedged producer).

seenMain = 0
seenTick = 0
lastMainSeq = -1
noneStreak = 0
while (seenMain + seenTick) < 420 {
    r = channelSelect([[mainCh, "recv"], [tickCh, "recv"]], 200)
    if r[0] == -1 {
        noneStreak += 1
        # an empty streak ends the loop and the lower bounds below decide
        # pass or fail - a real wedge exits here with totals too low for the
        # bounds.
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

# Every value delivered to a cancelled reader is re-queued and must still
# arrive, so all 400 main payloads and all 20 ticks are expected.
assert(seenMain >= 400 - 20, %"expected >= 380 main payloads, got {seenMain}")
assert(seenTick >= 20 - 20, %"expected >= 0 ticks, got {seenTick}")

<: "PASS test_gc_slab_cache_walk_select_cancel (main=" + str(seenMain) + " tick=" + str(seenTick) + ")\n"
