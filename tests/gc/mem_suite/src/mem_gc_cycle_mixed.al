#!al
# GC: multi-object mixed cycles — objects + arrays + dicts
# Complex reference patterns to stress-test GC cycle detection

function cycle_mixed(count) {
  class Node {
    val = 0
    ref = void
    container = void
  }

  i = 0
  while i < count {
    a = Node()
    b = Node()
    c = Node()
    d = [a, b, c]
    e = {"n1": a, "n2": b, "n3": c}
    a.val = 1
    b.val = 2
    c.val = 3

    # Complex cycle: a->d->b->e->c->->a via list/dict containing objects
    a.ref = d
    b.ref = e
    c.ref = a
    # All go out of scope — RC alone cannot handle these cycles
    i = i + 1
  }
}

cycle_mixed(20000)
<: "done\n"
