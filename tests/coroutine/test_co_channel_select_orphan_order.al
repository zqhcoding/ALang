#!al
# Guard: a select receiver cancelled (or torn down) after a landed handoff
# requeues its value into the channel's delivery-ordered orphan queue, and
# recv drains that queue before the buffer - FIFO by send order holds across
# cancellation. Coverage:
#   1. deterministic orphan factory (single-worker rounds only): the select
#      parks on [chOut recv, chIn send 21]; the peer's one slice rendezvous
#      with both entries; the select commits the send case (outbound
#      precedence) and its teardown requeues the landed 42 into chOut's
#      orphan queue. The requeued value must be received before a later
#      buffered send (the old code appended it to the buffer tail).
#   2. len counts orphans; tryRecv pops them.
#   3. close() leaves orphans receivable; recv drains then throws
#      ChannelClosedError.
#   4. orphan payloads stay alive across GC collections.
#   5. statistical multi-reader section (every round): cancel-cycling select
#      readers on a producer channel - received payloads stay strictly
#      monotonic by seq.
import time
import gc
import os

mnMode = os.getEnv("AL_CO_MN", "")
singleWorker = (mnMode == "0")

function Peer(chIn, chOut, payload) {
    v = chIn.recv()
    chOut.send(payload)
    return "peer-done"
}

function SelFactory(chIn, chOut) {
    return channelSelect([[chOut, "recv"], [chIn, "send", 21]], 3000)
}

# Parks the select first, then runs the peer whose single slice rendezvous
# with both select entries. With cap-0 chOut the peer can only complete if
# its payload landed on the select's recv entry, and the send-case commit
# then requeues it - the factory asserts exactly that.
function MakeOrphan(payload) {
    chIn = channel(0)
    chOut = channel(0)
    sel = co SelFactory(chIn, chOut)
    time.sleep(0.2)
    peer = co Peer(chIn, chOut, payload)
    r = sel.wait(3000)
    assert(r.len == 2 && r[0] == 1, %"the select must commit its send case, got {str(r)}")
    assert(peer.wait(3000) == "peer-done", "the peer must complete")
    return chOut
}

if singleWorker {
    # ---- 1. orphan value precedes a value buffered after it -----------------
    chOut1 = MakeOrphan(42)
    assert(chOut1.len == 1, %"len must count the requeued value, got {chOut1.len}")
    bigger = channel(1)
    v = chOut1.recv()
    assert(v == 42, %"the requeued value must be received first, got {v}")
    bigger.send(100)
    v = bigger.recv()
    assert(v == 100, "the buffered value must be received")

    # ---- orphan vs buffered on one channel ----------------------------------
    chIn1b = channel(0)
    chOut1b = channel(1)
    sel1b = co SelFactory(chIn1b, chOut1b)
    time.sleep(0.2)
    peer1b = co Peer(chIn1b, chOut1b, 42)
    r1b = sel1b.wait(3000)
    assert(r1b.len == 2 && r1b[0] == 1, %"the select must commit its send case, got {str(r1b)}")
    assert(peer1b.wait(3000) == "peer-done", "the peer must complete")
    chOut1b.send(100)
    time.sleep(0.1)
    assert(chOut1b.len == 2, %"len must count the requeued value plus the buffered one, got {chOut1b.len}")
    v = chOut1b.recv()
    assert(v == 42, %"the requeued value must precede the later buffered send, got {v}")
    v = chOut1b.recv()
    assert(v == 100, "the buffered value must follow the requeued one")

    # ---- 2. len counts orphans; tryRecv pops them ---------------------------
    chOut2 = MakeOrphan(52)
    assert(chOut2.len == 1, %"len must count the requeued value, got {chOut2.len}")
    t = chOut2.tryRecv()
    assert(t[1] == true && t[0] == 52, %"tryRecv must pop the requeued value, got {str(t)}")
    assert(chOut2.len == 0, "len must drop after the orphan is consumed")

    # ---- 3. close() leaves orphans receivable --------------------------------
    chOut3 = MakeOrphan(62)
    chOut3.close()
    v = chOut3.recv()
    assert(v == 62, "the requeued value must stay receivable after close")
    thrown = false
    try {
        chOut3.recv()
    } catch e {
        thrown = type(e).name == "ChannelClosedError"
    }
    assert(thrown, "recv on a drained closed channel must throw ChannelClosedError")

    # ---- 4. orphan payloads survive GC collections ---------------------------
    chOut4 = MakeOrphan({"k": "v-42", "n": [1, 2, 3]})
    obj = void
    for i : range(5) {
        gc.collect("full")
    }
    v = chOut4.recv()
    assert(v["k"] == "v-42", "the requeued payload must survive collection, got " + str(v))
    assert(v["n"].len == 3, "the requeued payload's children must survive collection")
} else {
    <: "SKIP: deterministic orphan sections run in the single-worker round"
}

# ---- 5. statistical multi-reader FIFO ------------------------------------------
mainCh = channel(8)
function Producer(n) {
    for i : range(n) {
        mainCh.send({"seq": i, "tag": %"p-{i}"})
    }
    return n
}
function CancellingReader(cycles) {
    c = 0
    while c < cycles {
        channelSelect([[mainCh, "recv"]], 50)
        c += 1
    }
    return c
}

p = co Producer(300)
readers = []
for k : range(6) {
    readers.append(co CancellingReader(3))
}
# Cancel + observe the readers from their own coroutine while main drains
# the channel concurrently: the traffic keeps flowing through the cancel
# waves, which is where a delivered-then-cancelled handoff orphans its value.
function CancelObserve(rs) {
    for r : rs {
        r.cancel()
        try {
            r.wait(5000)
        } catch e {
            assert(type(e).name == "CancelledError", %"reader fault must be CancelledError, got {type(e).name}")
        }
        # a reader may also have finished its cycles before the cancel - both
        # outcomes are fine; the fault-visibility contract just requires wait()
    }
    return rs.len
}
canceller = co CancelObserve(readers)

seenMain = 0
lastMainSeq = -1
noneStreak = 0
while noneStreak < 10 {
    r = channelSelect([[mainCh, "recv"]], 200)
    if r[0] == -1 {
        noneStreak += 1
        continue
    }
    noneStreak = 0
    v = r[1]
    assert(v["tag"] == %"p-{v["seq"]}", "payload corrupted: " + str(v))
    assert(v["seq"] > lastMainSeq, %"FIFO violated or duplicate: seq={v["seq"]} last={lastMainSeq}")
    lastMainSeq = v["seq"]
    seenMain += 1
}
assert(canceller.wait(8000) == 6, "all readers must be cancelled and observed")
assert(p.wait(8000) == 300, "the producer must complete")
# Readers that resumed consumed their values; delivered-then-cancelled ones
# come back through the orphan queue, so the main stream sees most of the
# producer's output.
assert(seenMain >= 300 - 30, %"expected >= 270 main payloads, got {seenMain}")

<: "PASS channelSelect orphan queue keeps FIFO across cancellation"
