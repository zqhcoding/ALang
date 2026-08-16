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

# Interleave the three cycle types so slab arena growth for each size class
# happens once at the start of the run and then stabilizes, instead of
# phased growth at each loop boundary (which the verdict's slope analysis
# misreads as a leak).
i = 0
while i < 200000 {
  # dict self as key
  d = {"a": 1}
  d[d] = 2
  assert(d.len == 2)

  # dict key object -> back-pointer to dict
  k = Key()
  m = {k: "v"}
  k.back = m
  assert(m.len == 1)

  # set member container -> back-pointer to set
  s = {1, 2}
  inner = {"s": s}
  s.add(inner)
  assert(s.len == 3)

  ok = ok + 3
  i = i + 1
}

assert(ok == 600000)
<: "done\n"