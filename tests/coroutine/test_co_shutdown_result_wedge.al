# Pin: an observer coroutine parked in a result wait must not wedge the
# worker when the main coroutine completes before the wait resolves
# (reviews/issues/ #104). The wedge: RunCoroSlice cleared E().currentCoro_
# on the nested slice's park, so the assist loop's MnWaitForResult saw a
# null observer and returned without parking - the assist loop spun forever
# and MnShutdownWorkers' join blocked. Ten rounds raise the race exposure.

import time

done = channel(10)
function Sleeper() {
  time.sleep(0.05)
  return 1
}
for i : range(10) {
  co function() {
    h = co Sleeper()
    h.result
    done.send(1)
  }
}
# Main completes immediately after spawning - the observers' waits are still
# in flight at exit. The program must exit cleanly (all rounds joined by the
# exit-time drain), never hang in MnShutdownWorkers' join.
print("PASS shutdown result-wait wedge")
