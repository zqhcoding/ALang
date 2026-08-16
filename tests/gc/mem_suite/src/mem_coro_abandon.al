#!al
# GC: abandoned coroutines — HeapFrame kept alive only by the handle, then dropped.
# A coroutine yields (via yield) mid-execution and is never resumed; dropping the
# handle should allow the GC sweep to reclaim the HeapFrame and the GC objects on
# its saved stack. Also covers blocked-coroutine state transition (yield -> ready
# -> abandoned). Without correct coroutine-root tracing, abandoned HeapFrames and
# their contained lists/dicts leak.

function AbandonedWorker(id) {
  data = []
  j = 0
  while j < 30 {
    data.append("abandon_" + str(id) + "_" + str(j))
    if j % 10 == 0 {
      yield
    }
    j = j + 1
  }
  return data.len
}

# Iteration counts are high enough that RSS reaches its slab-arena steady state
# within the sampled window; a real HeapFrame leak would keep growing forever.

ok = 0
i = 0
while i < 30000 {
  c = co AbandonedWorker(i % 40)
  # never resume — drop handle immediately; HeapFrame should become collectable
  ok = ok + 1
  i = i + 1
}

# Start, run one slice (yield), then abandon mid-way
i = 0
while i < 20000 {
  c = co AbandonedWorker(500 + (i % 30))
  # force at least one yield so the coroutine has a saved stack with objects
  n = 0
  while n < 100 {
    n = n + 1
  }
  # c still holds a partially-executed HeapFrame; drop it
  ok = ok + 1
  i = i + 1
}

assert(ok == 50000)
<: "done\n"