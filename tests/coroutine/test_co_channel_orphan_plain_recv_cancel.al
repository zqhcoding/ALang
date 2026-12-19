#!al
# Guard: a select delivery handed to a plain parked recv must survive that
# recv being cancelled before it resumes. The orphan requeue protects select
# teardown, but the plain-recv detach path used to destroy the handed-off
# value: the sender completed, the value existed, and nobody could ever
# receive it. The no-loss contract says the value must return to the channel.
import time

function Peer(chIn, chOut, payload) {
    v = chIn.recv()
    chOut.send(payload)
    return "peer-done"
}
function SelFactory(chIn, chOut) {
    return channelSelect([[chOut, "recv"], [chIn, "send", 21]], 3000)
}
function PlainRecv(c) {
    return c.recv()
}

chIn = channel(0)
chOut = channel(0)
sel = co SelFactory(chIn, chOut)
r = co PlainRecv(chOut)
time.sleep(0.25)
peer = co Peer(chIn, chOut, 42)
rs = sel.wait(3000)
rp = peer.wait(3000)
assert(rs.len == 2 && rs[0] == 1, "the select must commit its send case")
time.sleep(0.2)
r.cancel()
time.sleep(0.25)
got = void
i = 0
while i < 40 && got == void {
    got = chOut.tryRecv()
    time.sleep(0.02)
    i += 1
}
assert(got != void, "the orphaned value was destroyed by the plain-recv cancel")
assert(got[0] == 42, "wrong value recovered: " + str(got))
println("PASS channel orphan plain-recv cancel")
