# Regression: object values crossing a zero-capacity rendezvous handoff lost
# exactly one reference - the receiver's take dropped the pin AND the parked
# sender's resume dropped it again (net -1), so the transferred object was
# freed while the receiver still held it and its slab slot was reused by the
# next same-shape allocation, aliasing the kept reference with a fresh
# object. The take path must neutralize the sender's entry so the resume
# skips the second unpin - the same ownership contract as the buffer-refill
# path (main's recv rendezvous, sender parked first each round).
function MakePayload(n) {
    return {"tag": n, "items": [n, n + 1]}
}

function RendezvousSender(chx, v) {
    chx.send(v)
    return "sent"
}

N = 400
ch = channel(0)
received = []

i = 0
while i < N {
    p = MakePayload(i)
    s = co RendezvousSender(ch, p)
    spins = 0
    while s.state != "waiting" && spins < 200000 {
        spins = spins + 1
    }
    assert(s.state == "waiting", "round " + str(i) + ": sender must park on the zero-cap channel")
    got = ch.recv()
    assert(got["tag"] == i, "round " + str(i) + " rendezvous value identity")
    assert(s.result == "sent", "round " + str(i) + " sender resume completed")
    received.append(got)
    i = i + 1
}

i = 0
while i < N {
    assert(received[i]["tag"] == i,
           "round " + str(i) + " object outlived later allocations (tag=" + str(received[i]["tag"]) + ")")
    assert(received[i]["items"][1] == i + 1, "round " + str(i) + " nested payload intact")
    i = i + 1
}

<: "PASS test_co_channel_rendezvous_object"
