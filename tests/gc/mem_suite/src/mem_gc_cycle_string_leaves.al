#!al
# GC: cross-container cycles with interned + unique string leaves — leak detection.
# Objects/Arrays/Dicts/Set form reference cycles across types; leaves are
# strings (both interned constants and per-iteration unique "s"+i). Sweep
# must free the containers (cycle) AND the unique string leaves (via
# DecRefChildStrings keep-alive re-collection). Distinct from
# mem_gc_cycle_mixed/container: those have no string leaves, so a string
# re-collection bug would pass them but fail here with unbounded RSS.

class Node {
  name = ""
  ref = void
  container = void
}

function CycleString(count) {
  i = 0
  while i < count {
    a = Node()
    b = Node()
    c = Node()
    a.name = "node_a_" + str(i)
    b.name = "node_b_" + str(i)
    c.name = "node_c_" + str(i)
    lst = [a, b, c, "elem_" + str(i), "elem_shared"]
    d = {"n1": a, "n2": b, "n3": c, "tag": "dict_" + str(i), "shared": "shared_tag"}
    s = {"set_a_" + str(i), "shared_set"}
    s.add(a)
    # cycles across types: a -> lst -> b -> d -> c -> s -> a
    a.ref = lst
    b.ref = d
    c.ref = s
    # all dropped; cycle + unique strings become unreachable
    i = i + 1
  }
}

CycleString(20000)
<: "done\n"