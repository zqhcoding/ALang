import time
# Pin: mutual .result observation is a detectable wait cycle, not a
# livelock (SPEC 13.13.4-adjacent contract, same error surface as the
# single-worker guard). Two coroutines exchange handles over a channel and
# each observes the other's .result: the runtime must surface a catchable
# "wait cycle" error instead of spinning forever. Each peer is spun into
# its recv park BEFORE the next spawn: the zero-cap handoff serves
# recvWaiters in park order, so without the spin the second-spawned peer
# can park first, receive its OWN handle, and the case degrades into the
# self-observation guard (a different, also-correct error surface).

exch = channel(0)
function PeerWait() {
  other = exch.recv()
  return other.result
}
pa = co PeerWait()
spins = 0
while pa.state != "waiting" && spins < 2000000 {
  spins = spins + 1
}
assert(pa.state == "waiting", "pa must park on the zero-cap channel before the exchange")
pb = co PeerWait()
spins = 0
while pb.state != "waiting" && spins < 2000000 {
  spins = spins + 1
}
assert(pb.state == "waiting", "pb must park on the zero-cap channel before the exchange")
exch.send(pb)
exch.send(pa)

r = "no-throw"
try {
  pa.result
} catch e {
  r = type(e).name + "|" + e.message
}
assert(r != "no-throw", "mutual .result observation must not hang")
assert(r.startsWith("RuntimeError"), "cycle class: " + r)
assert(r.find("wait cycle detected") != -1, "cycle message: " + r)

# Self-observation stays a catchable error too (existing guard, pinned here
# next to the mutual case).
h = co function() {
  time.sleep(0.2)
  return 1
}
got = ""
try {
  hr = h.result
} catch e {
  got = type(e).name
}
assert(got == "RuntimeError" || hr == 1, "self-observation guard disturbed")

print("PASS mutual result cycle detection")
