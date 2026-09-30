import time

function SendNow(ch, v) {
    ch.send(v)
    return v
}

chA = channel()
chB = channel()
pA = co SendNow(chA, 10)
pB = co SendNow(chB, 20)

<: "s1"
r = channelSelect([[chA, "recv"], [chB, "recv"]], 5000)
assert(r[0] == 0 && r[1] == 10, "sel1: " + str(r))
<: "paw"
    pA.wait(5000)

<: "s2"
r2 = channelSelect([[chB, "recv"], [chA, "recv"]], 5000)
assert(r2[0] == 0 && r2[1] == 20, "sel2: " + str(r2))
<: "pbw"
    pB.wait(5000)

chC = channel()
<: "s3"
r3 = channelSelect([[chC, "recv"]], 20)
assert(r3[0] == -1, "timeout: " + str(r3[0]))

chD = channel(1)
collector = []
function Collect(ch) {
    collector.append(ch.recv())
    return collector.len
}
pc = co Collect(chD)
<: "s4"
r4 = channelSelect([[chD, "send", 99]], 5000)
<: "pcw"
    pc.wait(5000)
assert(collector.len == 1 && collector[0] == 99, "collected: " + str(collector))
<: "PASS select core"
