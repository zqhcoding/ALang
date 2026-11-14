# Spec 17.3.2 (stats/liveCount/mode): the one-snapshot dict, type buckets,
# user class resolution, mode selector.
import gc
class Spec17 { tag = 0 }
s = Spec17()
st = gc.stats()
for k : ["object", "list", "dict", "set", "string", "bytes", "heapFrame", "exceptionInfo", "iterator",
         "other", "live", "slabPages", "mallocLive", "internPoolSize", "abandonedNewborns",
         "pendingDataReleases", "mode", "lastCollect"] {
  assert(st.keys().contains(k), %"stats missing {k}")
}
assert(gc.liveCount("Spec17") == 1, %"per-class liveCount: {gc.liveCount('Spec17')}")
assert(gc.mode() == "rc" || gc.mode() == "cycle" || gc.mode() == "full", "mode selector")
ok = false
try {
  gc.liveCount("NoSuchClass17")
} catch e {
  ok = true
}
assert(ok, "unknown class must raise")
print("17.3.2 OK")
