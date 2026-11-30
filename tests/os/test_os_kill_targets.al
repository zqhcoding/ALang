#!al
# Guard: os.kill target safety. Out-of-range int64 spellings, pid 0 and
# negative pids (process-group and broadcast forms) refuse with ValueError
# BEFORE any kernel call, an out-of-range signal refuses the same way, and
# only a real positive pid stays probeable with signal 0. No real signal is
# ever delivered by this fixture: every refusal happens in validation, and
# the sole allowed call is the signal-0 existence probe on our own pid.
import os
import sys

if sys.platform == "windows" {
  print("SKIP: os.kill is POSIX-only")
  exit(0)
}

refused = [
  [2147483648, 0],
  [4294967295, 0],
  [4294967296, 0],
  [0, 0],
  [-1, 0],
  [-1, 15],
  [os.pid(), 4294967305]
]
for c : refused {
  threw = false
  try {
    os.kill(c[0], c[1])
  } catch e : ValueError {
    threw = true
  }
  assert(threw, %"kill(" + str(c[0]) + ", " + str(c[1]) + ") must refuse with ValueError")
}

# A real positive pid with signal 0 (existence probe) stays allowed.
os.kill(os.pid(), 0)

<: "PASS: os.kill target safety"
