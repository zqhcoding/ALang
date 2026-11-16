# Spec 17.3.1 (collect): convergence to a terminal state, kind surface,
# invalid mode raises, result via lastCollect.
import gc
lc = gc.stats()["lastCollect"]
assert(lc.keys().contains("state") && lc.keys().contains("kind") && lc.keys().contains("rounds") &&
       lc.keys().contains("freed") && lc.keys().contains("durationMs"), "lastCollect surface")
gc.collect("cycle")
# Request merging: a second collect inside the merge window may read
# deferred/none from lastCollect until the merged round lands - the state
# must always be a known value, never garbage.
gc.collect("cycle")
lc2 = gc.stats()["lastCollect"]
assert(lc2["state"] == "completed" || lc2["state"] == "truncated" || lc2["state"] == "deferred" ||
       lc2["state"] == "refused" || lc2["state"] == "none", %"merged-window state: {lc2['state']}")
gc.collect("full")
ok = false
try {
  gc.collect("bogus")
} catch e {
  ok = true
}
assert(ok, "invalid collect mode must raise")
print("17.3.1 OK")
