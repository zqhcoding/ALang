#!al
# GC: self-referencing object cycle
# obj.ref = obj — a trivial cycle
# GC must collect these objects

function cycle_self(count) {
  class Node {
    val = 0
    ref = void
  }

  i = 0
  while i < count {
    obj = Node()
    obj.val = i
    obj.ref = obj
    i = i + 1
  }
}

cycle_self(50000)
<: "done\n"
