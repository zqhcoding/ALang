#!al
# SPEC 13.2.3: a faulted coroutine reports the same "done" state as a normally
# completed one (no extra state value); the exception value flows through
# .result (13.2.1 / 13.6), which must be accessed to observe the fault.
function Boom() {
  throw "kaboom"
}
function Fine() {
  return 42
}
bad = co Boom()
good = co Fine()
r = good.result
assert(good.state == "done" && good.done == true, "normal completion is done")
caught = false
try {
  bad.result
} catch e {
  caught = true
}
assert(caught, "fault surfaces through .result")
assert(bad.state == "done", "faulted coroutine state must be done, got " + str(bad.state))
assert(bad.done == true, "faulted coroutine done flag")
<: "PASS: SPEC 13.2.3 faulted coroutine reports done"
