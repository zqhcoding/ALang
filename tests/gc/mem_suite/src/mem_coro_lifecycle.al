#!al
# RC/GC: coroutine lifecycle — HeapFrame + stack slots reclaimed.
# Each iteration creates a coroutine that allocates a large list/dict/string
# on its own HeapFrame stack, runs to completion via .result, then the handle
# is dropped. HeapFrame is GC-managed (GcType_HeapFrame); its saved stack
# slots reference GC objects. Without proper tracing of readyQueue_/saved
# stacks (and the stale-frame fix), the HeapFrames or their contained objects
# survive and RSS grows. Run with a low ALANG_GC_THRESHOLD so a sweep fires
# while coroutines are alive or just-abandoned.

function CoroWorker(id) {
  data = []
  j = 0
  while j < 40 {
    data.append("item_" + str(id) + "_" + str(j))
    j = j + 1
  }
  d = {}
  j = 0
  while j < 20 {
    d["k" + str(j)] = id * 1000 + j
    j = j + 1
  }
  big = "x"
  j = 0
  while j < 20 {
    big = big + "abcdefghij"
    j = j + 1
  }
  return data.len + d.len + big.len
}

# 40 (data) + 20 (d) + 201 (big: "x" + 20 x 10 chars) = 261

# Iteration counts are high enough that RSS reaches its slab-arena steady state
# within the sampled window; a real HeapFrame leak would keep growing forever.

ok = 0
i = 0
while i < 30000 {
  c = co CoroWorker(i % 50)
  r = c.result
  # 40 + 20 + 201 = 261
  assert(r == 261)
  # handle c dropped here — HeapFrame and its objects should be reclaimed
  ok = ok + 1
  i = i + 1
}

# Coexisting handles: several coroutines alive at once, all traced
i = 0
while i < 300 {
  h = []
  j = 0
  while j < 5 {
    h.append(co CoroWorker(j + 100))
    j = j + 1
  }
  j = 0
  while j < 5 {
    assert(h[j].result == 261)
    j = j + 1
  }
  ok = ok + 1
  i = i + 1
}

assert(ok == 30300)
<: "done\n"