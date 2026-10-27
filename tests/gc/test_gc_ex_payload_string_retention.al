# Guard (intern pool retention of unique runtime strings): a churn loop
# building short unique runtime strings (f-string interpolation, str(float),
# repr, ...) must not grow the process footprint without bound. Runtime data
# strings take the unique GC-managed route (MakeDataString ->
# StoreUnique), so each build-and-discard value is reclaimed by GC; a
# 300k-iteration loop measures +32 KB RSS and the same-shape concat
# control ("s" + str(i)) stays flat. A relapse into interning runtime
# strings (Intern -> permanent GC root, never evicted) retains every
# unique value forever - pre-fix behavior was +47 MB RSS - and fails the
# asserts below with exit 1.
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
# Saturate the forensic trap window before the baseline snapshot: the
# quarantine of freed slots fills once per process (tens of megabytes on
# ASan builds) and its one-time cost must sit outside the measured legs,
# or it lands entirely in the first leg and masquerades as a retention
# difference. 200k iterations drive the churn past the window-fill
# transient; both legs below then measure the same steady state.
for i : range(200000) {
  d = %"saturate-{i}"
}
base = RssKb()

# Leak leg: unique short f-strings built and dropped each iteration.
for i : range(300000) {
  d = %"payload-{i}"
}
leaked = RssKb()

# Control leg: same shape and volume via the concat path (StoreUnique,
# GC-collectable) - proves the loop overhead itself retains nothing.
for i : range(300000) {
  d = "ctrl-" + str(i)
}
controlled = RssKb()

growthLeak = leaked - base
growthCtrl = controlled - leaked
print(%"leakGrowthKb={growthLeak} ctrlGrowthKb={growthCtrl}")

# The guard's invariant: the f-string leg must not retain MORE than the
# concat control. Both legs allocate the same volume, so an intern-pool
# relapse shows up as leakGrowth >> ctrlGrowth (+47 MB vs flat), while
# build-specific allocator retention (the ASan quarantine holds freed
# memory on forensic builds - both legs grow equally, ~37 MB each) cancels
# out in the difference. Asserting the delta keeps the guard meaningful on
# every build the suite runs on.
assert(growthLeak - growthCtrl < 16384, %"f-string leg retained {growthLeak - growthCtrl} KB more than the concat control (intern pool never evicts)")
print("intern retention guard complete")
