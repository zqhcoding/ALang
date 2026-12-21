#!al
# Guard: a value handed to a plain parked recv must survive that recv being
# cancelled after the hand-off and before it resumes. The orphan requeue
# protects select teardown, but the plain-recv path used to lose the
# handed-off value: the sender had completed, the value existed, and
# nobody could ever receive it. The channel contract (SPEC 14.12) says no
# value is lost, so the value must return to the channel.
#
# The defect window is "delivered, not yet resumed". Part 1 hits it without
# relying on scheduling: main itself performs the hand-off and cancels the
# receiver on the next line, so no other coroutine runs in between on the
# single-executor form. Part 2 keeps the original shape, a select factory
# whose committed send is dispatched to the plain receiver by a peer
# coroutine. In both parts a worker may resume the receiver before the
# cancel lands on the parallel forms; the value is then the receiver's
# result, which also satisfies the contract.
import time

function PlainRecv(c) {
    return c.recv()
}

# Poll the channel for a value; void when it stays empty.
function PollRecv(c) {
    i = 0
    while i < 40 {
        r = c.tryRecv()
        if r[1] {
            return r[0]
        }
        time.sleep(0.02)
        i += 1
    }
    return void
}

# The receiver's result when it consumed the value before the cancel landed.
function Consumed(c) {
    try {
        return c.wait(100) == 42
    } catch e {
        return false
    }
}

# Part 1: the hand-off and the cancel both come from main.
ch = channel(0)
r = co PlainRecv(ch)
time.sleep(0.1)
ch.send(42)
r.cancel()
if Consumed(r) {
    <: "part 1: the receiver resumed before the cancel and holds the value\n"
} else {
    got = PollRecv(ch)
    assert(got == 42, "part 1: the value handed to the cancelled recv was lost, recovered: " + str(got))
    <: "part 1: the cancelled recv returned the value to the channel\n"
}

# Part 2: the original shape, a select factory and a peer coroutine.
function Peer(chIn, chOut, payload) {
    v = chIn.recv()
    chOut.send(payload)
    return "peer-done"
}
function SelFactory(chIn, chOut) {
    return channelSelect([[chOut, "recv"], [chIn, "send", 21]], 3000)
}

chIn = channel(0)
chOut = channel(0)
sel = co SelFactory(chIn, chOut)
r2 = co PlainRecv(chOut)
time.sleep(0.25)
peer = co Peer(chIn, chOut, 42)
rs = sel.wait(3000)
rp = peer.wait(3000)
assert(rs.len == 2 && rs[0] == 1, "the select must commit its send case")
time.sleep(0.2)
r2.cancel()
time.sleep(0.25)
consumed2 = Consumed(r2)
got2 = PollRecv(chOut)
assert(consumed2 || got2 == 42, "part 2: the value was neither received nor returned to the channel, recovered: " +
    str(got2))
assert(!consumed2 || got2 == void, "part 2: the value was both received and returned: " + str(got2))

println("PASS channel orphan plain-recv cancel")
