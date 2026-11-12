# Guard (builtin gc module surface): import gc binds the VM-internal module
# through the standard native-call machinery - sys.modules lists it, mode()
# reports the process selector, stats() exposes the O(1) per-type counters
# (consistent within one snapshot), liveCount() reads the same counters, and
# an invalid collect mode raises.
import sys
import gc

mods = sys.modules()
found = false
for m : mods {
    if m == "gc" {
        found = true
    }
}
assert(found, %"gc missing from sys.modules")

m = gc.mode()
assert(m == "rc" || m == "cycle" || m == "full", %"unexpected gc.mode: {m}")

st = gc.stats()
assert(st.keys().contains("live"), "stats missing live")
assert(st.keys().contains("object"), "stats missing object")
assert(st.keys().contains("list"), "stats missing list")
assert(st.keys().contains("dict"), "stats missing dict")
assert(st.keys().contains("set"), "stats missing set")
assert(st.keys().contains("string"), "stats missing string")
assert(st.keys().contains("bytes"), "stats missing bytes")
assert(st.keys().contains("other"), "stats missing other")
assert(st.keys().contains("slabPages"), "stats missing slabPages")
assert(st.keys().contains("mallocLive"), "stats missing mallocLive")
assert(st.keys().contains("lastCollect"), "stats missing lastCollect")
assert(st["live"] > 0, %"live should be positive, got {st['live']}")

# One-snapshot consistency: live == known buckets + other (same sample).
sumKnown = st["object"] + st["list"] + st["dict"] + st["set"] + st["string"] + st["bytes"] +
           st["heapFrame"] + st["exceptionInfo"] + st["iterator"]
assert(st["live"] == sumKnown + st["other"], %"live != buckets+other: {st['live']} vs {sumKnown}+{st['other']}")

lc = st["lastCollect"]
assert(lc.keys().contains("state"), "lastCollect missing state")
assert(lc.keys().contains("kind"), "lastCollect missing kind")
assert(lc.keys().contains("rounds"), "lastCollect missing rounds")
assert(lc.keys().contains("freed"), "lastCollect missing freed")
assert(lc.keys().contains("durationMs"), "lastCollect missing durationMs")
assert(lc["state"] == "none" || lc["state"] == "completed" || lc["state"] == "truncated" ||
       lc["state"] == "deferred" || lc["state"] == "refused", %"unexpected lastCollect state: {lc['state']}")

n = gc.liveCount()
assert(n > 0, "liveCount total must be positive")
no = gc.liveCount("object")
assert(no > 0, "liveCount(object) must be positive")

# invalid collect mode raises
ok = false
try {
    gc.collect("bogus")
} catch e {
    ok = true
}
assert(ok, "gc.collect('bogus') must raise")

print("gc module surface OK")
