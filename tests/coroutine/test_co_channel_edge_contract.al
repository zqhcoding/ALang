# Channel edge-contract pins (SPEC 13.12): construction, tryRecv forms,
# close/drain semantics, typed errors, value round-trips, rendezvous FIFO.
# Excluded here (known defect, see reviews/issues/): channelSelect case
# validation (covered in test_co_channel_select_contract where behavior is conformant).
try {
    channel(-1)
    assert(false, "negative cap must throw")
} catch e {
    assert(type(e).name == "ValueError", "cap -1: " + type(e).name)
}

# zero-cap (rendezvous) construction
c0 = channel(0)
assert(c0.closed == false && c0.len == 0, "fresh channel state")

# tryRecv on empty open channel: [void, false], never parks
pr = c0.tryRecv()
assert(pr.len == 2 && pr[1] == false, "tryRecv empty open: not ok")

# buffered basics
cb = channel(2)
cb.send("a")
cb.send("b")
assert(cb.len == 2, "buffered len after two sends")
assert(cb.recv() == "a", "FIFO first")
assert(cb.len == 1, "len after one recv")

# close with buffered values: drain first, then ChannelClosedError
cb.close()
assert(cb.closed == true, "closed attr")
assert(cb.recv() == "b", "drain after close delivers buffered value")
try {
    cb.recv()
    assert(false, "recv on closed+drained must throw")
} catch e {
    assert(type(e).name == "ChannelClosedError", "drained recv: " + type(e).name)
}

# send after close
try {
    cb.send("x")
    assert(false, "send on closed must throw")
} catch e {
    assert(type(e).name == "ChannelClosedError", "send closed: " + type(e).name)
}

# tryRecv after close+drain: [void, false]
pr2 = cb.tryRecv()
assert(pr2.len == 2 && pr2[1] == false, "tryRecv closed+drained: not ok")

# close is idempotent
cb.close()

# typed catch and RuntimeError inheritance
ch2 = channel(0)
ch2.close()
caughtTyped = false
try {
    ch2.recv()
} catch e : ChannelClosedError {
    caughtTyped = true
}
assert(caughtTyped, "typed ChannelClosedError catch")
try {
    ch2.recv()
} catch e : RuntimeError {
    assert(type(e).name == "ChannelClosedError", "RuntimeError parent catch: " + type(e).name)
}

# value round-trips of every slot family, identity preserved for references
cc = channel(8)
cc.send(42)
cc.send("str")
cc.send(true)
cc.send(void)
d = {"k": [1, 2]}
cc.send(d)
fn = function(x) { return x + 1 }
cc.send(fn)
assert(cc.recv() == 42, "int round-trip")
assert(cc.recv() == "str", "str round-trip")
assert(cc.recv() == true, "bool round-trip")
assert(type(cc.recv()).name == "void", "void round-trip")
dback = cc.recv()
assert(dback == d && dback["k"][1] == 2, "dict identity round-trip")
fback = cc.recv()
assert(fback(1) == 2, "function round-trip")

# rendezvous FIFO: wake order matches parking order (SPEC 13.12). Parking
# order is established by polling each sender to "waiting" before spawning
# the next; which sender reaches its send first under parallel scheduling
# is cross-coroutine timing and must not be pinned.
cf = channel(0)
function Sender(v) {
    cf.send(v)
    return v
}
s1 = co Sender(1)
while s1.state != "waiting" {
    assert(s1.state != "done", "sender1 completed without a receiver")
}
s2 = co Sender(2)
while s2.state != "waiting" {
    assert(s2.state != "done", "sender2 completed without a receiver")
}
v1 = cf.recv()
v2 = cf.recv()
assert(v1 == 1 && v2 == 2, "rendezvous FIFO order: " + str(v1) + "," + str(v2))
waitAll([s1, s2])

# buffered FIFO across two producers: final multiset is exact (D7: set-based)
cm = channel(8)
function P(base) {
    for i : range(5) {
        cm.send(base + i)
    }
    return base
}
p1 = co P(0)
p2 = co P(100)
got = []
for i : range(10) {
    got.append(cm.recv())
}
got.sort()
for i : range(5) {
    assert(got[i] == i, "producer1 value " + str(i))
    assert(got[5 + i] == 100 + i, "producer2 value " + str(i))
}
waitAll([p1, p2])
assert(cm.len == 0 && cm.closed == false, "channel drained and open")

<: "PASS audit channel edge"
