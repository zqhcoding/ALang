# Guard (trap-mode quarantine overflow): the memory-forensics trap
# quarantines freed slots until their slab page fully frees, bounded by a
# global quarantine capacity. Once that capacity is reached, later frees
# must recycle their slots through the shared freelist, so a churn loop
# running well past the capacity plateaus. The dropped-slot morphology
# leaked one slot per free (an RSS ratchet of roughly slotSize x iterations
# for every overflow-era free) and permanently pinned the partially
# quarantined pages, so the overflow era grew at least as much as the
# window-fill era. Meaningful on builds where the trap is active (the ASan
# deliverable default); where the trap is off the recycling holds trivially
# and the guard passes.
import sys
import os

function RssKb() {
  return sys.processMemory(os.pid())["rssKb"]
}

# Warmup so allocator caches and module-level initialization settle
# before the baseline snapshot.
for i : range(5000) {
  d = %"warm-{i}"
}
base = RssKb()

# Phase 1: churn through the quarantine window-fill era (the global
# quarantine holds ~262144 freed slots before it saturates).
for i : range(270000) {
  d = %"ovfa-{i}"
}
mid = RssKb()

# Phase 2: deep overflow era - frees beyond the capacity must recycle.
for i : range(270000) {
  d = %"ovfb-{i}"
}
end = RssKb()

growthFill = mid - base
growthOverflow = end - mid
print(%"fillGrowthKb={growthFill} overflowGrowthKb={growthOverflow}")

# Healthy recycling keeps the overflow era at the VM's steady churn rate
# (~130 KB per 1000 iterations on current builds, ~37 MB for the phase);
# the drop morphology adds roughly two slot-sized leaks per iteration on
# top of it (~107 MB for the phase). The budget sits between the two with
# margin on both sides, so the guard trips on the leak morphology while
# tolerating the unrelated steady churn rate.
assert(growthOverflow < 60000, %"overflow era kept growing: fill={growthFill} KB, overflow={growthOverflow} KB (quarantine overflow drops slots instead of recycling them)")
print("trap quarantine overflow reuse guard complete")
