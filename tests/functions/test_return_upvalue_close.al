#!al
# Guard: expression returns (`return a + b`, fused BinaryAddReturn) must close
# the frame's open upvalues like every other return path. Without the close,
# the closures' captured cell keeps pointing at the popped frame's slot; the
# next call to the same function reuses that slot and both pairs' closures
# alias one captured local - the first pair observes the second pair's writes.

holder = void

function MakePair() {
  n = 0
  inc = function() {
    extern n
    n += 1
    return n
  }
  get = function() {
    return n
  }
  extern holder
  holder = {"inc": inc, "get": get}
  m = 0
  return n + m
}

MakePair()
p1 = holder
MakePair()
p2 = holder

p2["inc"]()
p2["inc"]()
assert(p1["get"]() == 0, %"first pair's captured local must not observe the second pair's writes, saw {p1["get"]()}")
assert(p2["get"]() == 2, "second pair's captured local holds its own writes")

p1["inc"]()
assert(p1["get"]() == 1, %"first pair's captured local must be independently mutable, saw {p1["get"]()}")
assert(p2["get"]() == 2, "second pair's captured local unaffected by the first pair's write")
assert(p1["inc"]() == 2, "first pair's counter increments from its own state")
assert(p2["inc"]() == 3, "second pair's counter increments from its own state")

print("fused return upvalue close guard complete")
