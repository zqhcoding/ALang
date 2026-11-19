#!al
# the runtime quota/budget lowering API -- ceilings lower only, take effect
# immediately (ungated runs included), and widening throws.
import capability
import fs
import os
import path
import sys
import time

dir = path.dirName(sys.argv[0])

# 1. Quota getters and narrow-only lowering.
assert(capability.quota("heap") == 0, "heap ceiling starts unlimited")
assert(capability.setQuota("heap", 4194304) == void, "first lowering applies")
assert(capability.quota("heap") == 4194304, "getter reflects the ceiling")
try {
  capability.setQuota("heap", 8388608)
  assert(false, "raising the ceiling must throw")
} catch e : ValueError {
}
try {
  capability.setQuota("heap", 4194304)
  assert(false, "repeating the ceiling must throw")
} catch e : ValueError {
}
try {
  capability.setQuota("bogus", 100)
  assert(false, "unknown quota kind must throw")
} catch e : ValueError {
}

# 2. A lowered fs write-size quota refuses an oversize write in-run.
assert(capability.setQuota("fs", 64) == void, "fs lowering applies")
try {
  fs.writeFile(dir + "/runtime_lowering_probe.txt", "y".repeat(200))
  assert(false, "the lowered fs quota must refuse the write")
} catch e : BudgetExceededError {
  assert(e.kind == "fs", %"wrong budget kind: {e.kind}")
}
assert(!fs.exists(dir + "/runtime_lowering_probe.txt"), "the refused write leaves no file")

# 3. Slice budget lowers (default 2 ms, floor 1 ms); widening throws.
assert(capability.sliceBudget() == 2, "default slice budget is 2 ms")
assert(capability.setSliceBudget(1) == void, "slice lowering applies")
assert(capability.sliceBudget() == 1, "getter reflects the slice budget")
try {
  capability.setSliceBudget(2)
  assert(false, "raising the slice budget must throw")
} catch e : ValueError {
}

# 4. shortenTimeout arms a self-imposed budget when the host set none; the
# soft delivery stays a catchable BudgetExceededError of kind "time".
capability.shortenTimeout(120)
start = time.monotonicMs()
try {
  x = 0
  while true {
    x = x + 1
  }
} catch e : BudgetExceededError {
  assert(e.kind == "time", %"wrong budget kind: {e.kind}")
  assert(time.monotonicMs() - start < 30000, "the shortened budget must fire promptly")
}

<: "PASS: runtime quota/budget lowering"
