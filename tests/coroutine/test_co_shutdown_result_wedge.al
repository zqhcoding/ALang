# Pin: an observer coroutine parked in a result wait must not wedge the
# worker when the main coroutine completes before the wait resolves. The
# wedge: RunCoroSlice cleared E().currentCoro_ on the nested slice's park,
# so the assist loop's MnWaitForResult saw a null observer and returned
# without parking - the assist loop spun forever and MnShutdownWorkers'
# join blocked.

import time

# Phase 1 (asserted semantics): nested result waits resolve with the right
# values and every observer reports completion.
done = channel(10)
function Sleeper() {
  time.sleep(0.05)
  return 1
}
for i : range(10) {
  co function() {
    h = co Sleeper()
    v = h.result
    done.send(v)
  }
}
for i : range(10) {
  v = done.recv()
  assert(v == 1, "observer " + str(i) + " saw: " + str(v))
}

# Phase 2 (wedge exposure): main completes immediately after spawning while
# the observers' waits are still in flight at exit. The program must exit
# cleanly (all rounds joined by the exit-time drain), never hang in
# MnShutdownWorkers' join. Ten rounds raise the race exposure.
for i : range(10) {
  co function() {
    h = co Sleeper()
    h.result
    done.send(1)
  }
}
print("PASS shutdown result-wait wedge")
