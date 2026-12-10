#!al
# Guard (per-class live counters): classes get a dense counter id at
# definition, instance creation stamps it and bumps the per-class counter,
# drops return it (eagerly in every mode - these shapes carry no cycles),
# stats() exposes the intern-pool / abandoned-newborn / pending-data-release
# bookkeeping, and liveCount() resolves user class names while unknown names
# still raise.
import gc

class Node {
  val = 0
  next = void
}

class Other {
  tag = ""
}

# Isolated counts, exact while the instances are referenced (every mode).
a = Node(1)
b = Node(2)
c = Node(3)
assert(gc.liveCount("Node") == 3, %"Node live should be 3, got {gc.liveCount('Node')}")
o1 = Other("x")
o2 = Other("y")
assert(gc.liveCount("Other") == 2, %"Other live should be 2, got {gc.liveCount('Other')}")
assert(gc.liveCount("Node") == 3, %"Node count polluted by Other")

# Drop the Node instances: a plain scalar rebind releases the old slot (rc
# 1 -> 0 frees eagerly in every mode; no cycle shapes here).
a = 0
b = 0
c = 0
gc.collect("full")
assert(gc.liveCount("Node") == 0, %"Node live after drop should be 0, got {gc.liveCount('Node')}")
assert(gc.liveCount("Other") == 2, %"Other must survive the Node drops")

# New instances count again from zero.
a = Node(10)
b = Node(20)
assert(gc.liveCount("Node") == 2, %"Node live should be 2, got {gc.liveCount('Node')}")

# stats() bookkeeping counters: present and well-typed, and the object bucket
# still covers the classified instances (unclassified objects exist too).
st = gc.stats()
assert(st.keys().contains("internPoolSize"), "stats missing internPoolSize")
assert(st.keys().contains("abandonedNewborns"), "stats missing abandonedNewborns")
assert(st.keys().contains("pendingDataReleases"), "stats missing pendingDataReleases")
assert(st["internPoolSize"] >= 0, "internPoolSize must be non-negative")
assert(st["abandonedNewborns"] >= 0, "abandonedNewborns must be non-negative")
assert(st["pendingDataReleases"] >= 0, "pendingDataReleases must be non-negative")
assert(st["object"] >= gc.liveCount("Node") + gc.liveCount("Other"),
       %"object bucket must cover classified instances: {st['object']}")

# Type-bucket names still resolve; unknown names still raise.
assert(gc.liveCount("list") >= 0, "liveCount(list) must resolve")
ok = false
try {
  gc.liveCount("NoSuchClass")
} catch e {
  ok = true
}
assert(ok, "liveCount(unknown class) must raise")

# Churn: create/drop in a loop - each iteration drops the previous instance
# (eager rc free in every mode), so the count settles at before + 1 and
# returns to before after the last rebind, with no collect required.
before = gc.liveCount("Node")
i = 0
t = void
while i < 1000 {
  t = Node(i)
  i = i + 1
}
assert(gc.liveCount("Node") == before + 1, %"churn end count wrong: {gc.liveCount('Node')} vs {before}+1")
t = 0
print(%"residue: {gc.liveCount('Node')} vs {before}")
assert(gc.liveCount("Node") == before, %"churn residue: {gc.liveCount('Node')} vs {before}")

print("gc module class counters OK")
