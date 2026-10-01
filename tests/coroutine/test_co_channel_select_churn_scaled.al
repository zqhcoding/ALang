# Scaled channelSelect churn that fits every runtime budget. The
# full-size timeout-UAF repro is gated to the parallel runtime (its
# 1ms-timeout poll loop costs a full pump round per cycle in the
# single-worker runtime, which no full-size iteration count fits); this
# companion keeps the same concurrency mix - concurrent floods, a
# 1ms-timeout poll loop on a quiet channel, and a 20ms timer loop on a
# flooded channel - at a scale that completes in the single-worker and
# stress runtimes too, so select teardown under timer churn stays covered
# in every mode.

busA = channel(64)
busB = channel(64)
stats = {"polls": 0, "timerTos": 0, "recvA": 0}

function Flood(ch, n) {
  i = 0
  while i < n {
    ch.send({"kind": "key", "seq": i})
    i += 1
  }
  return n
}

function TimerLoop(n) {
  i = 0
  while i < n {
    r = channelSelect([[busA, "recv"]], 20)
    if r[0] == 0 {
      stats["recvA"] += 1
    } else {
      stats["timerTos"] += 1
    }
    i += 1
  }
  return n
}

function PollLoop(ch, n) {
  i = 0
  while i < n {
    r = channelSelect([[ch, "recv"]], 1)
    if r[0] == 0 {
      stats["polls"] += 1
    }
    i += 1
  }
  return n
}

# Sender counts match receiver counts exactly so no bounded wait can wedge
# on undrained traffic; busB stays quiet so every poll expires its timer.
f1 = co Flood(busA, 150)
tmr = co TimerLoop(150)
pol = co PollLoop(busB, 300)

assert(pol.wait(30000) == 300, "poll loop result: " + str(pol.result))
assert(tmr.wait(30000) == 150, "timer loop result: " + str(tmr.result))
assert(f1.wait(30000) == 150, "flood result: " + str(f1.result))
assert(stats["recvA"] == 150, "flooded receives: " + str(stats["recvA"]))
assert(stats["polls"] == 0, "quiet-channel polls must all time out: " + str(stats))
assert(stats["timerTos"] + stats["recvA"] == 150, "timer loop accounting: " + str(stats))

print("PASS channelSelect churn scaled")
