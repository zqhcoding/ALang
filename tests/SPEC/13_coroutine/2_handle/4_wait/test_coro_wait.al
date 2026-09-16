# SPEC 13.2.4: c.wait([timeoutMs]) - bounded .result. Without a timeout it
# behaves like .result; with one, expiry throws a catchable TimeoutError and
# the coroutine itself keeps running (a later wait still returns the value).
import time

function Slow() {
  time.sleep(0.05)
  return 42
}

c = co Slow()
assert(c.wait(5000) == 42, "wait without expiry returns the value")

c2 = co Slow()
timedOut = false
try {
  c2.wait(1)
} catch e {
  timedOut = true
  assert(type(e).name == "TimeoutError", "timeout class: " + type(e).name)
}
assert(timedOut, "expiry must throw TimeoutError")
assert(c2.state != "done", "timed-out coroutine keeps running")
assert(c2.wait(5000) == 42, "a later wait still returns the value")
