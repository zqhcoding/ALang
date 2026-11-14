# Spec 17.2.3 (explicit cycle breaking): gc.collect("cycle") converges and
# reclaims a function-frame island in every mode; weak edges break cycles
# manually.
import gc
import time
class Node { next = void }
function MakeIsland() {
  x = Node()
  y = Node()
  x.next = y
  y.next = x
  x = 0
  y = 0
  return 0
}
MakeIsland()
gc.collect("cycle")
j = 0
while gc.liveCount("Node") != 0 && j < 200 {
  time.sleep(0.01)
  gc.collect("cycle")
  j = j + 1
}
assert(gc.liveCount("Node") == 0, %"explicit collect reclaims the island: {gc.liveCount('Node')}")
# Weak edge: no strong unit on the target.
target = Node()
w = weakref(target)
assert(w.get() != void, "weak target alive")
target = 0
assert(w.get() == void, %"weak reads void after death: {w.get()}")
print("17.2.3 OK")
