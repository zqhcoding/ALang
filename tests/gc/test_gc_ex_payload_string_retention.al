# RED guard (intern pool retention of unique runtime strings): a churn
# loop building short unique runtime strings (f-string interpolation,
# str(float), repr, ...) must not grow the process footprint without
# bound. Current behavior: every runtime string <= 256 bytes is interned
# into the never-evicting string pool (MakeDataString -> Intern ->
# permanent GC root), so each unique value is retained forever - a
# 300k-iteration build-and-discard loop measures +47 MB RSS while the
# same-shape concat control ("s" + str(i), StoreUnique path) stays flat
# (+0.03 MB). Fix direction: runtime data strings must take the
# unique/GC-managed route, or the pool must gain an eviction/quarantine
# policy; once fixed this guard turns green (footprint delta below the
# threshold, assert passes, exit 0).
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

# 300k short strings leak ~47 MB; the fixed state and the concat control
# stay under a few hundred KB. 16 MB splits the two outcomes with wide
# margin on both sides.
assert(growthLeak < 16384, %"unique f-string churn grew RSS by {growthLeak} KB (intern pool never evicts)")
assert(growthCtrl < 16384, %"concat control churn grew RSS by {growthCtrl} KB")
print("intern retention guard complete")
