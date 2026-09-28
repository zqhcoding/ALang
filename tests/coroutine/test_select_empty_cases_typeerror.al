# Pin: channelSelect validates the cases list up front: an empty list and a
# non-case item raise TypeError (SPEC 13.12) instead of parking forever with
# no possible waker. Pure-int lists flush their intMode storage first so the
# item validation actually sees the items.

import time

ch = channel(1)

try {
  channelSelect([])
  assert(false, "channelSelect accepted an empty cases list")
} catch e {
  assert(type(e).name == "TypeError", "empty cases: " + type(e).name)
}

try {
  channelSelect([42])
  assert(false, "channelSelect accepted an int item")
} catch e {
  assert(type(e).name == "TypeError", "int item: " + type(e).name)
}

try {
  channelSelect(["nope"])
  assert(false, "channelSelect accepted a str item")
} catch e {
  assert(type(e).name == "TypeError", "str item: " + type(e).name)
}

try {
  channelSelect([[ch, "recv"], 7])
  assert(false, "channelSelect accepted a mixed list with an int item")
} catch e {
  assert(type(e).name == "TypeError", "mixed list: " + type(e).name)
}

# A legitimate one-case select still works (timeout form).
r = channelSelect([[ch, "recv"]], 30)
assert(r[0] == -1, "timeout select should return [-1, void]")

# And a select woken by a producer still delivers.
co function() {
  time.sleep(0.02)
  ch.send(7)
}
r2 = channelSelect([[ch, "recv"]], 2000)
assert(r2[0] == 0 && r2[1] == 7, "select case delivery broken")

print("PASS channelSelect empty/invalid cases TypeError")
