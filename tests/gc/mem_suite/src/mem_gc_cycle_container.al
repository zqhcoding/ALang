#!al
# GC: self-referential containers — cycles routed through Object's embedded
# arrayData/dictData/setData. A list that contains itself (l.append(l)), a dict
# that maps itself (d["self"] = d), and an Object whose arrayData holds an Array
# that references the Object back. RC alone leaves refcount=1; the sweep must
# trace these embedded containers and collect the cycle.

class Node {
  val = 0
  ref = void
}

ok = 0

# list self-cycle via append
i = 0
while i < 20000 {
  l = [1, 2, 3]
  l.append(l)
  assert(l.len == 4 && l[0] == 1)
  # l dropped here — sweep must reclaim l and its arrayData
  ok = ok + 1
  i = i + 1
}

# dict self-cycle
i = 0
while i < 20000 {
  d = {"a": 1}
  d["self"] = d
  assert(d["a"] == 1)
  ok = ok + 1
  i = i + 1
}

# Object <-> Array cycle (arrayData path)
i = 0
while i < 20000 {
  a = Node()
  arr = [a]
  a.ref = arr
  assert(arr[0].val == 0)
  # a <-> arr cycle
  ok = ok + 1
  i = i + 1
}

assert(ok == 60000)
<: "done\n"