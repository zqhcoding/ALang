# SPEC 14.12 channelSelect: first-ready case wins (case order breaks ties),
# recv and send cases, timeout returns [-1, void].
function SendNow(ch, v) {
  ch.send(v)
  return v
}

chA = channel()
chB = channel()
pA = co SendNow(chA, 10)
pB = co SendNow(chB, 20)

r = channelSelect([[chA, "recv"], [chB, "recv"]], 5000)
assert(r[0] == 0 && r[1] == 10, "sel1: " + str(r))
pA.wait(5000)

r2 = channelSelect([[chB, "recv"], [chA, "recv"]], 5000)
assert(r2[0] == 0 && r2[1] == 20, "sel2: " + str(r2))
pB.wait(5000)

chC = channel()
r3 = channelSelect([[chC, "recv"]], 20)
assert(r3[0] == -1, "timeout index: " + str(r3[0]))

chD = channel(1)
collector = []
function Collect(ch) {
  collector.append(ch.recv())
  return collector.len
}
pc = co Collect(chD)
r4 = channelSelect([[chD, "send", 99]], 5000)
assert(r4[0] == 0, "send case index: " + str(r4[0]))
pc.wait(5000)
assert(collector.len == 1 && collector[0] == 99, "collected: " + str(collector))
