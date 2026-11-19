#!al
# Child fixture: capability.setSliceBudget lowers the per-slice wall-clock
# budget (default 2 ms, floor 1 ms); raising or repeating throws and the
# scheduler keeps running under the tightened slice.
import capability
import time

assert(capability.sliceBudget() == 2, "default slice budget is 2 ms")
assert(capability.setSliceBudget(1) == void, "setSliceBudget returns void")
assert(capability.sliceBudget() == 1, "lowered slice budget is visible")

try {
  capability.setSliceBudget(1)
  assert(false, "repeating the slice budget must throw")
} catch e : ValueError {
}
try {
  capability.setSliceBudget(2)
  assert(false, "raising the slice budget must throw")
} catch e : ValueError {
}
try {
  capability.setSliceBudget(0)
  assert(false, "a zero slice budget must throw")
} catch e : ValueError {
}

# The scheduler stays healthy under the 1 ms slice: cooperative slices
# interleave while this busy loop finishes.
spin = 0
deadline = time.monotonicMs() + 400
while time.monotonicMs() < deadline {
  spin = spin + 1
}
assert(spin > 0, "the busy loop must make progress")
print("OK-SLICE-BUDGET")
