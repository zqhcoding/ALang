# Pin: coroutines() exposes the WAITING side of the population (SPEC
# 13.13.4): coroutines parked on sleep, channels, mutexes, waitGroups,
# selects and result waits are all observable with their state, so a leaked
# coroutine parked forever on a primitive is diagnosable. Main coroutine and
# completed coroutines are excluded.

import time

# 1. sleep-parked coroutines are visible as "waiting" and leave the snapshot
#    after completion.
n = atomic(0)
done = channel(2)
function Sleeper() {
  time.sleep(0.3)
  n.add(1)
  done.send(1)
}
a = co Sleeper()
b = co Sleeper()
time.sleep(0.05)
snap = coroutines()
assert(snap.len >= 2, "parked sleepers invisible: " + str(snap.len))
states = {}
for h : snap {
  states[h.state] = true
}
assert(states["waiting"], "no waiting state in snapshot: " + str(states))
done.recv()
done.recv()
time.sleep(0.05)
assert(n.get() == 2, "sleepers did not run")
assert(coroutines().len == 0, "drain failed: " + str(coroutines().len))

# 2. channel-parked receivers are visible, then drain once a sender meets
#    them (nothing leaks past the test - the exit wedge lives in
#    reviews/issues/issue_104_exit_wedge_resultwait_20260928.md).
ch = channel(0)
co function() {
  ch.recv()
  return "never"
}
time.sleep(0.05)
snap2 = coroutines()
assert(snap2.len == 1, "channel-parked invisible: " + str(snap2.len))
assert(snap2[0].state == "waiting", "channel-parked state: " + str(snap2[0].state))
ch.send(0)
time.sleep(0.05)
assert(coroutines().len == 0, "receiver drain failed: " + str(coroutines().len))

# 3. result-waiting observers are visible (transitive from the target).
#    The pair joins before main exits: an exit with a worker still parked in
#    a result wait wedges MnShutdownWorkers (see
#    reviews/issues/issue_104_exit_wedge_resultwait_20260928.md) and
#    must not leak from tests.
function Sleeper2() {
  time.sleep(0.3)
  return 1
}
done3 = channel(1)
co function() {
  h = co Sleeper2()
  h.result
  done3.send(1)
}
time.sleep(0.05)
snap3 = coroutines()
saw = 0
for h : snap3 {
  if h.state == "waiting" {
    saw += 1
  }
}
assert(saw >= 1, "result waiter invisible: " + str(snap3))
done3.recv()
time.sleep(0.05)
assert(coroutines().len == 0, "pair drain failed: " + str(coroutines().len))

print("PASS coroutines waiting visibility")
