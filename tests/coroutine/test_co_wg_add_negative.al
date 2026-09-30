# Pin: wg.add() rejects a negative delta that would drive the counter below
# zero (Go sync.WaitGroup.Add panics; SPEC 13.10 declares Go consistency).
# The legal cross-to-zero release path stays allowed.

wg = waitGroup()
wg.add(1)
wg.done()
try {
  wg.add(-1)
  assert(false, "wg.add(-1) from zero was accepted")
} catch e {
  assert(type(e).name == "ValueError", "add below zero: " + type(e).name)
}

# After the rejected add the counter is still zero: wait() returns, done()
# keeps its underflow error, and the group stays usable.
wg2 = waitGroup()
wg2.add(2)
wg2.done()
wg2.done()
try {
  wg2.add(-3)
  assert(false, "wg.add(-3) below zero was accepted")
} catch e {
  assert(type(e).name == "ValueError", "add below zero 2: " + type(e).name)
}
wg2.wait(0)
try {
  wg2.done()
  assert(false, "done after rejected add should still underflow")
} catch e {
  assert(type(e).name == "ValueError", "done underflow: " + type(e).name)
}

# Negative delta crossing exactly to zero remains legal (wakes waiters).
wg3 = waitGroup()
wg3.add(1)
woke = channel(1)
co function() {
  wg3.add(-1)
  woke.send(1)
}
wg3.wait()
assert(woke.tryRecv()[1], "cross-zero add did not release the waiter")

print("PASS wg.add negative counter")
