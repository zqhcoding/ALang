#!al
# Guard (lazy MN promotion): the default runtime form starts single-executor
# and promotes to the AL_CO_MAXPROCS ceiling at the first `co` spawn. This
# guard drives the post-promotion parallel semantics surface: compute
# coroutines (waitAll fan-out), channel rendezvous across coroutines, and
# cross-coroutine container appends - the invariants the parallel round
# owns, exercised through the promotion path instead of an eager pool.
import os
import sys

if os.getEnv("AL_PROMO_CHILD", "") != "1" {
  # Parent: run the child with the lazy default (no AL_CO_MN env at all) and
  # a bounded ceiling so the promotion spawns a deterministic worker count.
  os.setEnv("AL_VM_WATCHDOG", "off")
  os.setEnv("AL_PROMO_CHILD", "1")
  os.setEnv("AL_CO_MAXPROCS", "4")
  out = os.popen(%"{sys.executable} {sys.argv[0]} 2>&1", "r")
  assert(out.contains("PASS mn/promotion surface"), %"child failed:\n{out}")
  <: "PASS test_mn_promotion_surface"
  exit(0)
}

# --- child: lazy form (AL_CO_MN unset -> lazy; ceiling 4) ---

# 1. Compute fan-out through waitAll: the promotion happened at the first
#    `co` below; the coroutines must run to completion with correct
#    results (parallel worker execution post-promotion).
function spin(n) {
  acc = 0 : int
  i = 0 : int
  while i < n {
    acc = acc + i % 7
    i = i + 1
  }
  return acc
}

h1 = co spin(300000)
h2 = co spin(300001)
h3 = co spin(300002)
allr = waitAll([h1, h2, h3])
assert(allr[0] == spin(300000), "spin result mismatch r1")
assert(allr[1] == spin(300001), "spin result mismatch r2")
assert(allr[2] == spin(300002), "spin result mismatch r3")

# 2. Channel rendezvous across promoted coroutines: a producer/closer and a
#    main-side receiver exchanging through a buffered channel - the send/
#    recv/close contract must survive the promotion (park/wake across the
#    new workers).
function Producer(ch, n) {
  for i : range(n) {
    ch.send(i)
  }
  ch.close()
  return n
}

ch = channel(2)
p = co Producer(ch, 5)
got = []
for x : range(5) {
  got.append(ch.recv())
}
assert(got.len == 5 && got[0] == 0 && got[4] == 4, "channel values: " + str(got))
p.wait(5000)
assert(ch.closed == true, "producer closed it")

# 3. Cross-coroutine container appends (the tear the container lock
#    guards): the coroutine appends while main appends; every append lands
#    (atomic per-op) and the total is exact.
shared = []
function Appender(lst, n) {
  i = 0 : int
  while i < n {
    lst.append(i)
    i = i + 1
  }
  return n
}
app = co Appender(shared, 2000)
i = 0 : int
while i < 2000 {
  shared.append(i)
  i = i + 1
}
app.wait(5000)
assert(shared.len == 4000, %"shared list lost appends: {shared.len}")

<: "PASS mn/promotion surface\n"
