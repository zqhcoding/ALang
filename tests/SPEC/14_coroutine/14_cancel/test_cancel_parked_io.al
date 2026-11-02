# SPEC 14.2 cancel during in-flight blocking I/O: the CancelledError is
# injected at the parked operation's re-dispatch (before it re-parks); the
# coroutine catches it; the channel is left usable (stale waiter detached).
import time

ch = channel(1)
function Waiter(ch) {
  try {
    v = ch.recv()
    return "got " + str(v)
  } catch e {
    return "cancelled-recv"
  }
}
c = co Waiter(ch)
time.sleep(0.05)
c.cancel()
r = c.wait(5000)
assert(r == "cancelled-recv", "recv-cancel: " + str(r))

# The channel must be usable after the waiter was cancelled: the stale
# recv-waiter entry was detached at cancellation time.
ch.send(5)
r2 = ch.tryRecv()
assert(r2[1] == true && r2[0] == 5, "channel usable: " + str(r2))

# Same for sleep-parked coroutines.
function Sleeper() {
  try {
    time.sleep(10)
    return "finished"
  } catch e {
    return "cancelled-sleep"
  }
}
c2 = co Sleeper()
time.sleep(0.05)
c2.cancel()
r3 = c2.wait(5000)
assert(r3 == "cancelled-sleep", "sleep-cancel: " + str(r3))
