# Regression: channelSelect handoffs of object values were one unref short
# on both directions. The recv case's performRecv dropped the parked
# sender's pin at take time while the sender's resume dropped it again; the
# send case pinned the value for the parked receiver but unpinned it
# immediately, leaving the receiver's resume one unref short. Both shapes
# freed the transferred object while the observing side still held it and
# the slab slot was reused by the next same-shape allocation. The recv take
# must neutralize the sender's entry; the send case must leave the pin with
# the entry (same contracts as recv rendezvous and the direct send handoff).
function MakePayload(n) {
    return {"tag": n, "items": [n, n + 1]}
}

function RendezvousSender(chx, v) {
    chx.send(v)
    return "sent"
}

function RendezvousReceiver(chx) {
    return chx.recv()
}

N = 400

# Part 1: select recv case consumes a parked sender (performRecv path).
chA = channel(0)
recvKept = []
i = 0
while i < N {
    p = MakePayload(i)
    s = co RendezvousSender(chA, p)
    spins = 0
    while s.state != "waiting" && spins < 200000 {
        spins = spins + 1
    }
    assert(s.state == "waiting", "recv part round " + str(i) + ": sender must park first")
    r = channelSelect([[chA, "recv"]], 5000)
    assert(r.len == 2 && r[0] == 0, "recv part round " + str(i) + ": recv case selected")
    assert(r[1]["tag"] == i, "recv part round " + str(i) + ": taken value identity")
    assert(s.result == "sent", "recv part round " + str(i) + ": sender resume completed")
    recvKept.append(r[1])
    i = i + 1
}
i = 0
while i < N {
    assert(recvKept[i]["tag"] == i,
           "recv part round " + str(i) + " object outlived later allocations (tag=" + str(recvKept[i]["tag"]) + ")")
    assert(recvKept[i]["items"][1] == i + 1, "recv part round " + str(i) + " nested payload intact")
    i = i + 1
}

# Part 2: select send case hands off to a parked receiver.
chB = channel(0)
sendKept = []
i = 0
while i < N {
    p = MakePayload(i)
    r = co RendezvousReceiver(chB)
    spins = 0
    while r.state != "waiting" && spins < 200000 {
        spins = spins + 1
    }
    assert(r.state == "waiting", "send part round " + str(i) + ": receiver must park first")
    sr = channelSelect([[chB, "send", p]], 5000)
    assert(sr.len == 2 && sr[0] == 0, "send part round " + str(i) + ": send case selected")
    got = r.result
    assert(got["tag"] == i, "send part round " + str(i) + ": delivered value identity")
    sendKept.append(got)
    i = i + 1
}
i = 0
while i < N {
    assert(sendKept[i]["tag"] == i,
           "send part round " + str(i) + " object outlived later allocations (tag=" + str(sendKept[i]["tag"]) + ")")
    assert(sendKept[i]["items"][1] == i + 1, "send part round " + str(i) + " nested payload intact")
    i = i + 1
}

<: "PASS test_co_channel_select_object_handoff"
