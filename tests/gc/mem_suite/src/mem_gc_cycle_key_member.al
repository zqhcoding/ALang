#!al
# GC: cycles through dict keys and set members. A dict that uses itself as a
# key (d[d] = 1), a dict whose key is an Object whose attr points back to the
# dict, and a set that contains a container that references the set back. RC
# leaves refcount >= 1; sweep must trace keys and set members to break these.

class Key {
  name = "k"
  back = void
}

ok = 0

# dict self as key
i = 0
while i < 20000 {
  d = {"a": 1}
  d[d] = 2
  assert(d.len == 2)
  ok = ok + 1
  i = i + 1
}

# dict key object -> back-pointer to dict
i = 0
while i < 20000 {
  k = Key()
  m = {k: "v"}
  k.back = m
  assert(m.len == 1)
  # k <-> m cycle via key
  ok = ok + 1
  i = i + 1
}

# set member container -> back-pointer to set
i = 0
while i < 20000 {
  s = {1, 2}
  inner = {"s": s}
  s.add(inner)
  assert(s.len == 3)
  # s <-> inner cycle via set member
  ok = ok + 1
  i = i + 1
}

assert(ok == 60000)
<: "done\n"