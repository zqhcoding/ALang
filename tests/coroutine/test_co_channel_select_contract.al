# channelSelect contract pins (SPEC 13.12): validation of malformed case
# kinds, ready-scan order, timeout form, closed-channel cases, mixed cases.
# Excluded here (known defect, see reviews/issues/): empty cases list and
# non-list case items park forever instead of throwing TypeError.
import time

# invalid case kind -> TypeError
try {
    channelSelect([[channel(0), "recvx"]])
    assert(false, "invalid case kind must throw")
} catch e {
    assert(type(e).name == "TypeError", "invalid kind: " + type(e).name)
}

# send case ready immediately (buffered space): [index, void]
ch1 = channel(1)
r1 = channelSelect([[ch1, "send", 42]], 100)
assert(r1.len == 2 && r1[0] == 0 && type(r1[1]).name == "void", "send-ready form")
assert(ch1.len == 1, "send case delivered the value")

# recv case ready immediately (buffered value): [index, value]
ch2 = channel(1)
ch2.send(7)
r2 = channelSelect([[ch2, "recv"]], 100)
assert(r2[0] == 0 && r2[1] == 7, "recv-ready form")

# registration-order determinism: both ready -> first case wins
ch3 = channel(1)
ch3.send(1)
ch4 = channel(1)
ch4.send(2)
r3 = channelSelect([[ch3, "recv"], [ch4, "recv"]], 100)
assert(r3[0] == 0 && r3[1] == 1, "scan order follows registration")

# timeout with nothing ready: [-1, void], bounded
ch5 = channel(0)
t0 = time.monotonic()
r5 = channelSelect([[ch5, "recv"]], 60)
dt = time.monotonic() - t0
assert(r5[0] == -1 && type(r5[1]).name == "void", "timeout returns [-1, void]")
assert(dt >= 0.05, "timeout respected the deadline")

# closed channel with buffered value: recv case still drains
ch6 = channel(1)
ch6.send(3)
ch6.close()
r6 = channelSelect([[ch6, "recv"]], 100)
assert(r6[0] == 0 && r6[1] == 3, "closed channel drains via select")

# closed and drained: recv case surfaces ChannelClosedError
ch7 = channel(0)
ch7.close()
threw = false
try {
    channelSelect([[ch7, "recv"]], 100)
} catch e {
    threw = true
    assert(type(e).name == "ChannelClosedError", "closed+drained recv case: " + type(e).name)
}
assert(threw, "closed+drained recv case throws")

# closed channel send case -> ChannelClosedError
threw2 = false
try {
    channelSelect([[ch7, "send", 1]], 100)
} catch e {
    threw2 = true
    assert(type(e).name == "ChannelClosedError", "closed send case: " + type(e).name)
}
assert(threw2, "closed send case throws")

# same channel in two cases: one value wakes the first case
ch8 = channel(1)
ch8.send(9)
r8 = channelSelect([[ch8, "recv"], [ch8, "recv"]], 100)
assert(r8[0] == 0 && r8[1] == 9, "duplicate channel cases")

# mixed send+recv across a peer coro: the send case completes by handing off
# to the parked peer; the peer's reply lands in the buffered reply channel
chA = channel(0)
chB = channel(1)
function Peer(ca, cb) {
    v = ca.recv()
    cb.send(v * 2)
    return "peer-done"
}
p = co Peer(chA, chB)
r11 = channelSelect([[chB, "recv"], [chA, "send", 21]], 2000)
assert(r11[0] == 1, "send case completed via parked peer, idx " + str(r11[0]))
assert(chB.recv() == 42, "peer processed the handed-off value")
assert(p.wait(3000) == "peer-done", "peer finished")

<: "PASS audit select edge"
