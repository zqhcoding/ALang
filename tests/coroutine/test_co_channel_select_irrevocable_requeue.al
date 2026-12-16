# channelSelect rendezvous commit protocol: an outbound send handoff that
# completed while the select was parked commits the send case (the polling
# model's send-case precedence is preserved), and the inbound value that
# raced into another case's registered entry is re-queued into the channel's
# delivery-ordered orphan queue - a peer's completed send is never lost. The
# unbuffered variant exercises the orphan queue on a cap-0 channel (the
# buffer can never take the value, no parked receiver is left), which a
# later recv drains before anything else.

import time

# A: buffered reply channel - the re-queued value lands in the buffer.
chA = channel(0)
chB = channel(1)
function PeerA(ca, cb) {
    v = ca.recv()
    cb.send(v * 2)
    return "peerA-done"
}
function SelA(cb, ca) {
    return channelSelect([[cb, "recv"], [ca, "send", 21]], 3000)
}
pA = co PeerA(chA, chB)
selA = co SelA(chB, chA)
rA = selA.wait(3000)
assert(rA.len == 2 && rA[0] == 1, "outbound send commit wins: " + str(rA))
assert(chB.recv() == 42, "racing inbound value re-queued into the buffer")
assert(pA.wait(3000) == "peerA-done", "peer completed")

# B: unbuffered reply channel - the re-queue lands in the orphan queue (the
# buffer has no capacity), and a later recv drains the orphan queue first.
chC = channel(0)
chD = channel(0)
function PeerB(cc, cd) {
    v = cc.recv()
    cd.send(v * 2)
    return "peerB-done"
}
function SelB(cd, cc) {
    return channelSelect([[cd, "recv"], [cc, "send", 21]], 3000)
}
pB = co PeerB(chC, chD)
selB = co SelB(chD, chC)
rB = selB.wait(3000)
assert(rB.len == 2 && rB[0] == 1, "outbound send commit (unbuffered reply): " + str(rB))
assert(chD.recv() == 42, "racing inbound value re-queued into the orphan queue")
assert(pB.wait(3000) == "peerB-done", "peer completed")

<: "PASS select irrevocable re-queue"
