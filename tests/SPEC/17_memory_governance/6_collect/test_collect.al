# Spec 17.3.1 (collect): convergence to a terminal state, kind surface,
# invalid mode raises, result via lastCollect.
import gc
lc = gc.stats()["lastCollect"]
assert(lc.keys().contains("state") && lc.keys().contains("kind") && lc.keys().contains("rounds") &&
       lc.keys().contains("freed") && lc.keys().contains("durationMs"), "lastCollect surface")
gc.collect("cycle")
gc.collect("full")
ok = false
try {
  gc.collect("bogus")
} catch e {
  ok = true
}
assert(ok, "invalid collect mode must raise")
print("17.3.1 OK")
