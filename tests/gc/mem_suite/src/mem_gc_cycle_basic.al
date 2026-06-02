#!al
# GC: basic two-object cycle
# a→b→a cycle — RC drops to refcount=1 for each when scope exits
# GC mark-sweep must collect the cycle

function cycle_pair(count) {
  class Node {
    val = 0
    ref = void
  }

  i = 0
  while i < count {
    a = Node()
    b = Node()
    a.val = 1
    b.val = 2
    a.ref = b
    b.ref = a
    # a and b out of scope — RC leaves refcount=1 for each
    i = i + 1
  }
}

cycle_pair(50000)
<: "done\n"
