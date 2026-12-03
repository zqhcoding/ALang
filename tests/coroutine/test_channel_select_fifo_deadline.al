#!al
# Guard: channelSelect FIFO fairness and deadline commit semantics.
#   1. a select recv refills the freed buffer slot from the OLDEST parked
#      sender, so later sends cannot jump the queue (order assertion).
#   2. a parked producer under sustained select-driven draining is delivered
#      in strict send order and within the round budget (no starvation).
#   3. deadline race: with a small timeout and a parallel receiver, a
#      delivered handoff must be reported as its committed case, never as a
#      timeout - "timeout implies nothing delivered, delivery implies the
#      committed case" over the whole loop.
import time

# Bounded wait for a coroutine's completion flag: an unblocked coroutine on
# the single-worker runtime only runs when the parking coroutine yields, so
# flag checks must poll with a deadline instead of reading once.
function WaitFlag(box, seconds) {
    deadline = time.monotonic() + seconds
    while !box["v"] && time.monotonic() < deadline {
        time.sleep(0.02)
    }
    return box["v"]
}

# ---- 1. select recv must refill from the oldest parked sender ---------------
# cap=2; P fills the buffer and parks on the 3rd send; the select drains one
# element and the refill moves P's parked value into the freed slot; a send
# issued AFTER the park (from a coroutine - the buffer stays full now) must
# be delivered after P's value.
order = []
pDone = {"v": false}
ch = channel(2)
ch.send(1)
ch.send(2)
pSender = co {
    ch.send(3)
    pDone["v"] = true
}
time.sleep(0.2)

res = channelSelect([[ch, "recv"]], 1000)
assert(res[0] == 0, "recv case must commit")
order.append(res[1])
lateDone = {"v": false}
lateSender = co {
    ch.send(9)
    lateDone["v"] = true
}
time.sleep(0.2)
for i : range(3) {
    r = ch.recv(1000)
    order.append(r)
}
assert(order.len == 4, %"expected four deliveries, got {order.len}: {str(order)}")
assert((order[0] == 1 && order[1] == 2) || (order[0] == 2 && order[1] == 1),
       %"the buffered elements must come first, got {str(order)}")
assert(order[2] == 3, %"the parked sender's value must precede the later send(9), got {str(order)}")
assert(order[3] == 9, %"the later send must follow the parked sender, got {str(order)}")
assert(WaitFlag(pDone, 2.0), "the parked sender must complete")
assert(WaitFlag(lateDone, 2.0), "the late sender must complete")

# ---- 2. sustained select-driven draining cannot starve a parked producer ----
ch2 = channel(2)
function Producer(c) {
    for i : range(50) {
        c.send(i)
    }
    return 50
}
producer = co Producer(ch2)
time.sleep(0.2)
got = []
for i : range(400) {
    res2 = channelSelect([[ch2, "recv"]], 100)
    if res2[0] == 0 {
        got.append(res2[1])
    }
    if got.len >= 50 {
        break
    }
}
assert(got.len == 50, %"all 50 values must arrive within the round budget, got {got.len}")
inOrder = true
for i : range(50) {
    if got[i] != i {
        inOrder = false
        break
    }
}
assert(inOrder, %"strict FIFO order must hold under sustained draining, got {str(got[0:10])}...")
assert(producer.wait(2000) == 50, "the producer must complete")

# ---- 3. deadline commit-or-timeout consistency ------------------------------
# Per iteration a fresh unbuffered channel and a receiver that parks after a
# delay. The select's deadline either commits (the receiver consumed the
# handoff - it must have the value) or times out (the send entry was erased
# under the mutex - the receiver must end via the close wake without the
# value). recv() has no timeout parameter (SPEC sec.14.12), so the receiver's
# life is bounded by w.close() waking a parked recv with ChannelClosedError.
# The receiver spawns through a function taking the channel as a parameter:
# a co BLOCK would capture the module-level variable by reference, and the
# next iteration's rebinding would re-point still-parked receivers at the
# wrong channel.
function RecvOnce(c) {
    time.sleep(0.05)
    try {
        return c.recv()
    } catch e {
        return "closed"
    }
}

sweeps = [{"deadline": 80, "tag": "commit-mostly"}, {"deadline": 1, "tag": "timeout-mostly"}]
for sweep : sweeps {
    committed = 0
    timed = 0
    for i : range(60) {
        w = channel(0)
        receiver = co RecvOnce(w)
        res = channelSelect([[w, "send", i]], sweep["deadline"])
        w.close()
        rv = receiver.wait(1000)
        assert(rv != void, %"receiver must finish within 1s ({sweep["tag"]} iter {i})")
        if res[0] == -1 {
            timed = timed + 1
            assert(rv == "closed", %"timeout must mean nothing was delivered, got {str(rv)}")
        } else {
            committed = committed + 1
            assert(rv == i, %"a committed send must have crossed to the receiver, got {str(rv)} want {i}")
        }
    }
    assert(timed + committed == 60, "every select must resolve")
    if sweep["tag"] == "commit-mostly" {
        assert(committed > 0, "the commit-mostly sweep must produce commits")
    } else {
        assert(timed > 0, "the timeout-mostly sweep must produce timeouts")
    }
}

print("PASS channelSelect FIFO and deadline commit")
