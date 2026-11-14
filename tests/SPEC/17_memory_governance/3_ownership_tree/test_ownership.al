# Spec 17.1.3 (ownership tree): container/attr edges hold real units and
# the census accounts them.
import gc
class Box { v = void }
keeper = []
b = Box()
b.v = Box()
keeper.append(b.v)
b.v = 0
keeper.append(b)
b = 0
# The container edge holds: the inner box survives via keeper.
gc.collect("full")
assert(keeper[0].v == void, "inner box was attr-held (dropped with its holder)")
st = gc.stats()
assert(st["live"] == st["object"] + st["list"] + st["dict"] + st["set"] + st["string"] + st["bytes"] +
       st["heapFrame"] + st["exceptionInfo"] + st["iterator"] + st["other"],
       "the census buckets sum to live")
print("17.1.3 OK")
