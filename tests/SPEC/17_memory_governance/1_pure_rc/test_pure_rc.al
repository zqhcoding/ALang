# Spec 17.1.1 (pure RC semantics): eager deterministic death, exact unit
# accounting, cycles retained under pure RC.
import gc
class Node { next = void }
# Eager death: drop a plain object, liveCount drops with no collect.
x = Node()
x = 0
base = gc.liveCount("Node")
assert(base == 0, %"eager rc free expected: {base}")
# Cycles survive under pure rc (the process default) - the island stays.
a = Node()
b = Node()
a.next = b
b.next = a
a = 0
b = 0
st = gc.stats()
assert(st["mode"] == "rc", %"this guard pins the rc default: {st['mode']}")
assert(gc.liveCount("Node") == 2, %"pure rc retains the island: {gc.liveCount('Node')}")
print("17.1.1 OK")
