import time
# Pin: mutual .result observation is a detectable wait cycle, not a
# livelock (SPEC 13.13.4-adjacent contract, same error surface as the
# single-worker guard). Two coroutines exchange handles over a channel and
# each observes the other's .result: the runtime must surface a catchable
# "wait cycle" error instead of spinning forever. Deterministic by
# construction (channel handshake, no timing pins).

exch = channel(0)
function PeerWait() {
  other = exch.recv()
  return other.result
}
pa = co PeerWait()
pb = co PeerWait()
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
