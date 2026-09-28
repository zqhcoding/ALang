# Pin: the all-asleep deadlock detection, park-time tier (SPEC 13.3).
# Parking on a sync primitive with NO possible waker raises a catchable
# RuntimeError; every legitimate dual-mode park (a waker exists) still
# parks normally. The mutual-park race case is covered by the pump
# quiescence fatal (manual/diagnostic tier, not suite-pinned).

import time

# 1. main coroutine recv on an open, empty, receiver-less channel.
r1 = "no-throw"
try {
  channel(0).recv()
} catch e {
  r1 = type(e).name
}
assert(r1 == "RuntimeError", "recv no-waker: " + r1)

# 2. main coroutine send on an unbuffered channel with no receiver.
r2 = "no-throw"
try {
  channel(0).send(1)
} catch e {
  r2 = type(e).name
}
assert(r2 == "RuntimeError", "send no-waker: " + r2)

# 3. waitGroup wait with no possible done().
wg3 = waitGroup()
wg3.add(1)
r3 = "no-throw"
try {
  wg3.wait()
} catch e {
  r3 = type(e).name
}
assert(r3 == "RuntimeError", "wg.wait no-waker: " + r3)

# 4. channelSelect without a deadline and no ready case.
ch4 = channel(0)
r4 = "no-throw"
try {
  channelSelect([[ch4, "recv"]])
} catch e {
  r4 = type(e).name
}
assert(r4 == "RuntimeError", "select no-waker: " + r4)

# 5. a sub-coroutine parking while another coroutine exists does NOT raise
#    the catchable error (the certain-deadlock contract: a waker between
#    scheduling states is invisible to lock-free scans - any doubt vetoes).
#    The sub self-rescues via a deadline select; a multi-coroutine
#    all-parked hang is watchdog diagnostic territory, not catchable here.
d5 = channel(1)
co function() {
  ch5 = channel(0)
  r = channelSelect([[ch5, "recv"]], 100)
  if r[0] == -1 {
    d5.send("timeout-ok")
  } else {
    d5.send("unexpected")
  }
}
assert(d5.recv() == "timeout-ok", "deadline select self-rescue broken")

# 6. LEGIT dual-mode: a waker exists (sleep timer -> send) so the park is
#    allowed and delivers.
ch6 = channel(0)
co function() {
  time.sleep(0.03)
  ch6.send(7)
}
assert(ch6.recv() == 7, "legit dual-mode park broken")

# 7. LEGIT: wg.wait with a deadline never trips the check.
wg7 = waitGroup()
wg7.add(1)
co function() {
  time.sleep(0.02)
  wg7.done()
}
wg7.wait(3000)

# 8. LEGIT: select with a deadline is not a deadlock.
ch8 = channel(0)
r8 = channelSelect([[ch8, "recv"]], 30)
assert(r8[0] == -1, "deadline select: " + str(r8[0]))

print("PASS all-asleep deadlock detection (park tier)")
